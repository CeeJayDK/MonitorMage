// Applying corrections to the displays: live LUTs, the color matrix, night light and HDR.
#include "app_state.h"
#include "diagnostics.h"

namespace app
{
void RefreshColorFilters()
{
	filter_state = windows_controls::ReadColorFilterState();
}

void ChangeWindowsFilter(bool on, DWORD filter, bool selecting_filter)
{
	if (render_only || filter_controller.IsBusy())
		return;
	try
	{
		filter_controller.Set(filter_state, on, filter, selecting_filter);
		filter_error = false;
		filter_message = L"Windows is applying the color filter...";
		if (!SetTimer(main_window, TIMER_COLOR_FILTER, 150, nullptr))
		{
			filter_controller.StopWaiting();
			throw std::runtime_error("The Windows request was sent but could not be monitored; check Windows settings");
		}
	}
	catch (const std::exception& error)
	{
		filter_message = ui::messages::FriendlyError(error.what());
		filter_error = true;
	}
	RefreshColorFilters();
	RefreshInterface();
}

Source OutputForPreview()
{
	if (live_session.IsActive())
		return live_output;
	Source output;
	const auto source_index = SelectedSourceIndex();
	if (source_index >= 0 && static_cast<size_t>(source_index) < display_sources.size())
		output = display_sources[source_index];
	if (selected_effect == effect::HdrGamma && !CurrentPreset(preset_role::Correction).current.ApplyInSdr)
		output.hdr = true;
	output.white = white_position;
	return output;
}

static std::vector<Source> ActiveSources(bool fresh = false)
{
	try
	{
		if (SourceQueryBatch::depth)
		{
			if (fresh || !SourceQueryBatch::valid)
			{
				SourceQueryBatch::snapshot = live::ActiveOutputs();
				SourceQueryBatch::valid = true;
			}
			return SourceQueryBatch::snapshot;
		}
		return live::ActiveOutputs();
	}
	catch (const std::exception& error)
	{
		live_message = ui::messages::FriendlyError(error.what());
		live_error = true;
		return {};
	}
}

static live::VirtualHdrTransition virtual_hdr_transition;

void RefreshSources()
{
	SourceQueryBatch query_batch;
	if (night_display)
		SendMessageW(night_display, CB_RESETCONTENT, 0, 0);
	const auto old_index = SelectedSourceIndex();
	if (display_preference.identity.empty() && old_index >= 0 && static_cast<size_t>(old_index) < display_sources.size())
		display_preference = display_sources[old_index];
	auto updated = ActiveSources(true);
	// HDR and topology changes are not always accompanied by WM_DISPLAYCHANGE.
	if (!std::equal(updated.begin(), updated.end(), display_sources.begin(), display_sources.end(),
	                [](const Source& a, const Source& b)
	                {
		                return a.name == b.name && a.identity == b.identity && a.hdr == b.hdr;
	                }))
		InvalidateScreenshotDevice();
	display_sources = std::move(updated);
	DitherDisplayChanged();
	SendMessageW(source_choice, CB_RESETCONTENT, 0, 0);
	const int select = display_recovery::SelectOutput(display_sources, display_preference);
	for (size_t i = 0; i < display_sources.size(); ++i)
	{
		SendMessageW(source_choice, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(display_sources[i].label.c_str()));
	}
	SelectSource(static_cast<int>(select));
	if (select >= 0)
		virtual_hdr_transition.Observe(display_sources[select], corrections_requested || hdr_resume);
	SyncDisplayPreset(select >= 0 ? display_sources[select] : Source {});
	if (display_preference.identity.empty() && select >= 0) display_preference = display_sources[select];
	hdr_state = select < 0 ? hdr::State {} : hdr::ReadHdrState(display_sources[select].name);
}

bool IsLookBypassed()
{
	return bypassed || profile_action == applications::Action::Bypass;
}

bool IsHdrFixActive()
{
	return hdr_fix_enabled && profile_action != applications::Action::PauseHdr;
}

static bool LutProcessingActive()
{
	static live::ProcessingState cache;
	if (!live_session.IsActive())
		return cache.IsProcessing(false, live_output, {});
	auto settings = CurrentSettings();
	if (!live_session.IsGamutActive()) settings.GamutExpansion = 0;
	if (!live_session.IsClampActive()) settings.SrgbClamp = false;
	return cache.IsProcessing(true, live_output, settings);
}

bool IsColorMatrixNeeded()
{
	const auto& look = CurrentPreset(preset_role::Look).current;
	return corrections_requested && !power_suspended && !hdr_pending &&
	       profile_action != applications::Action::Disable && !IsLookBypassed() &&
	       ((look.SaturationEnabled && look.Saturation != 100) || look.MonochromeEnabled);
}

void SyncColorMatrix(bool refresh)
{
	if (render_only)
		return;
	if (!IsColorMatrixNeeded())
		KillTimer(main_window, TIMER_MATRIX_RECOVERY);
	try
	{
		const auto& look = CurrentPreset(preset_role::Look).current;
		const bool wanted = IsColorMatrixNeeded();
		matrix_session.Update(main_window, wanted ? (look.SaturationEnabled ? look.Saturation : 100) : -1, refresh,
		                      false, wanted && look.MonochromeEnabled ? &look.Monochrome : nullptr);
		matrix_message.clear();
	}
	catch (const std::exception&)
	{
		matrix_message = L"The color matrix could not start. Your color curves can still work.";
	}
}

void ScheduleColorMatrixRecovery()
{
	KillTimer(main_window, TIMER_MATRIX_RECOVERY);
	if (render_only || !IsColorMatrixNeeded())
		return;
	matrix_recovery.Restart();
	SetTimer(main_window, TIMER_MATRIX_RECOVERY, matrix_recovery.NextDelay(), nullptr);
}

bool ProcessingActive()
{
	return AnyDithering() || LutProcessingActive() || night_outputs.IsActive() ||
	       (!render_only && IsColorMatrixNeeded() && matrix_session.CurrentState() == matrix_effect::State::Active);
}

live::Settings CurrentSettings()
{
	live::Settings settings { contrast_enabled ? ContrastAmount() : 0,
		                      ContrastPivot(),
		                      HdrGamma(),
		                      IsHdrFixActive(),
		                      IsLookBypassed(),
		                      correction_first };
	settings.Adjustments = CurrentPreset(preset_role::Look).current.Adjustments;
	settings.Order = effect_order;
	const auto& look = CurrentPreset(preset_role::Look).current;
	// Keep the stored order intact for looks made with independent tone controls.
	if (!look.LegacyToneOrder)
	{
		auto& order = settings.Order;
		const auto tone = std::find(order.begin(), order.end(), effect::ShadowsHighlights);
		if (tone != order.end())
		{
			order.erase(tone);
			order.insert(std::find(order.begin(), order.end(), effect::ContrastCurves) + 1, effect::ShadowsHighlights);
		}
	}
	settings.GamutExpansion = look.GamutEnabled ? look.GamutStrength : 0;
	settings.ApplyInSdr = CurrentPreset(preset_role::Correction).current.ApplyInSdr;
	const auto source_index = SelectedSourceIndex();
	const auto output = live_session.IsActive() ? live_output
	                    : source_index >= 0 && static_cast<size_t>(source_index) < display_sources.size()
	                        ? display_sources[source_index]
	                        : Source {};
	if (output.hdr)
	{
		settings.Panel = PanelForOutput(output);
		if (settings.Panel != hdr_to_sdr::Target::Off)
		{
			settings.HdrFix = false;
			settings.GamutExpansion = 0;
		}
	}
	settings.Clamp = ClampForOutput(output);
	settings.SrgbClamp = settings.Clamp.Enabled;
	if (night::IsDisplayIncluded(night_config, output.identity))
		settings.NightWarmth = night_level;
	return settings;
}

void UpdateNightLightSchedule()
{
	KillTimer(main_window, TIMER_NIGHT);
	SYSTEMTIME now {};
	GetLocalTime(&now);
	const auto phase = night::CurrentPhase(night_config, now.wHour * 3600. + now.wMinute * 60. + now.wSecond);
	night_level = phase.level;
	if (!render_only && !is_closing && corrections_requested && !power_suspended && !hdr_pending &&
	    profile_action != applications::Action::Disable && phase.next_ms)
		SetTimer(main_window, TIMER_NIGHT, phase.next_ms, nullptr);
}

static void SyncNightOutputs()
{
	if (render_only)
		return;
	try
	{
		if (is_closing || !corrections_requested || power_suspended || hdr_pending ||
		    profile_action == applications::Action::Disable || night_level <= 0)
		{
			if (night_outputs.Stop() != 0)
				throw std::runtime_error("Night light could not restore all displays");
		}
		else
		{
			const auto source_index = SelectedSourceIndex();
			const auto primary = live_session.IsActive() ? live_output
			                     : source_index >= 0 && static_cast<size_t>(source_index) < display_sources.size()
			                         ? display_sources[source_index]
			                         : Source {};
			night_outputs.Update(ActiveSources(), primary, night_config, night_level, recovering_display);
		}
		night_message.clear();
	}
	catch (const std::exception& error)
	{
		night_message = ui::messages::FriendlyError(error.what());
	}
}

struct NightSync
{
	static int& Depth()
	{
		static int count = 0;
		return count;
	}
	NightSync() { ++Depth(); }
	~NightSync()
	{
		if (--Depth() == 0 && !is_closing)
		{
			SyncNightOutputs();
			RefreshInterface();
		}
	}
};

int DisableLiveCorrections(bool retain_request, bool wait)
{
	KillTimer(main_window, TIMER_APPLY);
	adjustment_apply_pending = false;
	if (!retain_request)
	{
		KillTimer(main_window, TIMER_NIGHT);
		resume_after_wake = false;
	}
	const int night_stopped = night_outputs.Stop();
	if (!render_only && (!retain_request || !IsColorMatrixNeeded()))
		matrix_session.Stop();
	bool stopping = WaitForProfileStop();
	int primary_stopped = live_session.Stop(retain_request, stopping ? false : wait);
	stopping = primary_stopped == live::STOP_PENDING;
	if (stopping)
	{
		primary_stopped = 0;
		WaitForProfileStop();
	}
	const int result = night_stopped ? night_stopped : primary_stopped;
	live_error = result != 0 && result != 10 && result != 11;
	if (!retain_request) corrections_requested = false;
	if (!retain_request || (result != 0 && result != 10 && result != 11 && !live::RetryableRestoration(result)))
	{
		profile_paused_identity.clear();
		display_retry_pending = false;
		mode_reset_pending = false;
		display_attempts = 0;
		display_waiting = false;
		display_settling.Stop();
		KillTimer(main_window, TIMER_DISPLAY);
		fullscreen_watch.Stop();
		KillTimer(main_window, TIMER_FULLSCREEN);
		force_profile_refresh = false;
	}
	live_message =
		result == 0    ? L"Off. Your previous display colors have been restored."
		: result == 10 ? L"Off. Color changes made by another app have been kept."
		: result == 11
			? L"Paused after a display change. Check the picture, then turn MonitorMage on again."
			: L"MonitorMage could not confirm that your previous display colors were restored. Recovery details are in the temporary folder.";
	if (stopping) live_message = L"Restoring your previous colors...";
	return result;
}

bool WaitForDisplay()
{
	if (!corrections_requested)
		return false;
	if (++display_attempts > 10)
	{
		display_attempts = 11;
		display_retry_pending = false;
		display_waiting = corrections_requested;
		display_settling.Stop();
		KillTimer(main_window, TIMER_DISPLAY);
		if (corrections_requested)
		{
			live_error = false;
			live_message = L"Waiting for your display to be ready. Your adjustments will resume automatically.";
		}
		RefreshInterface();
		return true;
	}
	display_retry_pending = true;
	live_error = false;
	live_message = L"Updating your adjustments after a display change...";
	if (!render_only)
		SetTimer(main_window, TIMER_DISPLAY, 500, nullptr);
	RefreshInterface();
	return true;
}

void ScheduleDisplayRecovery(unsigned delay, bool force_profile)
{
	display_attempts = 0;
	display_waiting = false;
	// HDR notifications may precede the final state. Refresh it for a bounded
	// interval even with master power off; this also keeps the tray sun current.
	if (!power_suspended && !hdr_pending) display_settling.Start();
	else display_settling.Stop();
	force_profile_refresh = force_profile_refresh || (display_settling.IsActive() && force_profile);
	if (!render_only) SetTimer(main_window, TIMER_DISPLAY, delay, nullptr);
}

void ScheduleAdjustmentApply(bool final_value)
{
	if (!corrections_requested) return;
	const auto& look = CurrentPreset(preset_role::Look).current;
	// Building/installing a profile belongs at the end of a drag. Ordinary
	// ramps and matrices can follow it without waiting for movement to stop.
	if (slider_dragging && (look.GamutEnabled || live_session.IsGamutActive() || live_session.IsClampActive() || live_session.IsPanelActive()))
	{
		KillTimer(main_window, TIMER_APPLY);
		adjustment_apply_pending = false;
		return;
	}
	if (final_value || !adjustment_apply_pending)
		adjustment_apply_pending = SetTimer(main_window, TIMER_APPLY, final_value ? 1 : 50, nullptr) != 0;
}

// An output failure ends only this display's writer. Matrix, dithering and
// other displays have independent owners. Never change the master request.
static void StopFailedOutput()
{
	live_session.Stop(true);
	display_waiting = false;
	display_retry_pending = false;
	display_attempts = 0;
	mode_reset_pending = false;
}

void ApplyLiveCorrections()
{
	if (WaitForProfileStop()) return;
	SourceQueryBatch query_batch;
	UpdateNightLightSchedule();
	NightSync night_sync;
	SyncColorMatrix();
	if (!live_session.IsActive())
	{
		if (corrections_requested && !render_only && !power_suspended && !hdr_pending &&
		    profile_action != applications::Action::Disable)
			EnableLiveCorrections();
		return;
	}
	try
	{
		const auto current = ActiveSources();
		const int selected = SelectedSourceIndex();
		const bool selection_changed = selected >= 0 && static_cast<size_t>(selected) < display_sources.size() &&
			display_sources[selected].identity != live_output.identity;
		const auto at = std::find_if(current.begin(), current.end(),
		                             [&](const Source& output) { return output.identity == live_output.identity; });
		if (at == current.end() || selection_changed || at->name != live_output.name)
		{
			const int replacement = display_recovery::SelectOutput(current, display_preference.identity.empty() ? live_output : display_preference);
			if (replacement < 0 || !current[replacement].supported)
			{
				if (WaitForDisplay())
					return;
				throw std::runtime_error("The selected display did not become available after the mode change");
			}
			const auto next = current[replacement];
			if (++display_attempts > 10)
				throw std::runtime_error("The display mode did not settle after repeated changes");
			// Switching screens must not reset the new screen's calibration.
			mode_reset_pending = next.hdr != live_output.hdr && live::SameDisplays(next, live_output);
			display_retry_pending = true;
			const int stopped = DisableLiveCorrections(true);
			if (stopped != 0 && stopped != 10 && stopped != 11)
				throw std::runtime_error("Display restoration could not be verified during the mode change");
			RefreshSources();
			for (size_t i = 0; i < display_sources.size(); ++i)
				if (display_sources[i].identity == next.identity)
					SelectSource(static_cast<int>(i));
			EnableLiveCorrections();
			return;
		}
		if (live_output.hdr != at->hdr)
			SyncDisplayPreset(*at);
		live_output = *at;
		live_session.Update(live_output, CurrentSettings(), recovering_display || display_waiting, force_profile_refresh);
		live_error = false;
		display_retry_pending = false;
		display_waiting = false;
		mode_reset_pending = false;
		display_attempts = 0;
		if (!LutProcessingActive() && live_session.GamutIssue().empty())
		{
			const int stopped = live_session.Stop();
			if (stopped != 0 && stopped != 10 && stopped != 11)
				throw std::runtime_error("Your previous display colors could not be restored");
			live_message = L"Ready. Turn on an effect or correction to change the picture.";
			RefreshInterface();
			return;
		}
		live_message =
			live_session.IsPanelActive() ? L"HDR to SDR is on for this screen."
			: live_output.hdr && profile_action == applications::Action::PauseHdr
				? L"This application profile pauses HDR gamma. Your other adjustments stay on."
			: IsLookBypassed() ? L"Effects paused. Monitor corrections can still be active."
			: live_output.hdr
				? L"Your adjustments are on. In HDR, they affect ordinary content while preserving bright HDR highlights."
			: CurrentSettings().HdrFix && CurrentSettings().ApplyInSdr
				? L"Your adjustments are on, including HDR gamma because Also apply in SDR mode is selected."
				: L"Your adjustments are on. HDR gamma is skipped while Windows HDR is off.";
	}
	catch (const std::exception& error)
	{
		const auto failure = dynamic_cast<const live::Error*>(&error);
		if (failure && failure->reason == live::Failure::Rejected)
		{
			// Keep the last accepted adjustment and the user's on/off request.
			// A subsequent valid slider edit can succeed without a power toggle.
			live_message = ui::messages::FriendlyError(error.what());
			live_error = true;
			RefreshInterface();
			return;
		}
		// A second mode change can race the query/read/write sequence. Retry
		// only transition failures, with a bounded, event-driven timer.
		const auto latest = ActiveSources(true);
		const bool mode_gone =
			std::none_of(latest.begin(), latest.end(),
		                 [&](const Source& output) { return output.identity == live_output.identity; });
		if ((!failure || failure->reason != live::Failure::ExternalChange) &&
			(display_retry_pending || mode_gone || recovering_display ||
			 (failure && failure->reason == live::Failure::Temporary)) && WaitForDisplay())
			return;
		StopFailedOutput();
		live_message = ui::messages::FriendlyError(error.what());
		live_error = true;
	}
	RefreshInterface();
}

static bool BeginNeutralSdrRecovery()
{
	live::Settings neutral;
	neutral.HdrFix = false;
	neutral.SrgbClamp = neutral.Clamp.Enabled = true;
	neutral.Clamp.Mode = 3; // sRGB to sRGB, with no creative adjustments.
	neutral.neutral_sdr_recovery = true;
	night_outputs.Release(live_output, &live_session);
	try
	{
		live_session.Start(live_output, neutral);
	}
	catch (const std::exception& error)
	{
		diagnostics::Record("Virtual HDR SDR recovery skipped: ", error.what());
		return false;
	}
	diagnostics::Record("Virtual HDR: restoring neutral SDR colors");
	const int result = live_session.Stop(true, false);
	if (result == live::STOP_PENDING) return WaitForProfileStop();
	if (result != 0 && result != 10 && result != 11)
		throw std::runtime_error("Previous display colors could not be restored");
	return false;
}

void EnableLiveCorrections()
{
	if (WaitForProfileStop()) return;
	SourceQueryBatch query_batch;
	UpdateNightLightSchedule();
	NightSync night_sync;
	SyncColorMatrix();
	if (render_only || live_session.IsActive())
		return;
	try
	{
		const auto source_index = SelectedSourceIndex();
		if (source_index < 0 || static_cast<size_t>(source_index) >= display_sources.size())
		{
			if (WaitForDisplay()) return;
			throw std::runtime_error("Select an active display group");
		}
		if (active_test && WaitForSingleObject(active_test, 0) == WAIT_TIMEOUT)
			throw std::runtime_error("Close the timed diagnostic before enabling live correction");
		live_output = display_sources[source_index];
		SyncDisplayPreset(live_output);
		static live::ProcessingState pending;
		const auto settings = CurrentSettings();
		if (virtual_hdr_transition.Consume(live_output))
		{
			mode_reset_pending = false;
			// A requested clamp already loads a fresh SDR transform.
			if (!settings.SrgbClamp && BeginNeutralSdrRecovery()) return;
		}
		if (!mode_reset_pending && !pending.IsProcessing(true, live_output, settings))
		{
			display_retry_pending = false;
			display_attempts = 0;
			live_error = false;
			display_waiting = false;
			live_message = L"Ready. Turn on an effect or correction to change the picture.";
			RefreshInterface();
			return;
		}
		night_outputs.Release(live_output, &live_session);
		live_session.Start(live_output, settings, mode_reset_pending);
		mode_reset_pending = false;
		ApplyLiveCorrections();
	}
	catch (const std::exception& error)
	{
		const auto failure = dynamic_cast<const live::Error*>(&error);
		if (failure && failure->reason == live::Failure::Rejected)
		{
			live_message = ui::messages::FriendlyError(error.what());
			live_error = true;
			RefreshInterface();
			return;
		}
		if ((!failure || failure->reason != live::Failure::ExternalChange) &&
			(display_retry_pending || recovering_display || (failure && failure->reason == live::Failure::Temporary)))
		{
			live_session.Stop(true);
			if (WaitForDisplay())
				return;
		}
		StopFailedOutput();
		live_message = ui::messages::FriendlyError(error.what());
		live_error = true;
	}
	RefreshInterface();
}

void ToggleBypass()
{
	const bool previous = IsLookBypassed();
	if (profile_action == applications::Action::Bypass)
	{
		pinned_profile = false;
		foreground_program.SetManualOverride();
		profile_action = applications::Action::Look;
	}
	bypassed = !previous;
	ApplyLiveCorrections();
	RefreshInterface();
}

void ReconcileLiveCorrections()
{
	if (WaitForProfileStop()) return;
	SourceQueryBatch query_batch;
	SyncColorMatrix();
	if (power_suspended || hdr_pending)
	{
		RefreshInterface();
		return;
	}
	if (profile_action == applications::Action::Disable)
	{
		if (live_session.IsActive() || night_outputs.IsActive())
		{
			profile_paused_identity = live_output.identity;
			DisableLiveCorrections(true);
		}
		if (corrections_requested)
		{
			const auto source_index = SelectedSourceIndex();
			if (profile_paused_identity.empty() && source_index >= 0 &&
			    static_cast<size_t>(source_index) < display_sources.size())
				profile_paused_identity = display_sources[source_index].identity;
			live_message =
				L"This application profile pauses MonitorMage. Your adjustments resume when you switch to another program.";
		}
	}
	else if (corrections_requested)
	{
		if (live_session.IsActive())
			ApplyLiveCorrections();
		else
		{
			profile_paused_identity.clear();
			EnableLiveCorrections();
		}
	}
	RefreshInterface();
}

void ToggleCorrections()
{
	if (hdr_pending || (render_only && !preset_ui_test))
		return;
	corrections_requested = !corrections_requested;
	if (!corrections_requested)
		DisableLiveCorrections(false, false);
	else
		ReconcileLiveCorrections();
	RefreshInterface();
}

void TurnOnCorrections()
{
	corrections_requested = true;
	live_error = false;
	live_message = L"Ready. Turn on an effect or correction to change the picture.";
	ReconcileLiveCorrections();
}

void ToggleWindowsHdrMode()
{
	if (WaitForProfileStop())
	{
		live_message = L"Restoring colors first. Try HDR again shortly.";
		RefreshInterface();
		return;
	}
	if (render_only || hdr_pending)
		return;
	try
	{
		const auto source_index = SelectedSourceIndex();
		if (source_index < 0 || static_cast<size_t>(source_index) >= display_sources.size())
			throw std::runtime_error("Select a display before switching HDR");
		const auto state = hdr::ReadHdrState(display_sources[source_index].name);
		if (!state.available)
		{
			live_message = state.reason;
			RefreshInterface();
			return;
		}
		if (!SetTimer(main_window, TIMER_HDR, 100, nullptr))
			throw std::runtime_error("Cannot monitor the HDR change. Try again.");
		hdr_resume = corrections_requested;
		hdr_source = state.source;
		hdr_desired = !state.on;
		hdr_transition = state;
		if (DisableLiveCorrections() != 0)
			throw std::runtime_error("Restore the display baseline before changing HDR mode");
		mode_reset_pending = hdr_resume;
		hdr_pending = true;
		hdr::SetHdrEnabled(state, hdr_desired);
		hdr_deadline = GetTickCount64() + 3600;
		live_message = L"Switching Windows HDR...";
	}
	catch (const std::exception& error)
	{
		KillTimer(main_window, TIMER_HDR);
		hdr_pending = false;
		if (hdr_resume)
		{
			corrections_requested = true;
			ScheduleDisplayRecovery(500, true);
		}
		hdr_resume = false;
		live_message = ui::messages::FriendlyError(error.what());
		live_error = true;
	}
	RefreshInterface();
}
}

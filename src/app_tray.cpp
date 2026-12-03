// The notification-area icon and its menu.
#include "app_state.h"
#include "tray_notification.h"

namespace app
{
app_icons::State CurrentIconState(bool active)
{
	const auto source_index = SelectedSourceIndex();
	const bool hdr = source_index >= 0 && static_cast<size_t>(source_index) < display_sources.size() &&
	                 display_sources[source_index].hdr;
	return app_icons::ChooseState(active, hdr, application_context_active && !foreground_program.IsManualOverride());
}

app_icons::State CurrentIconState()
{
	return CurrentIconState(ProcessingActive());
}

HICON IconForState(int metric, app_icons::State state)
{
	const UINT window_dpi = GetDpiForWindow(main_window);
	return icon_cache.GetIcon(app_instance, state, GetSystemMetricsForDpi(metric, window_dpi ? window_dpi : 96));
}

HICON IconForState(int metric)
{
	return IconForState(metric, CurrentIconState());
}

static constexpr unsigned TRAY_RETRY_LIMIT = 3;
static constexpr UINT TRAY_RETRY_DELAY_MS = 500;
static unsigned tray_retries_remaining;

static bool PublishTrayState(bool force)
{
	const auto& look = CurrentPreset(preset_role::Look);
	const auto origin =
		application_context_active
			? (foreground_program.IsManualOverride() ? L"Manual override: " : L"Application profile: ") +
				  programs::DisplayName(foreground_program.FocusedProgram())
			: std::wstring(L"Manual look");
	std::wstring look_state = (look.path.empty() ? std::wstring(L"Unsaved look") : look.path.stem().wstring()) +
	                          (look.IsDirty() ? L" *" : L"");
	if (profile_action == applications::Action::Disable)
		look_state += L" (all adjustments paused)";
	else
	{
		if (profile_action == applications::Action::PauseHdr)
			look_state += L" (HDR gamma paused)";
		if (IsLookBypassed())
			look_state += L" (look bypassed)";
	}
	NOTIFYICONDATAW desired {};
	desired.cbSize = sizeof(desired);
	desired.hWnd = main_window;
	desired.uID = 1;
	desired.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
	desired.uCallbackMessage = MESSAGE_TRAY;
	desired.hIcon = IconForState(SM_CXSMICON);
	if (!desired.hIcon)
		desired.hIcon = tray_icon.hIcon ? tray_icon.hIcon : LoadIconW(nullptr, IDI_APPLICATION);
	const std::wstring tip = origin + L" | " + look_state + (!corrections_requested ? L" (off)" : L"");
	wcsncpy_s(desired.szTip, tip.c_str(), _TRUNCATE);
	return app_icons::PublishTrayChange(tray_icon, tray_installed, desired, force, Shell_NotifyIconW);
}

bool UpdateTray(bool force)
{
	if (render_only || is_closing)
		return false;
	const bool published = PublishTrayState(force);
	if (published && tray_retries_remaining)
	{
		KillTimer(main_window, TIMER_TRAY_RETRY);
		tray_retries_remaining = 0;
	}
	if (!published && !tray_retries_remaining && SetTimer(main_window, TIMER_TRAY_RETRY, TRAY_RETRY_DELAY_MS, nullptr))
		tray_retries_remaining = TRAY_RETRY_LIMIT;
	return published;
}

void RetryTrayUpdate()
{
	if (tray_retries_remaining && !is_closing)
	{
		--tray_retries_remaining;
		if (PublishTrayState(true))
			tray_retries_remaining = 0;
	}
	if (!tray_retries_remaining || is_closing)
		KillTimer(main_window, TIMER_TRAY_RETRY);
}

std::vector<ui::MenuItem> TrayMenuItems()
{
	const wchar_t* hdr_status = hdr_state.on ? L"ON" : L"OFF";
	if (hdr_pending) hdr_status = L"SWITCHING";
	return { { ID_OPEN, L"Open editor", L"", false, false, true, ui::Glyph::Editor },
		     { ID_SCREENSHOT, L"Take screenshot", ScreenshotShortcutName(), false, false, true, ui::Glyph::Camera },
		     { ID_APPLICATION_PROFILES, ui::wording::LABEL_APPLICATION_PROFILES, CurrentProfileShortName(),
		       application_context_active && !foreground_program.IsManualOverride(), false, true, ui::Glyph::Diamond },
		     { ID_TOGGLE_WINDOWS_HDR, L"Windows HDR", hdr_status, hdr_state.on, false,
		       hdr_state.available && !hdr_pending, ui::Glyph::Sun },
		     { ID_BYPASS, IsLookBypassed() ? L"Resume look" : L"Bypass look",
		       hotkey_registered ? HotkeyName(active_shortcut) : L"", IsLookBypassed(), false, true,
		       ui::Glyph::Bypass },
		     { ID_TEST_CONTRAST, L"Master power", !ProcessingActive() && corrections_requested ? L"READY" : L"",
		       ProcessingActive(), false, true, ui::Glyph::Power },
		     { ID_EXIT, L"Exit", L"", false, true, true, ui::Glyph::Close } };
}

void ShowTrayMenu()
{
	if (!render_only)
	{
		RefreshSources();
		RefreshColorFilters();
		RefreshInterface();
	}
	POINT point {};
	GetCursorPos(&point);
	const UINT command = ui::ShowTrayPopup(main_window, IconForState(SM_CXSMICON), TrayMenuItems(), point);
	if (command == ID_OPEN)
		ShowEditor();
	else if (command == ID_SCREENSHOT)
		PostMessageW(main_window, WM_COMMAND, ID_SCREENSHOT, 0);
	else if (command == ID_EXIT && ConfirmExit())
		DestroyWindow(main_window);
	else if (command == ID_APPLICATION_PROFILES)
		ShowProfiles();
	else if (command == ID_TEST_CONTRAST)
		ToggleCorrections();
	else if (command == ID_BYPASS)
		ToggleBypass();
	else if (command == ID_TOGGLE_WINDOWS_HDR)
		ToggleWindowsHdrMode();
}
}

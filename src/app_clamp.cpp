// Per-display sRGB correction. The selected gamut is never part of a shared look.
#include "app_state.h"
#include "diagnostics.h"

namespace app
{
namespace
{
std::wstring ClampKey(const live::Output& output)
{
	const auto keys = night::DisplayKeys(output.identity);
	return keys.size() == 1 ? *keys.begin() : L"";
}

std::wstring SelectedClampKey()
{
	const int index = SelectedSourceIndex();
	return index >= 0 && static_cast<size_t>(index) < display_sources.size() ? ClampKey(display_sources[index]) : L"";
}

void CommitClamp()
{
	if (!render_only) PersistPresetChoices();
	if (!render_only && (live_session.IsClampActive() || (live_session.IsPanelActive() && PanelForOutput(live_output) == hdr_to_sdr::Target::Off)))
	{
		const int result = live_session.Stop(true, false);
		if (result != live::STOP_PENDING && result != 0 && result != 10 && result != 11)
		{
			live_error = true;
			live_message = L"Windows could not confirm that your previous colors were restored.";
			RefreshInterface();
			return;
		}
	}
	if (!WaitForProfileStop()) ApplyLiveCorrections();
	RefreshInterface();
}
}


// The recovery helper already does the work in another process. Only poll
// its completion during this bounded transition, never while the app is idle.
bool WaitForProfileStop()
{
	if (!live_session.IsStopping()) return false;
	if (!profile_stop_deadline)
	{
		profile_stop_deadline = GetTickCount64() + 6000;
		if (!SetTimer(main_window, TIMER_PROFILE_STOP, 30, nullptr))
		{
			profile_stop_deadline = 0;
			live_error = true;
			live_message = L"Your colors are being restored. Try again shortly.";
			return true;
		}
	}
	live_message = L"Restoring your previous colors...";
	return true;
}

void PollProfileStop()
{
	// KillTimer cannot remove a timer message already queued for dispatch.
	// Never let an old completion tick stop a newly started session.
	if (!profile_stop_deadline || !live_session.IsStopping())
	{
		KillTimer(main_window, TIMER_PROFILE_STOP);
		profile_stop_deadline = 0;
		return;
	}
	const int result = live_session.Stop(corrections_requested, false);
	if (result == live::STOP_PENDING && GetTickCount64() < profile_stop_deadline) return;
	KillTimer(main_window, TIMER_PROFILE_STOP);
	profile_stop_deadline = 0;
	if (result == 0 || result == 10 || result == 11)
	{
		live_error = false;
		live_message = L"Your previous colors have been restored.";
		if (result == 10) live_message = L"Color changes made by another app have been kept.";
		else if (result == 11) live_message = L"The display changed. Checking its current settings.";
		ReconcileLiveCorrections(); // Apply the newest request, including rapid clicks.
	}
	else
	{
		live_error = true;
		live_message = result == live::STOP_PENDING ? L"Windows is still restoring your colors. Try again shortly." :
			L"Windows could not confirm that your previous colors were restored.";
	}
	RefreshInterface();
}

clamp::Config ClampForOutput(const live::Output& output)
{
	const auto at = clamp_configs.find(ClampKey(output));
	return at == clamp_configs.end() ? clamp::Config {} : at->second;
}

hdr_to_sdr::Target PanelForOutput(const live::Output& output)
{
	const auto at = panel_configs.find(ClampKey(output));
	return at != panel_configs.end() && at->second.enabled ? at->second.target : hdr_to_sdr::Target::Off;
}

void TogglePanel()
{
	const auto key = SelectedClampKey();
	if (key.empty()) return;
	auto& config = panel_configs[key];
	config.enabled = !config.enabled;
	CommitClamp();
}

void ChangePanelMode(int index)
{
	const auto key = SelectedClampKey();
	if (key.empty() || index < 0 || index > 2) return;
	panel_configs[key].target = static_cast<hdr_to_sdr::Target>(index + 1);
	CommitClamp();
}

void ToggleClamp()
{
	const auto key = SelectedClampKey();
	if (key.empty())
	{
		preset_message = L"Choose a single display or use Extend mode to set its sRGB correction.";
		RefreshInterface();
		return;
	}
	auto& config = clamp_configs[key];
	config.Enabled = !config.Enabled;
	diagnostics::Record("Clamp switch=", config.Enabled, " panel=", diagnostics::Panel(config.Mode));
	CommitClamp();
}

void ChangeClampMode()
{
	const auto key = SelectedClampKey();
	const auto mode = SendMessageW(clamp_mode, CB_GETCURSEL, 0, 0);
	if (key.empty() || mode < 0 || mode > 4) return;
	if (mode == 4)
	{
		ImportClampProfile();
		RefreshInterface(); // Cancel restores the previous source selection.
		return;
	}
	clamp_configs[key].Mode = static_cast<int>(mode);
	diagnostics::Record("Panel choice=", diagnostics::Panel(static_cast<int>(mode)));
	CommitClamp();
}

void ImportClampProfile()
{
	const auto key = SelectedClampKey();
	if (key.empty()) return;
	wchar_t file[32768] {};
	OPENFILENAMEW dialog {};
	dialog.lStructSize = sizeof(dialog);
	dialog.hwndOwner = main_window;
	dialog.lpstrTitle = L"Use display gamut from ICC profile";
	dialog.lpstrFilter = L"Display color profiles (*.icc;*.icm)\0*.icc;*.icm\0\0";
	dialog.lpstrFile = file;
	dialog.nMaxFile = static_cast<DWORD>(std::size(file));
	dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetOpenFileNameW(&dialog)) return;
	try
	{
		std::ifstream input(std::filesystem::path(file), std::ios::binary | std::ios::ate);
		if (!input || input.tellg() < 132 || input.tellg() > 16 * 1024 * 1024)
			throw std::runtime_error("The display ICC profile could not be read.");
		mhc::Bytes bytes(static_cast<size_t>(input.tellg()));
		input.seekg(0);
		input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!input) throw std::runtime_error("The display ICC profile could not be read.");
		const auto primaries = clamp::IccPrimaries(bytes);
		auto& config = clamp_configs[key];
		config.Imported = primaries;
		config.Mode = 4;
		diagnostics::Record("Panel choice=ICC");
		CommitClamp();
	}
	catch (const std::exception& error)
	{
		ShowPresetError(error);
		RefreshInterface();
	}
}

void ResetClamp()
{
	const auto key = SelectedClampKey();
	if (key.empty()) return;
	auto& config = clamp_configs[key];
	config.Mode = 0;
	config.Imported = gamut::SRGB;
	CommitClamp();
}

void LayoutClampControls()
{
	const int width = ui::ContentWidth(panel_mode, ui_font, 190, 250);
	PlaceControl(panel_mode, 198, 166, width, 160);
	PlaceControl(virtual_hdr_setup, 212 + width, 164, ui::ContentWidth(virtual_hdr_setup, ui_font, 140, 280), 28);
	PlaceControl(clamp_mode, 198, 166, ui::ContentWidth(clamp_mode, ui_font, 190, 250), 190);
	PlaceControl(clamp_import, 466, 164, ui::ContentWidth(clamp_import, ui_font, 110, 200), 28);
	PlaceControl(clamp_note, 198, 204, 558, 46);
	for (HWND control : { panel_mode, virtual_hdr_setup, clamp_mode, clamp_import, clamp_note })
		SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(ui_font), TRUE);
}

void RefreshClampControls()
{
	const bool panel = !settings_page && selected_effect == effect::HdrToSdr;
	SetControlVisible(panel_mode, panel);
	SetControlVisible(virtual_hdr_setup, panel);
	if (panel)
	{
		const auto key = SelectedClampKey();
		const auto at = panel_configs.find(key);
		const int index = at == panel_configs.end() ? 0 : static_cast<int>(at->second.target) - 1;
		if (SendMessageW(panel_mode, CB_GETCURSEL, 0, 0) != index)
			SendMessageW(panel_mode, CB_SETCURSEL, index, 0);
		SetControlEnabled(panel_mode, !key.empty());
		SetControlVisible(clamp_mode, false);
		SetControlVisible(clamp_import, false);
		SetControlVisible(clamp_note, true);
		SetTextIfChanged(clamp_note, key.empty() ? L"Use one display or Extend mode." :
			!hdr_state.on ? L"Paused in SDR. This needs Windows HDR turned on." :
			live_session.HasPreviousPanelProfile() ?
				L"Using MonitorMage temporarily. Turning this off restores your saved Virtual HDR profile." :
			L"HDR gamma and Gamut expansion pause while this correction is active.");
		return;
	}
	const bool visible = !settings_page && selected_effect == effect::SrgbClamp;
	for (HWND control : { clamp_mode, clamp_import, clamp_note }) SetControlVisible(control, visible);
	if (!visible) return;
	const auto key = SelectedClampKey();
	const auto at = clamp_configs.find(key);
	const auto config = at == clamp_configs.end() ? clamp::Config {} : at->second;
	if (SendMessageW(clamp_mode, CB_GETCURSEL, 0, 0) != config.Mode)
		SendMessageW(clamp_mode, CB_SETCURSEL, config.Mode, 0);
	SetControlEnabled(clamp_mode, !key.empty());
	SetControlEnabled(clamp_import, !key.empty());
	const wchar_t* note = config.Mode == 0 ?
		L"EDID reads your monitor's color range. To see its full range, turn off the clamp." :
		L"Match your monitor's current color mode. Avoid applying a second clamp elsewhere.";
	if (key.empty()) note = L"Use one display or Extend mode. Cloned displays share their color settings.";
	else if (hdr_state.on) note = L"Paused in HDR. Windows already manages ordinary sRGB content in HDR mode.";
	SetTextIfChanged(clamp_note, note);
}

std::wstring EncodeClampSettings()
{
	std::wostringstream text;
	text.imbue(std::locale::classic());
	text << std::setprecision(10) << L"\r\n[SrgbClamp]\r\nDisplays=";
	for (const auto& entry : clamp_configs) text << entry.first << L",";
	text << L"\r\n";
	for (const auto& [key, config] : clamp_configs)
	{
		text << L"\r\n[SrgbClamp." << key << L"]\r\nEnabled=" << config.Enabled << L"\r\nMode=" << config.Mode << L"\r\nPrimaries=";
		for (const auto& xy : { config.Imported.red, config.Imported.green, config.Imported.blue })
			text << xy.x << L" " << xy.y << L" ";
		text << L"\r\n";
	}
	text << L"\r\n[HdrToSdr]\r\nDisplays=";
	for (const auto& entry : panel_configs) text << entry.first << L",";
	for (const auto& [key, config] : panel_configs)
		text << L"\r\n" << key << L"=" << config.enabled << L" " << static_cast<int>(config.target);
	text << L"\r\n";
	text << L"\r\n[Dithering]\r\nDisplays=";
	for (const auto& entry : dither_configs) text << entry.first << L",";
	for (const auto& [key, config] : dither_configs)
		text << L"\r\n" << key << L"=" << config.enabled << L" " << config.index;
	text << L"\r\n";
	return text.str();
}

void ReadClampSettings(const std::wstring& path)
{
	clamp_configs.clear();
	wchar_t displays[8192] {};
	GetPrivateProfileStringW(L"SrgbClamp", L"Displays", L"", displays, 8192, path.c_str());
	std::wistringstream list(displays);
	std::wstring key;
	while (std::getline(list, key, L','))
	{
		if (key.size() != 16 || key.find_first_not_of(L"0123456789abcdef") != std::wstring::npos) continue;
		clamp::Config config;
		const auto section = L"SrgbClamp." + key;
		config.Enabled = GetPrivateProfileIntW(section.c_str(), L"Enabled", 0, path.c_str()) == 1;
		config.Mode = std::clamp(static_cast<int>(GetPrivateProfileIntW(section.c_str(), L"Mode", 0, path.c_str())), 0, 4);
		if (config.Mode == 4)
		{
			wchar_t values[512] {};
			GetPrivateProfileStringW(section.c_str(), L"Primaries", L"", values, 512, path.c_str());
			std::wistringstream stream(values);
			stream.imbue(std::locale::classic());
			if (!(stream >> config.Imported.red.x >> config.Imported.red.y >> config.Imported.green.x >> config.Imported.green.y
			             >> config.Imported.blue.x >> config.Imported.blue.y)) continue;
			try { gamut::RgbToXyz(config.Imported); } catch (const std::exception&) { continue; }
		}
		clamp_configs.emplace(key, config);
	}
	dither_configs.clear();
	GetPrivateProfileStringW(L"Dithering", L"Displays", L"", displays, 8192, path.c_str());
	std::wistringstream dithering(displays);
	while (std::getline(dithering, key, L','))
	{
		if (key.size() != 17 || key.find_first_not_of(L"0123456789abcdef") != 16 ||
			(key.back() != L'H' && key.back() != L'S')) continue;
		wchar_t value[32] {};
		GetPrivateProfileStringW(L"Dithering", key.c_str(), L"", value, 32, path.c_str());
		int enabled, mode;
		std::wistringstream entry(value);
		if (entry >> enabled >> mode && entry.eof() && (enabled == 0 || enabled == 1) &&
			mode >= 0 && mode < dither::MODE_COUNT)
			dither_configs.emplace(key, dither::Config { enabled == 1, mode });
	}
	DitherDisplayChanged();
	panel_configs.clear();
	GetPrivateProfileStringW(L"HdrToSdr", L"Displays", L"", displays, 8192, path.c_str());
	std::wistringstream panels(displays);
	while (std::getline(panels, key, L','))
	{
		if (key.size() != 16 || key.find_first_not_of(L"0123456789abcdef") != std::wstring::npos) continue;
		wchar_t value[32] {};
		GetPrivateProfileStringW(L"HdrToSdr", key.c_str(), L"", value, 32, path.c_str());
		int enabled, target;
		std::wistringstream entry(value);
		if (entry >> enabled >> target && entry.eof() && (enabled == 0 || enabled == 1) && target >= 1 && target <= 3)
			panel_configs.emplace(key, PanelConfig { enabled == 1, static_cast<hdr_to_sdr::Target>(target) });
	}
}
}

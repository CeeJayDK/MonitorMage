// Screenshot settings, shortcut and completion notices. Capture/encoding live
// in separate files and run only on demand, on a temporary worker thread.
#include "app_state.h"
#include "screenshot.h"
#include <shlobj.h>

namespace app
{
namespace
{
constexpr int SCREENSHOT_HOTKEY = 1030;
constexpr UINT MESSAGE_SCREENSHOT_DONE = WM_APP + 61;
constexpr int ID_FOLDER = 1000, ID_CORRECTIONS = 1001, ID_SDR_COPY = 1002, ID_KEY = 1003,
	          ID_FOLDER_OPEN = 1004, ID_NOTICE = 1005, ID_CAPTURE_SOUND = 1006, ID_ORIGINAL = 1007;
constexpr WORD DEFAULT_SHORTCUT = MAKEWORD(VK_SNAPSHOT, HOTKEYF_CONTROL | HOTKEYF_SHIFT);
struct Options
{
	bool corrections = false, save_original = false, sdr_copy = true, capture_sound = true;
	WORD shortcut = DEFAULT_SHORTCUT;
	std::filesystem::path folder;
};
Options options;
screenshot::Worker worker;
bool shortcut_bound = false;
int shortcut_id = SCREENSHOT_HOTKEY;
std::wstring shortcut_notice;

void Notify(const wchar_t* heading, const std::wstring& text, bool error = false)
{
	if (!tray_installed || is_closing)
		return;
	NOTIFYICONDATAW notice { sizeof(notice) };
	notice.hWnd = main_window;
	notice.uID = 1;
	notice.uFlags = NIF_INFO;
	notice.dwInfoFlags = error ? NIIF_ERROR : NIIF_INFO | NIIF_NOSOUND;
	wcsncpy_s(notice.szInfoTitle, heading, _TRUNCATE);
	wcsncpy_s(notice.szInfo, text.c_str(), _TRUNCATE);
	Shell_NotifyIconW(NIM_MODIFY, &notice);
}

bool BindShortcut(WORD shortcut)
{
	const auto key = LOBYTE(shortcut);
	const auto flags = HIBYTE(shortcut);
	if (!key || key == VK_F12 || key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU ||
	    !(flags & (HOTKEYF_CONTROL | HOTKEYF_ALT | HOTKEYF_SHIFT)))
	{
		shortcut_notice = L"Choose a key with Ctrl, Alt or Shift. F12 is reserved by Windows.";
		return false;
	}
	// Register a replacement first so a conflict never discards the old shortcut.
	if (shortcut_bound && shortcut == options.shortcut)
		return true;
	const int next_id = shortcut_id == SCREENSHOT_HOTKEY ? SCREENSHOT_HOTKEY + 1 : SCREENSHOT_HOTKEY;
	if (!RegisterHotKey(main_window, next_id, HotkeyModifiers(shortcut), key))
	{
		shortcut_notice = L"That shortcut is in use. Choose another one.";
		return false;
	}
	if (shortcut_bound)
		UnregisterHotKey(main_window, shortcut_id);
	shortcut_id = next_id;
	shortcut_bound = true;
	options.shortcut = shortcut;
	shortcut_notice.clear();
	return true;
}

void SaveOptions()
{
	const auto file = SettingsFilePath();
	const auto write = [&](const wchar_t* key, const std::wstring& value)
	{
		if (!WritePrivateProfileStringW(L"Screenshots", key, value.c_str(), file.c_str()))
			throw std::runtime_error("Screenshot settings could not be saved");
	};
	write(L"Folder", options.folder.wstring());
	write(L"Corrections", options.corrections ? L"1" : L"0");
	write(L"Original", options.save_original ? L"1" : L"0");
	write(L"SdrCopy", options.sdr_copy ? L"1" : L"0");
	write(L"CaptureSound", options.capture_sound ? L"1" : L"0");
	write(L"Shortcut", std::to_wstring(options.shortcut));
}

void LayoutDialog(HWND window)
{
	const auto px = [&](int n) { return ui::ScaleForDpi(window, n); };
	const auto place = [&](int id, int x, int y, int width, int height)
	{
		MoveWindow(GetDlgItem(window, id), px(x), px(y), px(width), px(height), TRUE);
	};
	place(10, 20, 18, 420, 22);
	place(ID_FOLDER, 20, 44, 420, 28);
	place(ID_FOLDER_OPEN, 20, 82, 120, 28);
	place(ID_CORRECTIONS, 20, 124, 420, 26);
	place(ID_SDR_COPY, 20, 158, 420, 26);
	place(ID_CAPTURE_SOUND, 20, 192, 420, 26);
	place(ID_ORIGINAL, 20, 226, 420, 26);
	place(11, 20, 272, 130, 26);
	place(ID_KEY, 160, 270, 280, 28);
	place(ID_NOTICE, 20, 312, 420, 50);
	place(IDOK, 244, 376, 92, 30);
	place(IDCANCEL, 348, 376, 92, 30);
	auto previous = reinterpret_cast<HFONT>(RemovePropW(window, L"ScreenshotFont"));
	if (previous)
		DeleteObject(previous);
	const auto font = ui::CreateUiFont(GetDpiForWindow(window));
	SetPropW(window, L"ScreenshotFont", font);
	for (int id : { 10, 11, ID_FOLDER, ID_FOLDER_OPEN, ID_CORRECTIONS, ID_SDR_COPY, ID_CAPTURE_SOUND, ID_ORIGINAL, ID_KEY, ID_NOTICE, IDOK, IDCANCEL })
		SendDlgItemMessageW(window, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
	ui::ApplyWindowFrameTheme(window);
}

LRESULT CALLBACK ThemeDialog(HWND window, UINT message, WPARAM w_param, LPARAM l_param, UINT_PTR, DWORD_PTR)
{
	LRESULT result = 0;
	const bool handled = ui::HandleThemeMessage(window, message, w_param, l_param, result);
	if (message == WM_NCDESTROY)
		RemoveWindowSubclass(window, ThemeDialog, 1);
	return handled ? result : DefSubclassProc(window, message, w_param, l_param);
}

INT_PTR CALLBACK DialogProc(HWND window, UINT message, WPARAM w_param, LPARAM)
{
	if (message == WM_INITDIALOG)
	{
		SetWindowSubclass(window, ThemeDialog, 1, 0);
		LRESULT ignored = 0;
		ui::HandleThemeMessage(window, WM_CREATE, 0, 0, ignored);
		SetWindowTextW(window, L"Screenshots");
		ui::FixedWindowSize(window, 460, 426);
		const auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id)
		{
			auto control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, window,
			                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app_instance, nullptr);
			ui::ApplyControlTheme(control);
			return control;
		};
		child(L"STATIC", L"Save screenshots to", 0, 10);
		child(L"EDIT", options.folder.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, ID_FOLDER);
		child(L"BUTTON", L"Open folder", WS_TABSTOP | BS_PUSHBUTTON, ID_FOLDER_OPEN);
		child(L"BUTTON", L"Include HDR gamma and Night light", WS_TABSTOP | BS_AUTOCHECKBOX, ID_CORRECTIONS);
		child(L"BUTTON", L"Also save an SDR copy of HDR screenshots", WS_TABSTOP | BS_AUTOCHECKBOX, ID_SDR_COPY);
		child(L"BUTTON", L"Play capture sound", WS_TABSTOP | BS_AUTOCHECKBOX, ID_CAPTURE_SOUND);
		child(L"BUTTON", L"Also save the original for comparison", WS_TABSTOP | BS_AUTOCHECKBOX, ID_ORIGINAL);
		child(L"STATIC", L"Shortcut", SS_CENTERIMAGE, 11);
		child(HOTKEY_CLASSW, L"", WS_TABSTOP, ID_KEY);
		child(L"STATIC", shortcut_notice.empty() ? L"Captures the display selected in the editor." :
		      shortcut_notice.c_str(), 0, ID_NOTICE);
		child(L"BUTTON", L"Save", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
		child(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
		SendDlgItemMessageW(window, ID_CORRECTIONS, BM_SETCHECK, options.corrections ? BST_CHECKED : BST_UNCHECKED, 0);
		SendDlgItemMessageW(window, ID_SDR_COPY, BM_SETCHECK, options.sdr_copy ? BST_CHECKED : BST_UNCHECKED, 0);
		SendDlgItemMessageW(window, ID_CAPTURE_SOUND, BM_SETCHECK, options.capture_sound ? BST_CHECKED : BST_UNCHECKED, 0);
		SendDlgItemMessageW(window, ID_ORIGINAL, BM_SETCHECK, options.save_original ? BST_CHECKED : BST_UNCHECKED, 0);
		SendDlgItemMessageW(window, ID_KEY, HKM_SETHOTKEY, options.shortcut, 0);
		SendDlgItemMessageW(window, ID_KEY, HKM_SETRULES, HKCOMB_NONE, HOTKEYF_CONTROL);
		ui::SetHelpText(GetDlgItem(window, ID_FOLDER), L"Screenshot folder");
		ui::SetHelpText(GetDlgItem(window, ID_CORRECTIONS), L"Include monitor corrections");
		ui::SetHelpText(GetDlgItem(window, ID_SDR_COPY), L"Save a sharing copy");
		ui::SetHelpText(GetDlgItem(window, ID_CAPTURE_SOUND), L"Shutter sound");
		ui::SetHelpText(GetDlgItem(window, ID_ORIGINAL), L"Same frame, before editing");
		ui::SetHelpText(GetDlgItem(window, ID_KEY), L"Screenshot shortcut");
		RECT rect { 0, 0, ui::ScaleForDpi(window, 460), ui::ScaleForDpi(window, 426) };
		ui::AdjustThemedWindowRect(rect, GetDpiForWindow(window));
		RECT owner {};
		GetWindowRect(main_window, &owner);
		MONITORINFO monitor { sizeof(monitor) };
		GetMonitorInfoW(MonitorFromWindow(main_window, MONITOR_DEFAULTTONEAREST), &monitor);
		const int width = rect.right - rect.left, height = rect.bottom - rect.top;
		const int x = std::clamp((owner.left + owner.right - width) / 2, monitor.rcWork.left,
		                         std::max(monitor.rcWork.left, monitor.rcWork.right - width));
		const int y = std::clamp((owner.top + owner.bottom - height) / 2, monitor.rcWork.top,
		                         std::max(monitor.rcWork.top, monitor.rcWork.bottom - height));
		SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER);
		LayoutDialog(window);
		return TRUE;
	}
	if (message == WM_DPICHANGED)
	{
		LayoutDialog(window);
		return TRUE;
	}
	if (message == WM_COMMAND)
	{
		switch (LOWORD(w_param))
		{
			case ID_FOLDER_OPEN:
				try
				{
					std::filesystem::create_directories(options.folder);
					ShellExecuteW(window, L"open", options.folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
				}
				catch (const std::exception&)
				{
					SetDlgItemTextW(window, ID_NOTICE, L"The screenshot folder could not be opened.");
				}
				return TRUE;
			case IDOK:
			{
				wchar_t folder[32768] {};
				GetDlgItemTextW(window, ID_FOLDER, folder, static_cast<int>(std::size(folder)));
				if (!*folder || !std::filesystem::path(folder).is_absolute())
				{
					SetDlgItemTextW(window, ID_NOTICE, L"Enter a full folder path, such as D:\\Pictures\\Monitor Mage.");
					return TRUE;
				}
				const WORD shortcut = static_cast<WORD>(SendDlgItemMessageW(window, ID_KEY, HKM_GETHOTKEY, 0, 0));
				if (!render_only && !BindShortcut(shortcut))
				{
					SetDlgItemTextW(window, ID_NOTICE, shortcut_notice.c_str());
					return TRUE;
				}
				options.folder = folder;
				options.corrections = SendDlgItemMessageW(window, ID_CORRECTIONS, BM_GETCHECK, 0, 0) == BST_CHECKED;
				options.save_original = SendDlgItemMessageW(window, ID_ORIGINAL, BM_GETCHECK, 0, 0) == BST_CHECKED;
				options.sdr_copy = SendDlgItemMessageW(window, ID_SDR_COPY, BM_GETCHECK, 0, 0) == BST_CHECKED;
				options.capture_sound = SendDlgItemMessageW(window, ID_CAPTURE_SOUND, BM_GETCHECK, 0, 0) == BST_CHECKED;
				try
				{
					if (!render_only)
						SaveOptions();
				}
				catch (const std::exception&)
				{
					SetDlgItemTextW(window, ID_NOTICE, L"The screenshot settings could not be saved.");
					return TRUE;
				}
				EndDialog(window, IDOK);
				return TRUE;
			}
			case IDCANCEL:
				EndDialog(window, IDCANCEL);
				return TRUE;
		}
	}
	if (message == WM_CLOSE)
	{
		EndDialog(window, IDCANCEL);
		return TRUE;
	}
	if (message == WM_DESTROY)
	{
		if (auto font = reinterpret_cast<HFONT>(RemovePropW(window, L"ScreenshotFont")))
			DeleteObject(font);
	}
	return FALSE;
}
}

void InitializeScreenshots()
{
	const auto file = SettingsFilePath();
	const auto old_default = std::filesystem::path(file).parent_path() / L"Screenshots";
	PWSTR pictures = nullptr;
	const auto hr = SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_DONT_VERIFY, nullptr, &pictures);
	const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> known_folder(pictures, CoTaskMemFree);
	options.folder = SUCCEEDED(hr) && pictures ? std::filesystem::path(pictures) / L"Monitor Mage" : std::filesystem::path {};
	options.corrections = GetPrivateProfileIntW(L"Screenshots", L"Corrections", 0, file.c_str()) != 0;
	options.save_original = GetPrivateProfileIntW(L"Screenshots", L"Original", 0, file.c_str()) != 0;
	options.sdr_copy = GetPrivateProfileIntW(L"Screenshots", L"SdrCopy", 1, file.c_str()) != 0;
	options.capture_sound = GetPrivateProfileIntW(L"Screenshots", L"CaptureSound", 1, file.c_str()) != 0;
	wchar_t folder[32768] {};
	GetPrivateProfileStringW(L"Screenshots", L"Folder", options.folder.c_str(), folder,
	                         static_cast<DWORD>(std::size(folder)), file.c_str());
	if (std::filesystem::path(folder).is_absolute() && std::filesystem::path(folder) != old_default)
		options.folder = folder;
	const auto shortcut = static_cast<WORD>(GetPrivateProfileIntW(L"Screenshots", L"Shortcut", DEFAULT_SHORTCUT, file.c_str()));
	if (!render_only)
		BindShortcut(shortcut);
}

void ShowScreenshotSettings()
{
	std::vector<WORD> words((sizeof(DLGTEMPLATE) + 6) / 2, 0);
	auto& dialog = *reinterpret_cast<DLGTEMPLATE*>(words.data());
	dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
	dialog.cx = 260;
	dialog.cy = 180;
	DialogBoxIndirectParamW(app_instance, reinterpret_cast<const DLGTEMPLATE*>(words.data()), main_window, DialogProc, 0);
}

bool TakeScreenshot()
{
	if (render_only || worker.IsBusy())
		return false;
	try
	{
		const auto index = SelectedSourceIndex();
		if (index < 0 || static_cast<size_t>(index) >= display_sources.size())
			throw std::runtime_error("Choose a display in the editor first");
		screenshot::Request request;
		request.output = display_sources[index];
		request.settings = CurrentSettings();
		// Gamut compensation belongs to the physical panel, not the image file.
		request.settings.SrgbClamp = false;
		request.settings.Panel = hdr_to_sdr::Target::Off;
		request.capture_sound = options.capture_sound;
		if (!live_session.IsGamutActive()) request.settings.GamutExpansion = 0;
		if (options.folder.empty()) throw std::runtime_error("Choose a folder in Screenshot settings");
		request.folder = options.folder;
		request.save_original = options.save_original;
		request.sdr_copy = options.sdr_copy;
		const bool powered = corrections_requested && !power_suspended && !hdr_pending &&
		                     profile_action != applications::Action::Disable;
		if (!options.corrections || !powered)
		{
			request.settings.HdrFix = false;
			request.settings.NightWarmth = 0.0;
		}
		if (!powered)
			request.settings.Bypass = true;
		if (powered && !IsLookBypassed())
		{
			const auto& look = CurrentPreset(preset_role::Look).current;
			if (look.SaturationEnabled)
				request.matrix = matrix_color::SaturationMatrix(look.Saturation / 100.0f);
			if (look.MonochromeEnabled)
				request.matrix = matrix_color::MultiplyMatrices(request.matrix, matrix_color::MonochromeMatrix(look.Monochrome));
		}
		worker.Start(std::move(request), main_window, MESSAGE_SCREENSHOT_DONE);
		return true;
	}
	catch (const std::exception& error)
	{
		const std::string text = error.what();
		Notify(L"Screenshot not saved", std::wstring(text.begin(), text.end()), true);
		return false;
	}
}

bool HandleScreenshotMessage(UINT message, WPARAM w_param)
{
	if (message == WM_DISPLAYCHANGE || message == WM_DEVICECHANGE ||
	    (message == WM_POWERBROADCAST && (w_param == PBT_APMSUSPEND ||
	     w_param == PBT_APMRESUMEAUTOMATIC || w_param == PBT_APMRESUMESUSPEND)))
		worker.DisplayChanged();
	if (message == WM_HOTKEY && shortcut_bound && w_param == static_cast<WPARAM>(shortcut_id))
	{
		wchar_t cls[40] {};
		GetClassNameW(GetFocus(), cls, static_cast<int>(std::size(cls)));
		if (wcscmp(cls, HOTKEY_CLASSW) == 0)
			return true; // Editing a shortcut must not take a screenshot.
		TakeScreenshot();
		return true;
	}
	if (message != MESSAGE_SCREENSHOT_DONE)
		return false;
	const auto result = worker.Finish();
	if (!result.error.empty())
		Notify(result.file.empty() ? L"Screenshot not saved" : L"Screenshot saved with a warning", result.error, true);
	else
		Notify(!result.original.empty() ? L"Screenshot and original saved" : result.sdr_file.empty() ? L"Screenshot saved" : L"HDR and SDR screenshots saved", result.file.wstring());
	return true;
}

void InvalidateScreenshotDevice()
{
	worker.DisplayChanged();
}

void StopScreenshots()
{
	if (shortcut_bound)
		UnregisterHotKey(main_window, shortcut_id);
	shortcut_bound = false;
	worker.Finish();
	worker.DisplayChanged();
}

std::wstring ScreenshotShortcutName()
{
	return shortcut_bound ? HotkeyName(options.shortcut) : L"";
}

HWND PreviewScreenshotSettings()
{
	std::vector<WORD> words((sizeof(DLGTEMPLATE) + 6) / 2, 0);
	auto& dialog = *reinterpret_cast<DLGTEMPLATE*>(words.data());
	dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
	dialog.cx = 260;
	dialog.cy = 180;
	return CreateDialogIndirectParamW(app_instance, reinterpret_cast<const DLGTEMPLATE*>(words.data()),
	                                  main_window, DialogProc, 0);
}
}

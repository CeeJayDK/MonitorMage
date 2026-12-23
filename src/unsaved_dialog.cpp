#include "unsaved_dialog.h"
#include "ui_theme.h"
#include <commctrl.h>
#include <algorithm>
#include <vector>

namespace unsaved
{
namespace
{
ui::Prompt UnsavedPrompt()
{
	return { L"Unsaved presets", L"Some presets have unsaved changes.\nReturn to save them, or exit and discard those edits.",
	         L"Keep editing", L"Exit without saving" };
}

struct Check
{
	int action;
	bool valid = true;
	ui::Prompt* prompt = nullptr;
};

std::vector<WORD> DialogTemplate()
{
	std::vector<WORD> words((sizeof(DLGTEMPLATE) + 6) / 2, 0);
	auto& dialog = *reinterpret_cast<DLGTEMPLATE*>(words.data());
	dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
	dialog.cx = 260;
	dialog.cy = 90;
	return words;
}

LRESULT CALLBACK ThemeSubclassProc(HWND window, UINT message, WPARAM w_param, LPARAM l_param, UINT_PTR, DWORD_PTR)
{
	LRESULT result = 0;
	const bool handled = ui::HandleThemeMessage(window, message, w_param, l_param, result);
	if (message == WM_NCDESTROY)
		RemoveWindowSubclass(window, ThemeSubclassProc, 1);
	return handled ? result : DefSubclassProc(window, message, w_param, l_param);
}

void LayoutDialog(HWND window)
{
	auto previous = reinterpret_cast<HFONT>(RemovePropW(window, L"UnsavedFont"));
	if (previous)
		DeleteObject(previous);
	const UINT dpi = GetDpiForWindow(window);
	const auto px = [&](int n)
	{
		return MulDiv(n, dpi, 96);
	};
	HFONT font = ui::CreateUiFont(dpi);
	SetPropW(window, L"UnsavedFont", font);
	for (int id : { 100, IDNO, IDYES })
		SendDlgItemMessageW(window, id, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
	const auto combo = GetDlgItem(window, 101);
	const int offset = combo ? 96 : 0;
	if (combo)
	{
		SendMessageW(combo, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
		MoveWindow(combo, px(20), px(132), px(220), px(240), TRUE);
	}
	MoveWindow(GetDlgItem(window, 100), px(20), px(20), px(440), px(combo ? 106 : 60), TRUE);
	MoveWindow(GetDlgItem(window, IDNO), px(GetDlgItem(window, IDYES) ? 172 : 348), px(88 + offset), px(112), px(32), TRUE);
	MoveWindow(GetDlgItem(window, IDYES), px(296), px(88 + offset), px(164), px(32), TRUE);
	ui::ApplyWindowFrameTheme(window);
}

INT_PTR CALLBACK DialogProc(HWND window, UINT message, WPARAM w_param, LPARAM l_param)
{
	switch (message)
	{
		case WM_INITDIALOG:
		{
			SetWindowSubclass(window, ThemeSubclassProc, 1, 0);
			LRESULT ignored = 0;
			ui::HandleThemeMessage(window, WM_CREATE, 0, 0, ignored);
			auto check = reinterpret_cast<Check*>(l_param);
			auto defaults = UnsavedPrompt();
			const auto& prompt = check && check->prompt ? *check->prompt : defaults;
			const bool choices = !prompt.choices.empty();
			const int height_dip = choices ? 236 : 140;
			SetWindowLongPtrW(window, DWLP_USER, l_param);
			ui::FixedWindowSize(window, 480, height_dip);
			SetWindowTextW(window, prompt.title);
			const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE));
			const auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id)
			{
				HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, window,
				                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
				ui::ApplyControlTheme(control);
				return control;
			};
			child(L"STATIC", prompt.message, SS_NOPREFIX, 100);
			HWND keep = child(L"BUTTON", prompt.cancel, WS_TABSTOP | BS_DEFPUSHBUTTON, IDNO);
			if (prompt.accept) child(L"BUTTON", prompt.accept, WS_TABSTOP | BS_PUSHBUTTON, IDYES);
			if (choices)
			{
				auto combo = child(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 101);
				for (auto label : prompt.choices)
					SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
				SendMessageW(combo, CB_SETCURSEL, prompt.selected, 0);
			}
			if (prompt.timeout_ms && !SetTimer(window, 2, prompt.timeout_ms, nullptr))
			{
				EndDialog(window, IDNO);
				return FALSE;
			}
			const UINT dpi = GetDpiForWindow(window);
			RECT rect { 0, 0, MulDiv(480, dpi, 96), MulDiv(height_dip, dpi, 96) };
			ui::AdjustThemedWindowRect(rect, dpi);
			const int width = rect.right - rect.left, height = rect.bottom - rect.top;
			RECT owner {};
			GetWindowRect(GetWindow(window, GW_OWNER), &owner);
			MONITORINFO monitor { sizeof(monitor) };
			GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
			const int x = std::clamp((owner.left + owner.right - width) / 2, monitor.rcWork.left,
			                         std::max(monitor.rcWork.left, monitor.rcWork.right - width));
			const int y = std::clamp((owner.top + owner.bottom - height) / 2, monitor.rcWork.top,
			                         std::max(monitor.rcWork.top, monitor.rcWork.bottom - height));
			SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
			LayoutDialog(window);
			SendMessageW(window, DM_SETDEFID, IDNO, 0);
			SetFocus(keep);
			if (check && check->action)
			{
				SetWindowLongPtrW(window, DWLP_USER, l_param);
				SetTimer(window, 1, 1500, nullptr);
				check->valid = GetPropW(window, L"LutCaptionFont") && GetPropW(window, L"UnsavedFont") &&
				               LOWORD(SendMessageW(window, DM_GETDEFID, 0, 0)) == IDNO && GetFocus() == keep;
				if (check->action < 0)
					PostMessageW(window, WM_CLOSE, 0, 0);
				else if (check->action == VK_RETURN || check->action == VK_ESCAPE)
					PostMessageW(window, WM_KEYDOWN, check->action, 0);
				else
					PostMessageW(window, WM_COMMAND, check->action, 0);
			}
			return FALSE;
		}
		case WM_COMMAND:
			if (LOWORD(w_param) == IDYES || LOWORD(w_param) == IDNO || LOWORD(w_param) == IDCANCEL)
			{
				if (LOWORD(w_param) == IDYES && GetDlgItem(window, 101))
				{
					auto check = reinterpret_cast<Check*>(GetWindowLongPtrW(window, DWLP_USER));
					check->prompt->selected = static_cast<int>(SendDlgItemMessageW(window, 101, CB_GETCURSEL, 0, 0));
				}
				EndDialog(window, LOWORD(w_param) == IDYES ? IDYES : IDNO);
				return TRUE;
			}
			break;
		case WM_CLOSE:
			EndDialog(window, IDNO);
			return TRUE;
		case WM_TIMER:
			if (w_param == 2) { EndDialog(window, IDNO); return TRUE; }
			if (w_param == 1)
			{
				if (auto check = reinterpret_cast<Check*>(GetWindowLongPtrW(window, DWLP_USER)))
					check->valid = false;
				EndDialog(window, IDNO);
				return TRUE;
			}
			break;
		case WM_DPICHANGED:
		{
			const auto rect = reinterpret_cast<RECT*>(l_param);
			SetWindowPos(window, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
			             SWP_NOZORDER | SWP_NOACTIVATE);
			LayoutDialog(window);
			return TRUE;
		}
		case WM_DESTROY:
		{
			auto font = reinterpret_cast<HFONT>(RemovePropW(window, L"UnsavedFont"));
			if (font)
				DeleteObject(font);
			break;
		}
	}
	return FALSE;
}

INT_PTR RunDialog(HWND owner, Check* check)
{
	const auto words = DialogTemplate();
	return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(words.data()), owner,
	                               DialogProc, reinterpret_cast<LPARAM>(check));
}
}

bool Confirm(HWND owner)
{
	return RunDialog(owner, nullptr) == IDYES;
}

HWND PreviewDialog(HWND owner)
{
	const auto words = DialogTemplate();
	return CreateDialogIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(words.data()),
	                                  owner, DialogProc, 0);
}

bool AskPrompt(HWND owner, ui::Prompt& prompt)
{
	Check state { 0, true, &prompt };
	return RunDialog(owner, &state) == IDYES;
}

int SelfTest(HWND owner)
{
	ui::Prompt choice { L"Output depth", L"Choose", L"Cancel", L"Try", { L"8 bpc", L"10 bpc" }, 1 };
	Check pick { IDYES, true, &choice };
	if (RunDialog(owner, &pick) != IDYES || !pick.valid || choice.selected != 1) return 167;
	ui::Prompt confirm { L"Keep?", L"Test", L"Revert", L"Keep", {}, 0, 40 };
	if (ui::Ask(owner, confirm)) return 168;
	for (int action : { IDNO, IDYES, IDCANCEL, -1, VK_RETURN, VK_ESCAPE })
	{
		Check check { action };
		const auto result = RunDialog(owner, &check);
		if (!check.valid || result != (action == IDYES ? IDYES : IDNO))
			return 166;
	}
	return 0;
}
}

bool ui::Ask(HWND owner, Prompt& prompt)
{
	return unsaved::AskPrompt(owner, prompt);
}

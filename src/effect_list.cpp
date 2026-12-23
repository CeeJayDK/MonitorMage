#include "effect_list.h"
#include "ui_theme.h"
#include "paint_buffer.h"
#include <commctrl.h>
#include <windowsx.h>
#include <array>
#include <algorithm>
#include <string>
#include <memory>

namespace effects
{
namespace
{
struct ScrollButton
{
	HWND window = nullptr, list = nullptr;
	int direction = 0;
	bool hover = false;
};

struct State
{
	std::function<void(int)> toggle;
	std::function<void(int, int)> move;
	bool initialized = false, paused = false;
	bool powered = true, tracking = false;
	bool gamut_powered = true, clamp_powered = true, panel_powered = true, dither_powered = true;
	int selected_role = -1;
	bool buffering = false;
	std::array<bool, effect::Count> enabled {};
	std::vector<int> order;
	int dragging = -1, target = -1;
	int hover = -1;
	RECT viewport {};
	bool arranged = false, arranging = false, updating = false, visible = true;
	int help_top = -1, help_height = 0;
	int wheel_remainder = 0;
	ScrollButton up, down;
};

struct Heading
{
	bool& expanded;
	HWND list;
	std::function<void()> changed;
	bool hover = false;
};

using ui::ScaleForDpi;

int RowAtPoint(HWND list, LPARAM point)
{
	const auto at = SendMessageW(list, LB_ITEMFROMPOINT, 0, point);
	return HIWORD(at) ? -1 : static_cast<int>(LOWORD(at));
}

int RoleOfRow(HWND list, int row)
{
	return static_cast<int>(SendMessageW(list, LB_GETITEMDATA, row, 0));
}

void SelectRow(HWND list, int row)
{
	SendMessageW(list, LB_SETCURSEL, row, 0);
	SendMessageW(GetParent(list), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(list), LBN_SELCHANGE),
	             reinterpret_cast<LPARAM>(list));
}

void RefreshHelp(HWND list, State& state)
{
	for (size_t row = 0; row < state.order.size(); ++row)
	{
		RECT rect {};
		if (SendMessageW(list, LB_GETITEMRECT, row, reinterpret_cast<LPARAM>(&rect)) == LB_ERR)
			continue;
		const int effect = state.order[row];
		const std::wstring name = EFFECT_NAMES[effect];
		RECT label = rect;
		label.right -= ScaleForDpi(list, 39);
		ui::HelpRegion(list, static_cast<UINT_PTR>(effect + 1), label, (name + L" settings").c_str());
		RECT toggle = rect;
		toggle.left = label.right;
		ui::HelpRegion(list, static_cast<UINT_PTR>(100 + effect), toggle, (L"Turn " + name + L" on/off").c_str());
	}
}

State* GetListState(HWND list);
void Arrange(HWND list, State& state);

void ScrollRows(HWND list, int delta)
{
	auto state = GetListState(list);
	if (!state)
		return;
	const int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
	const int count = static_cast<int>(SendMessageW(list, LB_GETCOUNT, 0, 0));
	RECT client {};
	GetClientRect(list, &client);
	const int item_height = std::max(1, static_cast<int>(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0)));
	const int visible_rows = std::max(1, static_cast<int>(client.bottom) / item_height);
	const int next = std::clamp(top + delta, 0, std::max(0, count - visible_rows));
	if (next == top)
		return;
	SendMessageW(list, LB_SETTOPINDEX, next, 0);
	Arrange(list, *state);
	InvalidateRect(list, nullptr, FALSE);
}

void PaintChevron(HDC dc, int x, int y, int direction, COLORREF color, int size)
{
	HPEN pen = CreatePen(PS_SOLID, 1, color);
	auto previous = SelectObject(dc, pen);
	MoveToEx(dc, x - size, y - direction * size / 2, nullptr);
	LineTo(dc, x, y + direction * size / 2);
	LineTo(dc, x + size, y - direction * size / 2);
	SelectObject(dc, previous);
	DeleteObject(pen);
}

LRESULT CALLBACK ScrollButtonProc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param, UINT_PTR, DWORD_PTR ref)
{
	auto& button = *reinterpret_cast<ScrollButton*>(ref);
	switch (message)
	{
		case WM_ERASEBKGND: return 1;
		case WM_PAINT:
		case WM_PRINT:
		case WM_PRINTCLIENT:
		{
			PAINTSTRUCT paint {};
			HDC dc = message == WM_PAINT ? BeginPaint(hwnd, &paint) : reinterpret_cast<HDC>(w_param);
			RECT rect {};
			GetClientRect(hwnd, &rect);
			{
				paint::Buffer buffer(dc, rect);
				if (buffer)
				{
					auto target = buffer.DeviceContext();
					SetDCBrushColor(target, ui::THEME_SELECTED_TAB);
					FillRect(target, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
					SetDCBrushColor(target, button.hover ? ui::THEME_SELECTION_LIGHT : ui::THEME_BORDER);
					FrameRect(target, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
					PaintChevron(target, rect.right / 2, rect.bottom / 2, button.direction,
					             ui::THEME_TEXT, ScaleForDpi(hwnd, 4));
				}
			}
			if (message == WM_PAINT)
				EndPaint(hwnd, &paint);
			return 0;
		}
		case WM_SETCURSOR:
			SetCursor(LoadCursorW(nullptr, IDC_HAND));
			return TRUE;
		case WM_MOUSEMOVE:
			if (!button.hover)
			{
				button.hover = true;
				TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, hwnd, 0 };
				TrackMouseEvent(&tracking);
				InvalidateRect(hwnd, nullptr, FALSE);
			}
			return 0;
		case WM_MOUSELEAVE:
			button.hover = false;
			InvalidateRect(hwnd, nullptr, FALSE);
			return 0;
		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
			ScrollRows(button.list, button.direction);
			return 0;
		case WM_MOUSEWHEEL:
			return SendMessageW(button.list, message, w_param, l_param);
	}
	return DefSubclassProc(hwnd, message, w_param, l_param);
}

void Arrange(HWND list, State& state)
{
	if (!state.arranged || state.arranging || state.updating)
		return;
	state.arranging = true;
	const int count = static_cast<int>(SendMessageW(list, LB_GETCOUNT, 0, 0));
	const int height = std::max(1, static_cast<int>(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0)));
	const int available = state.viewport.bottom - state.viewport.top;
	const bool overflow = count * height > available;
	// Reserve both ends while scrolling. A disappearing arrow must not move
	// the rows under the pointer or steal space from the selected item.
	const int bar = overflow ? ScaleForDpi(list, 12) : 0;
	const int rows = std::max(1, (available - 2 * bar) / height);
	const int top = std::clamp(static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0)),
	                           0, std::max(0, count - rows));
	const int width = state.viewport.right - state.viewport.left;
	const int used = std::min(count, rows) * height;
	RECT bounds {};
	GetWindowRect(list, &bounds);
	MapWindowPoints(nullptr, GetParent(list), reinterpret_cast<POINT*>(&bounds), 2);
	const bool moved = bounds.left != state.viewport.left || bounds.top != state.viewport.top + bar ||
	                   bounds.right - bounds.left != width || bounds.bottom - bounds.top != used;
	if (moved)
		SetWindowPos(list, nullptr, state.viewport.left, state.viewport.top + bar, width, used,
		             SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
	if (SendMessageW(list, LB_GETTOPINDEX, 0, 0) != top)
		SendMessageW(list, LB_SETTOPINDEX, top, 0);
	for (auto* button : { &state.up, &state.down })
	{
		const bool up = button->direction < 0;
		SetWindowPos(button->window, nullptr, state.viewport.left,
		             up ? state.viewport.top : state.viewport.top + bar + used, width, bar,
		             SWP_NOZORDER | SWP_NOACTIVATE);
		const bool can_scroll = up ? top > 0 : top + rows < count;
		ShowWindow(button->window, state.visible && overflow && can_scroll ? SW_SHOWNOACTIVATE : SW_HIDE);
	}
	ShowWindow(list, state.visible ? SW_SHOWNOACTIVATE : SW_HIDE);
	if (moved || state.help_top != top || state.help_height != height)
	{
		state.hover = -1;
		RefreshHelp(list, state);
		state.help_top = top;
		state.help_height = height;
	}
	state.arranging = false;
}

LRESULT CALLBACK HeadingProc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param, UINT_PTR, DWORD_PTR ref)
{
	auto& heading = *reinterpret_cast<Heading*>(ref);
	switch (message)
	{
		case WM_ERASEBKGND: return 1;
		case WM_PAINT:
		case WM_PRINT:
		case WM_PRINTCLIENT:
		{
			PAINTSTRUCT paint {};
			HDC dc = message == WM_PAINT ? BeginPaint(hwnd, &paint) : reinterpret_cast<HDC>(w_param);
			RECT rect {};
			GetClientRect(hwnd, &rect);
			{
				paint::Buffer buffer(dc, rect);
				if (buffer)
				{
					auto target = buffer.DeviceContext();
					SetDCBrushColor(target, ui::THEME_SIDEBAR);
					FillRect(target, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
					SetBkMode(target, TRANSPARENT);
					SetTextColor(target, ui::THEME_TEXT);
					auto font = SelectObject(target, reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0)));
					wchar_t text[64] {};
					GetWindowTextW(hwnd, text, 64);
					RECT label = rect;
					label.left += ScaleForDpi(hwnd, 13);
					label.right -= ScaleForDpi(hwnd, 26);
					DrawTextW(target, text, -1, &label, DT_SINGLELINE | DT_VCENTER);
					SelectObject(target, font);
					if (heading.expanded)
						PaintChevron(target, rect.right - ScaleForDpi(hwnd, 18), rect.bottom / 2, 1,
						             ui::THEME_MUTED, ScaleForDpi(hwnd, 3));
					else
					{
						const int x = rect.right - ScaleForDpi(hwnd, 18), y = rect.bottom / 2;
						HPEN pen = CreatePen(PS_SOLID, 1, ui::THEME_MUTED);
						auto old = SelectObject(target, pen);
						const int size = ScaleForDpi(hwnd, 3);
						MoveToEx(target, x - size / 2, y - size, nullptr);
						LineTo(target, x + size / 2, y);
						LineTo(target, x - size / 2, y + size);
						SelectObject(target, old);
						DeleteObject(pen);
					}
					if (heading.hover || GetFocus() == hwnd)
					{
						SetDCBrushColor(target, ui::THEME_SELECTION_LIGHT);
						FrameRect(target, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
					}
				}
			}
			if (message == WM_PAINT)
				EndPaint(hwnd, &paint);
			return 0;
		}
		case WM_MOUSEWHEEL:
			return SendMessageW(heading.list, message, w_param, l_param);
		case WM_GETDLGCODE: return DLGC_WANTCHARS;
		case WM_KEYDOWN:
			if (w_param != VK_SPACE && w_param != VK_RETURN)
				break;
			[[fallthrough]];
		case WM_LBUTTONUP:
			SetFocus(hwnd);
			heading.expanded = !heading.expanded;
			heading.changed();
			InvalidateRect(hwnd, nullptr, FALSE);
			return 0;
		case WM_SETCURSOR:
			SetCursor(LoadCursorW(nullptr, IDC_HAND));
			return TRUE;
		case WM_MOUSEMOVE:
			if (!heading.hover)
			{
				heading.hover = true;
				TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, hwnd, 0 };
				TrackMouseEvent(&tracking);
				InvalidateRect(hwnd, nullptr, FALSE);
			}
			return 0;
		case WM_MOUSELEAVE:
			heading.hover = false;
			[[fallthrough]];
		case WM_SETFOCUS:
		case WM_KILLFOCUS:
			InvalidateRect(hwnd, nullptr, FALSE);
			break;
		case WM_NCDESTROY:
			RemoveWindowSubclass(hwnd, HeadingProc, 3);
			delete &heading;
			break;
	}
	return DefSubclassProc(hwnd, message, w_param, l_param);
}

void RedrawRow(HWND list, int row)
{
	RECT rect {};
	if (row >= 0 && SendMessageW(list, LB_GETITEMRECT, row, reinterpret_cast<LPARAM>(&rect)) != LB_ERR)
		InvalidateRect(list, &rect, FALSE);
}

void PaintList(HWND list, HDC dc, State& state)
{
	RECT client {};
	GetClientRect(list, &client);
	paint::Buffer buffer(dc, client);
	if (!buffer)
		return;
	HDC target = buffer.DeviceContext();
	HBRUSH background = CreateSolidBrush(ui::THEME_SIDEBAR);
	FillRect(target, &client, background);
	state.buffering = true;
	DefSubclassProc(list, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(target), PRF_CLIENT);
	state.buffering = false;
	// Owner drawing covers rows only. Native list boxes can leave the unused
	// tail white, so finish that area in the same buffer before showing it.
	const auto count = SendMessageW(list, LB_GETCOUNT, 0, 0);
	RECT last {};
	if (count > 0)
		SendMessageW(list, LB_GETITEMRECT, count - 1, reinterpret_cast<LPARAM>(&last));
	RECT tail = client;
	tail.top = std::clamp(last.bottom, 0L, client.bottom);
	FillRect(target, &tail, background);
	DeleteObject(background);
}

LRESULT CALLBACK EffectListWindowProc(HWND list, UINT message, WPARAM w_param, LPARAM l_param, UINT_PTR, DWORD_PTR ref)
{
	auto& state = *reinterpret_cast<State*>(ref);
	switch (message)
	{
		case WM_STYLECHANGING:
			if (w_param == GWL_STYLE)
				reinterpret_cast<STYLESTRUCT*>(l_param)->styleNew &= ~(WS_VSCROLL | WS_HSCROLL);
			break;
		case WM_MOUSEWHEEL:
		{
			state.wheel_remainder += GET_WHEEL_DELTA_WPARAM(w_param);
			const int steps = state.wheel_remainder / WHEEL_DELTA;
			state.wheel_remainder %= WHEEL_DELTA;
			if (!steps)
				return 0;
			UINT lines = 3;
			SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
			if (lines == WHEEL_PAGESCROLL)
			{
				RECT client {};
				GetClientRect(list, &client);
				lines = std::max(1L, client.bottom / ScaleForDpi(list, ROW_HEIGHT));
			}
			ScrollRows(list, -steps * static_cast<int>(std::min(lines, 100U)));
			return 0;
		}
		case WM_SIZE:
			RefreshHelp(list, state);
			break;
		case WM_ERASEBKGND:
			return 1;
		case WM_PAINT:
		{
			PAINTSTRUCT paint {};
			HDC dc = BeginPaint(list, &paint);
			PaintList(list, dc, state);
			EndPaint(list, &paint);
			return 0;
		}
		case WM_PRINT:
		case WM_PRINTCLIENT:
			PaintList(list, reinterpret_cast<HDC>(w_param), state);
			return 0;
		case WM_SETCURSOR:
			if (LOWORD(l_param) == HTCLIENT && IsWindowEnabled(list))
			{
				POINT point {};
				GetCursorPos(&point);
				ScreenToClient(list, &point);
				const int row = RowAtPoint(list, MAKELPARAM(point.x, point.y));
				if (row >= 0 && row < static_cast<int>(state.order.size()))
				{
					SetCursor(LoadCursorW(nullptr, (RoleOfRow(list, row) != 1 && RoleOfRow(list, row) < effect::FirstWindows) &&
					                                       point.x < ScaleForDpi(list, 28)
					                                   ? IDC_SIZEALL
					                                   : IDC_HAND));
					return TRUE;
				}
			}
			break;
		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
		{
			const int row = RowAtPoint(list, l_param);
			if (row < 0)
				break;
			RECT rect {};
			GetClientRect(list, &rect);
			SetFocus(list);
			if (GET_X_LPARAM(l_param) >= rect.right - ScaleForDpi(list, 39))
			{
				const int effect = RoleOfRow(list, row);
				SelectRow(list, row);
				state.toggle(effect);
				return 0;
			}
			// Windows replaces the second DOWN in a rapid pair with DBLCLK.
			// Each switch press still toggles once; elsewhere retain native
			// list-box double-click behavior rather than starting another drag.
			if (message == WM_LBUTTONDBLCLK)
				break;
			if ((RoleOfRow(list, row) != 1 && RoleOfRow(list, row) < effect::FirstWindows) &&
			    GET_X_LPARAM(l_param) < ScaleForDpi(list, 28))
			{
				SelectRow(list, row);
				state.dragging = row;
				state.target = row;
				SetCapture(list);
				return 0;
			}
			break;
		}
		case WM_MOUSEMOVE:
			if (!state.tracking)
			{
				TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, list, 0 };
				TrackMouseEvent(&tracking);
				state.tracking = true;
			}
			{
				const int at = RowAtPoint(list, l_param);
				const int hover = at >= 0 && at < static_cast<int>(state.order.size()) ? at : -1;
				if (hover != state.hover)
				{
					const int previous = state.hover;
					state.hover = hover;
					RedrawRow(list, previous);
					RedrawRow(list, hover);
				}
			}
			if (state.dragging >= 0)
			{
				const int at = RowAtPoint(list, l_param);
				if (at != state.target)
				{
					state.target = at;
					InvalidateRect(list, nullptr, FALSE);
				}
				return 0;
			}
			break;
		case WM_MOUSELEAVE:
			state.tracking = false;
			RedrawRow(list, state.hover);
			state.hover = -1;
			break;
		case WM_LBUTTONUP:
			if (state.dragging >= 0)
			{
				const int from = state.dragging, to = RowAtPoint(list, l_param), source_role = RoleOfRow(list, from);
				state.dragging = state.target = -1;
				ReleaseCapture();
				InvalidateRect(list, nullptr, FALSE);
				if (to >= 0 && to != from)
					state.move(source_role, to);
				return 0;
			}
			break;
		case WM_CANCELMODE:
		case WM_CAPTURECHANGED:
			state.dragging = state.target = -1;
			InvalidateRect(list, nullptr, FALSE);
			break;
		case WM_KEYDOWN:
			if (w_param == VK_ESCAPE && state.dragging >= 0)
			{
				state.dragging = state.target = -1;
				ReleaseCapture();
				InvalidateRect(list, nullptr, FALSE);
				return 0;
			}
			if (w_param == VK_SPACE)
			{
				const int at = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
				if (at >= 0)
					state.toggle(RoleOfRow(list, at));
				return 0;
			}
			break;
		case WM_SYSKEYDOWN:
			if (w_param == VK_UP || w_param == VK_DOWN)
			{
				const int at = static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0)),
						  to = at + (w_param == VK_UP ? -1 : 1);
				if (at >= 0 && to >= 0 && to < static_cast<int>(state.order.size()))
					state.move(RoleOfRow(list, at), to);
				return 0;
			}
			break;
		case WM_NCDESTROY:
			RemoveWindowSubclass(list, EffectListWindowProc, 2);
			for (auto* button : { &state.up, &state.down })
				if (IsWindow(button->window))
					DestroyWindow(button->window);
			delete &state;
			return DefSubclassProc(list, message, w_param, l_param);
	}
	const auto result = DefSubclassProc(list, message, w_param, l_param);
	if (message == WM_KEYDOWN || message == LB_SETCURSEL || message == LB_SETTOPINDEX)
		Arrange(list, state);
	return result;
}

State* GetListState(HWND list)
{
	DWORD_PTR data = 0;
	return GetWindowSubclass(list, EffectListWindowProc, 2, &data) ? reinterpret_cast<State*>(data) : nullptr;
}
}

void AttachHeading(HWND heading, HWND list, bool& expanded, std::function<void()> changed)
{
	auto state = std::make_unique<Heading>(Heading { expanded, list, std::move(changed) });
	if (SetWindowSubclass(heading, HeadingProc, 3, reinterpret_cast<DWORD_PTR>(state.get())))
		state.release();
	ui::SetHelpText(heading, L"Expand / collapse");
}

void Layout(HWND list, const RECT& viewport, bool visible)
{
	if (auto state = GetListState(list))
	{
		state->viewport = viewport;
		state->arranged = true;
		state->visible = visible;
		Arrange(list, *state);
	}
}

bool RouteWheel(HWND target, WPARAM keys_and_delta, LPARAM screen_point)
{
	DWORD_PTR data = 0;
	if (!target || (!GetListState(target) && !GetWindowSubclass(target, HeadingProc, 3, &data) &&
	                !GetWindowSubclass(target, ScrollButtonProc, 4, &data)))
		return false;
	SendMessageW(target, WM_MOUSEWHEEL, keys_and_delta, screen_point);
	return true;
}

void Attach(HWND list, std::function<void(int)> toggle, std::function<void(int, int)> move)
{
	auto state = std::make_unique<State>();
	state->toggle = std::move(toggle);
	state->move = std::move(move);
	if (!SetWindowSubclass(list, EffectListWindowProc, 2, reinterpret_cast<DWORD_PTR>(state.get())))
		return;
	for (auto* button : { &state->up, &state->down })
	{
		button->list = list;
		button->direction = button == &state->up ? -1 : 1;
		button->window = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_NOTIFY,
		                                   0, 0, 0, 0, GetParent(list), nullptr, nullptr, nullptr);
		SetWindowSubclass(button->window, ScrollButtonProc, 4, reinterpret_cast<DWORD_PTR>(button));
		ui::SetHelpText(button->window, button->direction < 0 ? L"Scroll up" : L"Scroll down");
	}
	state.release();
}

void Update(HWND list, const std::vector<int>& order, const std::array<bool, effect::Count>& enabled, bool paused,
            int selected_role, bool powered, bool gamut_powered, bool clamp_powered, bool panel_powered, bool dither_powered)
{
	auto state = GetListState(list);
	if (!state)
		return;
	if (state->powered != powered || state->gamut_powered != gamut_powered || state->clamp_powered != clamp_powered ||
	    state->panel_powered != panel_powered || state->dither_powered != dither_powered)
	{
		state->powered = powered;
		state->gamut_powered = gamut_powered;
		state->clamp_powered = clamp_powered;
		state->panel_powered = panel_powered;
		state->dither_powered = dither_powered;
		InvalidateRect(list, nullptr, FALSE);
	}
	state->updating = true;
	const bool rebuild = !state->initialized || state->order != order;
	const bool selection_changed = state->selected_role != selected_role;
	if (!state->initialized || state->order != order || state->enabled != enabled || state->paused != paused)
	{
		const int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
		SendMessageW(list, WM_SETREDRAW, FALSE, 0);
		if (rebuild)
			SendMessageW(list, LB_RESETCONTENT, 0, 0);
		for (size_t i = 0; i < order.size(); ++i)
		{
			const int effect = order[i];
			if (!rebuild && state->enabled[effect] == enabled[effect] &&
			    (effect != effect::HdrGamma || state->paused == paused))
				continue;
			const std::wstring text =
				std::wstring(EFFECT_NAMES[effect]) + (!enabled[effect]                       ? L" (off)"
			                                          : effect == effect::HdrGamma && paused ? L" (paused)"
			                                                                                 : L" (on)");
			if (!rebuild)
				SendMessageW(list, LB_DELETESTRING, i, 0);
			const auto row = SendMessageW(list, rebuild ? LB_ADDSTRING : LB_INSERTSTRING, rebuild ? 0 : i,
			                              reinterpret_cast<LPARAM>(text.c_str()));
			SendMessageW(list, LB_SETITEMDATA, row, effect);
		}
		state->initialized = true;
		state->order = order;
		state->enabled = enabled;
		state->paused = paused;
		const auto selected = std::find(order.begin(), order.end(), selected_role);
		SendMessageW(list, LB_SETCURSEL, selected == order.end() ? -1 : static_cast<int>(selected - order.begin()), 0);
		if (!rebuild && !selection_changed) SendMessageW(list, LB_SETTOPINDEX, top, 0);
		SendMessageW(list, WM_SETREDRAW, TRUE, 0);
		InvalidateRect(list, nullptr, FALSE);
	}
	const auto selected = std::find(order.begin(), order.end(), selected_role);
	const int height = ScaleForDpi(list, ROW_HEIGHT),
			  row = selected == order.end() ? -1 : static_cast<int>(selected - order.begin());
	const bool height_changed = SendMessageW(list, LB_GETITEMHEIGHT, 0, 0) != height;
	if (height_changed)
		SendMessageW(list, LB_SETITEMHEIGHT, 0, height);
	if (SendMessageW(list, LB_GETCURSEL, 0, 0) != row)
		SendMessageW(list, LB_SETCURSEL, row, 0);
	state->selected_role = selected_role;
	if (rebuild || height_changed)
		RefreshHelp(list, *state);
	state->updating = false;
	Arrange(list, *state);
}

static bool DrawRow(const DRAWITEMSTRUCT& item)
{
	auto state = GetListState(item.hwndItem);
	if (!state || item.itemID == static_cast<UINT>(-1))
		return false;
	const int effect = static_cast<int>(item.itemData);
	const bool enabled = state->enabled[effect];
	const bool powered = effect == effect::Dithering ? state->dither_powered :
		effect == effect::HdrToSdr ? state->panel_powered :
		effect == effect::SrgbClamp ? state->clamp_powered :
		state->powered && (effect != effect::GamutExpansion || state->gamut_powered);
	const bool selected = (item.itemState & ODS_SELECTED) != 0;
	const auto rect = item.rcItem;
	auto dc = item.hDC;
	auto list = item.hwndItem;
	HBRUSH brush = CreateSolidBrush(selected ? ui::THEME_SELECTED_TAB : ui::THEME_SIDEBAR);
	FillRect(dc, &rect, brush);
	DeleteObject(brush);
	SetBkMode(dc, TRANSPARENT);
	if (selected)
	{
		RECT bar { rect.left, rect.top, rect.left + ScaleForDpi(list, 2), rect.bottom };
		brush = CreateSolidBrush(ui::THEME_SELECTION_LIGHT);
		FillRect(dc, &bar, brush);
		DeleteObject(brush);
	}
	// Drag grip, rendered only on demand.
	brush = CreateSolidBrush(ui::THEME_MUTED);
	if (effect != effect::HdrGamma && effect < effect::FirstWindows)
		for (int x : { 13, 18 })
			for (int y : { 12, 18, 24 })
			{
				RECT dot { rect.left + ScaleForDpi(list, x), rect.top + ScaleForDpi(list, y),
					       rect.left + ScaleForDpi(list, x + 2), rect.top + ScaleForDpi(list, y + 2) };
				FillRect(dc, &dot, brush);
			}
	DeleteObject(brush);
	auto font = reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0));
	auto old_font = SelectObject(dc, font);
	SetTextColor(dc, enabled && ((effect != effect::HdrGamma && effect != effect::GamutExpansion && effect != effect::SrgbClamp && effect != effect::HdrToSdr && effect != effect::Dithering) || powered) ? ui::THEME_TEXT : ui::THEME_MUTED);
	RECT label { rect.left + ScaleForDpi(list, 29), rect.top + ScaleForDpi(list, 1), rect.right - ScaleForDpi(list, 37),
		         rect.top + ScaleForDpi(list, 19) };
	DrawTextW(dc, EFFECT_NAMES[effect], -1, &label, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
	LOGFONTW small {};
	GetObjectW(font, sizeof(small), &small);
	small.lfHeight = -ScaleForDpi(list, ui::style::SECONDARY_TEXT_SIZE);
	HFONT sub_font = CreateFontIndirectW(&small);
	SelectObject(dc, sub_font);
	SetTextColor(dc, ui::THEME_MUTED);
	label.top = rect.top + ScaleForDpi(list, 19);
	label.bottom = rect.bottom - ScaleForDpi(list, 2);
	DrawTextW(dc,
	          effect == effect::HdrGamma && state->paused ? L"Paused by app"
	          : effect == effect::GamutExpansion          ? L"Experimental / HDR"
	          : effect == effect::Dithering              ? L"NVIDIA / monitor"
	          : effect == effect::HdrToSdr                ? L"Experimental / HDR"
	          : effect == effect::SrgbClamp                ? L"Monitor correction"
	          : effect >= effect::FirstWindows            ? L"All displays"
	          : effect != effect::HdrGamma                ? L"Creative look"
	                                                      : L"Monitor correction",
	          -1, &label, DT_SINGLELINE | DT_END_ELLIPSIS);
	SelectObject(dc, old_font);
	DeleteObject(sub_font);
	RECT toggle { rect.right - ScaleForDpi(list, 38), rect.top, rect.right, rect.bottom };
	ui::PaintToggle(list, dc, toggle, enabled, effect == effect::ColorFilters ? true : powered);
	// One physical pixel at group edges and between rows, without doubling
	// the shared boundary of adjacent items. Corrections use the same dark ink.
	HBRUSH line_ink = CreateSolidBrush(RGB(29, 31, 35));
	if (item.itemID == 0)
	{
		RECT edge { rect.left, rect.top, rect.right, rect.top + 1 };
		FillRect(dc, &edge, line_ink);
	}
	RECT edge { rect.left, rect.bottom - 1, rect.right, rect.bottom };
	FillRect(dc, &edge, line_ink);
	DeleteObject(line_ink);
	if (state->hover == static_cast<int>(item.itemID))
	{
		HBRUSH border = CreateSolidBrush(ui::THEME_SELECTION_LIGHT);
		FrameRect(dc, &rect, border);
		DeleteObject(border);
	}
	if (state->dragging >= 0 && state->target == static_cast<int>(item.itemID) && state->target != state->dragging)
	{
		RECT mark { rect.left, rect.top, rect.right, rect.top + ScaleForDpi(list, 2) };
		brush = CreateSolidBrush(ui::THEME_SELECTION_LIGHT);
		FillRect(dc, &mark, brush);
		DeleteObject(brush);
	}
	if (item.itemState & ODS_FOCUS)
	{
		RECT focus = rect;
		InflateRect(&focus, -2, -2);
		DrawFocusRect(dc, &focus);
	}
	return true;
}

bool Draw(const DRAWITEMSTRUCT& item)
{
	auto state = GetListState(item.hwndItem);
	if (!state || item.itemID == static_cast<UINT>(-1))
		return false;
	if (state->buffering)
		return DrawRow(item);
	paint::Buffer buffer(item.hDC, item.rcItem);
	if (!buffer)
		return true;
	auto local = item;
	local.hDC = buffer.DeviceContext();
	return DrawRow(local);
}
}

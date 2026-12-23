#include "display_cards.h"
#include <memory>
#include <vector>

namespace cards
{
struct Screen
{
	RECT area {};
	std::wstring name, caption;
	HWND window = nullptr;
	bool show_tabs = true;
	std::unique_ptr<Canvas> card;
	~Screen() { if (window) DestroyWindow(window); }
};

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
	switch (message)
	{
		case WM_ERASEBKGND: return 1;
		case WM_SETCURSOR:
		case WM_MOUSEMOVE:
		{
			const auto* s = reinterpret_cast<Screen*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			POINT pt {};
			GetCursorPos(&pt);
			ScreenToClient(hwnd, &pt);
			const bool tabs = s && s->card && s->show_tabs && s->card->Hit(pt.x, pt.y);
			SetCursor(tabs ? LoadCursorW(nullptr, IDC_HAND) : nullptr);
			return TRUE;
		}
		case WM_ACTIVATEAPP:
			if (!w) PostQuitMessage(0);
			return 0;
		case WM_DISPLAYCHANGE:
		case WM_CLOSE: PostQuitMessage(0); return 0;
		case WM_PAINT:
		{
			PAINTSTRUCT paint {};
			auto dc = BeginPaint(hwnd, &paint);
			auto* screen = reinterpret_cast<Screen*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			if (screen && screen->card)
			{
				const RECT& r = paint.rcPaint;
				BitBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, screen->card->dc, r.left, r.top, SRCCOPY);
			}
			EndPaint(hwnd, &paint);
			return 0;
		}
	}
	return DefWindowProcW(hwnd, message, w, l);
}

using Screens = std::vector<std::unique_ptr<Screen>>;
static Screens Discover()
{
	UINT32 path_count = 0, mode_count = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count)) return {};
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
	if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr)) return {};
	Screens screens;
	for (UINT32 i = 0; i < path_count; ++i)
	{
		const auto& source = paths[i].sourceInfo;
		const auto& target = paths[i].targetInfo;
		DISPLAYCONFIG_SOURCE_DEVICE_NAME device {};
		device.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(device), source.adapterId, source.id };
		if (DisplayConfigGetDeviceInfo(&device.header)) continue;
		DISPLAYCONFIG_TARGET_DEVICE_NAME monitor {};
		monitor.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(monitor), target.adapterId, target.id };
		std::wstring caption = device.viewGdiDeviceName;
		if (!DisplayConfigGetDeviceInfo(&monitor.header) && monitor.monitorFriendlyDeviceName[0])
			caption = monitor.monitorFriendlyDeviceName;
		if (target.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL) caption += L" DP";
		if (target.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI) caption += L" HDMI";
		DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color {};
		color.header = { DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(color), target.adapterId, target.id };
		// Newer Windows versions distinguish SDR with automatic color management from HDR.
		struct ModeInfo
		{
			DISPLAYCONFIG_DEVICE_INFO_HEADER header;
			UINT32 flags, encoding, bits, mode;
		} modern {};
		modern.header = { static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15), sizeof(modern), target.adapterId, target.id };
		if (!DisplayConfigGetDeviceInfo(&modern.header))
			caption += modern.mode == 2 ? L"    /    HDR" : modern.mode == 1 ? L"    /    Wide color" : L"    /    SDR";
		else if (!DisplayConfigGetDeviceInfo(&color.header))
			caption += color.advancedColorEnabled ? L"    /    HDR" : L"    /    SDR";
		auto existing = std::find_if(screens.begin(), screens.end(),
			[&](const auto& screen) { return screen->name == device.viewGdiDeviceName; });
		if (existing != screens.end())
		{
			(*existing)->caption += L"   +   " + caption;
			continue;
		}
		if (source.modeInfoIdx >= mode_count || modes[source.modeInfoIdx].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) continue;
		const auto& mode = modes[source.modeInfoIdx].sourceMode;
		auto screen = std::make_unique<Screen>();
		screen->area = { mode.position.x, mode.position.y, mode.position.x + LONG(mode.width), mode.position.y + LONG(mode.height) };
		screen->name = device.viewGdiDeviceName;
		screen->caption = caption + L"    /    " + std::to_wstring(mode.width) + L" × " + std::to_wstring(mode.height);
		if (!mode.position.x && !mode.position.y) screens.insert(screens.begin(), std::move(screen));
		else screens.push_back(std::move(screen));
	}
	return screens;
}

int Run(const std::wstring& requested, bool check)
{
	auto screens = Discover();
	if (screens.empty()) throw std::runtime_error("No display available");
	size_t selected = 0;
	for (size_t i = 0; i < screens.size(); ++i)
		if (screens[i]->name == requested) selected = i;
	WNDCLASSW wc {};
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"MonitorMageSdrCards";
	wc.lpfnWndProc = WindowProc;
	if (!RegisterClassW(&wc)) throw std::runtime_error("Cannot register pattern viewer");
	int page = 0;
	bool all = check, labels = true;
	const auto draw = [&]()
	{
		for (size_t i = 0; i < screens.size(); ++i)
		{
			auto& s = *screens[i];
			if (!all && i != selected) continue;
			const auto& r = s.area;
			const int width = r.right - r.left, height = r.bottom - r.top;
			if (!s.window)
			{
				s.window = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"MonitorMage Display Tests",
					WS_POPUP, r.left, r.top, width, height, nullptr, nullptr, wc.hInstance, nullptr);
				if (!s.window) throw std::runtime_error("Cannot open display");
				SetWindowLongPtrW(s.window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s));
			}
			if (!s.card) s.card = std::make_unique<Canvas>(width, height);
			s.show_tabs = labels;
			s.card->Draw(page, labels, s.caption, all);
			if (check) continue;
			SetWindowPos(s.window, HWND_TOPMOST, r.left, r.top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
			RedrawWindow(s.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
		}
		if (!check) SetForegroundWindow(screens[selected]->window);
		if (!all)
			for (auto& s : screens)
				if (s != screens[selected] && s->card)
				{
					ShowWindow(s->window, SW_HIDE);
					s->card.reset();
				}
	};
	if (check)
	{
		for (page = 0; page < COUNT; ++page) draw();
		return 0;
	}
	draw();
	MSG msg {};
	while (GetMessageW(&msg, nullptr, 0, 0) > 0)
	{
		if (msg.message == WM_KEYDOWN || msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN)
		{
			if (msg.message == WM_KEYDOWN && (msg.lParam & (1LL << 30))) continue;
			WPARAM key = msg.message == WM_KEYDOWN ? msg.wParam : msg.message == WM_LBUTTONDOWN ? VK_RIGHT : VK_LEFT;
			if (msg.message == WM_LBUTTONDOWN)
			{
				const auto* s = reinterpret_cast<Screen*>(GetWindowLongPtrW(msg.hwnd, GWLP_USERDATA));
				if (!labels) key = 'H';
				else if (s && s->card)
				{
					const auto hit = s->card->Hit(LOWORD(msg.lParam), HIWORD(msg.lParam));
					if (hit) key = hit;
				}
			}
			if (key == VK_ESCAPE) break;
			if (key >= '1' && key <= '4') page = static_cast<int>(key - '1');
			else if (key == VK_SPACE || key == VK_RIGHT) page = (page + 1) % COUNT;
			else if (key == VK_LEFT) page = (page + COUNT - 1) % COUNT;
			else if (key == 'H') labels = !labels;
			else if (key == 'M') all = !all;
			else if (key == VK_TAB)
			{
				selected = (selected + 1) % screens.size();
				all = false;
			}
			else continue;
			draw();
		}
		else DispatchMessageW(&msg);
	}
	return 0;
}
}

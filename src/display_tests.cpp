// Standalone renderer. Only the editor holds the current driver's restoration state.
#include "dither_trial.h"
#include "gradient_preview.h"
#include "display_cards.h"
#include <shellapi.h>
#include <random>
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <DirectXPackedVector.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
void Require(bool ok, const char* message)
{
	if (!ok) throw std::runtime_error(message);
}

using Pixel = DirectX::PackedVector::XMHALF4;

struct Pattern
{
	dither::Buttons buttons;
	HWND window = nullptr;
	Microsoft::WRL::ComPtr<ID3D11Device> device;
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
	Microsoft::WRL::ComPtr<IDXGISwapChain1> swap;
	Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
	std::vector<Pixel> pixels;
	int width = 0, height = 0;
	~Pattern() { if (window) DestroyWindow(window); }

	void Create(const std::wstring& display, bool hdr)
	{
		const auto check = [](HRESULT status)
		{
			if (FAILED(status)) throw std::runtime_error("Cannot create the gradient");
		};
		Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
		check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
		Microsoft::WRL::ComPtr<IDXGIAdapter1> selected;
		RECT area {};
		for (UINT a = 0; !selected; ++a)
		{
			Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
			const auto adapter_status = factory->EnumAdapters1(a, &adapter);
			if (adapter_status == DXGI_ERROR_NOT_FOUND) break;
			check(adapter_status);
			for (UINT o = 0;; ++o)
			{
				Microsoft::WRL::ComPtr<IDXGIOutput> output;
				const auto output_status = adapter->EnumOutputs(o, &output);
				if (output_status == DXGI_ERROR_NOT_FOUND) break;
				check(output_status);
				DXGI_OUTPUT_DESC desc {};
				check(output->GetDesc(&desc));
				if (display == desc.DeviceName)
				{
					selected = adapter;
					Microsoft::WRL::ComPtr<IDXGIOutput6> modern_output;
					check(output.As(&modern_output));
					DXGI_OUTPUT_DESC1 actual {};
					check(modern_output->GetDesc1(&actual));
					Require((actual.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) == hdr, "Display mode changed");
					area = desc.DesktopCoordinates;
					break;
				}
			}
		}
		if (!selected) throw std::runtime_error("The selected display is unavailable");
		check(D3D11CreateDevice(selected.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
		                        D3D11_SDK_VERSION, &device, nullptr, &context));
		width = area.right - area.left;
		height = area.bottom - area.top;
		Require(width >= 640 && height >= 480 && width <= 16384 && height <= 16384, "Unsupported resolution");
		WNDCLASSW window_class {};
		window_class.style = CS_DBLCLKS;
		window_class.lpfnWndProc = [](HWND hwnd, UINT message, WPARAM w, LPARAM l) -> LRESULT
		{
			if (message == WM_SETCURSOR && LOWORD(l) == HTCLIENT)
			{
				auto* controls = reinterpret_cast<const dither::Buttons*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
				POINT point {};
				GetCursorPos(&point);
				ScreenToClient(hwnd, &point);
				SetCursor(LoadCursorW(nullptr, controls && controls->Hit(point) ? IDC_HAND : IDC_ARROW));
				return TRUE;
			}
			if (message == WM_DISPLAYCHANGE) PostQuitMessage(0);
			return DefWindowProcW(hwnd, message, w, l);
		};
		window_class.hInstance = GetModuleHandleW(nullptr);
		window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		window_class.lpszClassName = L"MonitorMageDisplayTests";
		RegisterClassW(&window_class);
		window = CreateWindowExW(WS_EX_TOPMOST, window_class.lpszClassName, L"MonitorMage Display Tests",
			WS_POPUP, area.left, area.top, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (!window) throw std::runtime_error("Cannot create the gradient window");
		SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&buttons));
		DXGI_SWAP_CHAIN_DESC1 desc {};
		desc.Width = width; desc.Height = height;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		check(factory->CreateSwapChainForHwnd(device.Get(), window, &desc, nullptr, nullptr, &swap));
		Microsoft::WRL::ComPtr<IDXGISwapChain3> modern;
		check(swap.As(&modern));
		UINT support = 0;
		check(modern->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, &support));
		if (!(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
			throw std::runtime_error("The gradient color space cannot be presented on this output");
		check(modern->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
		check(swap->GetBuffer(0, IID_PPV_ARGS(&buffer)));
		pixels.resize(static_cast<size_t>(width) * height);
		const int header = Header();
		const int gap = std::max(2, height / 180);
		for (int row = 0; row < 3; ++row)
		{
			const int top = header + (height - header) * row / 3;
			const int bottom = header + (height - header) * (row + 1) / 3;
			dither::FillGradient(&pixels[top * width], width, row, hdr);
			for (int y = top + 1; y < bottom - gap; ++y)
				std::copy_n(&pixels[top * width], width, &pixels[y * width]);
		}
	}

	int Header() const { return std::clamp(width / 12, 90, height / 4); }

	void Show(const dither::Trial& trial, bool visible)
	{
		const auto title = trial.Title();
		const int h = Header();
		BITMAPINFO info {};
		info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -h, 1, 32, BI_RGB };
		void* bits = nullptr;
		HDC dc = CreateCompatibleDC(nullptr);
		HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (!dc || !bitmap)
		{
			DeleteObject(bitmap);
			DeleteDC(dc);
			throw std::runtime_error("Cannot draw the controls");
		}
		auto old = SelectObject(dc, bitmap);
		RECT area { 0, 0, width, h };
		SetDCBrushColor(dc, RGB(41, 46, 54));
		FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
		SetBkMode(dc, TRANSPARENT);
		const int pad = width / 40;
		const auto text = [&](const wchar_t* value, int y, int size, COLORREF color, bool right = false)
		{
			HFONT font = CreateFontW(-size, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
				0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
			auto previous = SelectObject(dc, font);
			SetTextColor(dc, color);
			RECT bounds { pad, y, width - pad, h };
			DrawTextW(dc, value, -1, &bounds, DT_SINGLELINE | DT_NOPREFIX | (right ? DT_RIGHT : DT_LEFT));
			SelectObject(dc, previous);
			DeleteObject(font);
		};
		const auto accent = RGB(96, 193, 239);
		const auto muted = RGB(187, 198, 211);
		const int caption_size = std::min(h / 5, width / 53);
		text(title.c_str(), h / 14, std::min(h / 3, width / 32), RGB(245, 248, 252));
		text(trial.blind ? L"BLIND A/B" : L"DISPLAY TESTS", h / 9, caption_size, accent, true);
		buttons = trial.Controls(width, h);
		auto font = CreateFontW(-std::min(caption_size, width / 72 + 2), 0, 0, 0, FW_MEDIUM,
			FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
		auto previous = SelectObject(dc, font);
		for (int i = 0; i < buttons.count; ++i)
		{
			auto& button = buttons.items[i];
			SetDCBrushColor(dc, button.selected ? RGB(66, 80, 94) : RGB(54, 60, 69));
			FillRect(dc, &button.bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
			SetTextColor(dc, !button.enabled ? RGB(125, 133, 142) : button.selected ? accent : muted);
			DrawTextW(dc, button.label, -1, &button.bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		}
		SelectObject(dc, previous);
		DeleteObject(font);
		GdiFlush();
		for (int i = 0; i < width * h; ++i)
		{
			const auto rgb = static_cast<DWORD*>(bits)[i];
			const auto linear = [](DWORD b) { const float v = (b & 255) / 255.f; return v * v; };
			pixels[i] = Pixel(linear(rgb >> 16), linear(rgb >> 8), linear(rgb), 1.f);
		}
		SelectObject(dc, old);
		DeleteObject(bitmap);
		DeleteDC(dc);
		context->UpdateSubresource(buffer.Get(), 0, nullptr, pixels.data(), width * sizeof(Pixel), 0);
		Require(SUCCEEDED(swap->Present(1, 0)), "Presentation failed");
		if (visible && !IsWindowVisible(window))
		{
			ShowWindow(window, SW_SHOW);
			SetForegroundWindow(window);
			// A stationary pointer may still show the startup cursor until the first move.
			POINT pointer {};
			if (GetCursorPos(&pointer) && WindowFromPoint(pointer) == window)
				SetCursor(LoadCursorW(nullptr, IDC_ARROW));
		}
	}
};

int Run(HWND editor, const std::wstring& display, dither::Trial trial, bool hdr)
{
	Pattern pattern;
	pattern.Create(display, hdr);
	const auto preview = [&]()
	{
		DWORD_PTR confirmed = 0;
		Require(SendMessageTimeoutW(editor, dither::PREVIEW, trial.Current(), GetCurrentProcessId(),
			SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &confirmed) && confirmed, "Mode unavailable");
		pattern.Show(trial, true);
	};
	preview();
	const auto start = GetTickCount64();
	bool focused = false;
	UINT pressed = 0;
	while (GetTickCount64() - start < 180000 && IsWindow(editor) && IsWindow(pattern.window))
	{
		MSG message {};
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_CLOSE || message.message == WM_QUIT || message.message == WM_DISPLAYCHANGE)
				return 0;
			UINT key = 0;
			if (message.message == WM_KEYDOWN && !(message.lParam & (1LL << 30)))
				key = static_cast<UINT>(message.wParam);
			else if (message.hwnd == pattern.window &&
			         (message.message == WM_LBUTTONDOWN || message.message == WM_LBUTTONUP))
			{
				const auto hit = pattern.buttons.Hit({ SHORT(LOWORD(message.lParam)), SHORT(HIWORD(message.lParam)) });
				if (message.message == WM_LBUTTONDOWN)
				{
					pressed = hit;
					if (pressed) SetCapture(pattern.window);
				}
				else
				{
					if (GetCapture() == pattern.window && pressed == hit) key = hit;
					ReleaseCapture();
					pressed = 0;
				}
			}
			if (key)
			{
				if (key == VK_ESCAPE) return 0;
				if (key == VK_RETURN)
				{
					if (!trial.blind || trial.revealed) return dither::KEEP + trial.Current();
					trial.revealed = true;
					pattern.Show(trial, true);
				}
				else if (trial.Choose(key)) preview();
			}
			DispatchMessageW(&message);
		}
		if (GetForegroundWindow() == pattern.window) focused = true;
		else if (focused || GetTickCount64() - start > 10000) return 0;
		MsgWaitForMultipleObjects(0, nullptr, FALSE, 200, QS_ALLINPUT);
	}
	return 0;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	int count = 0;
	auto raw = CommandLineToArgvW(GetCommandLineW(), &count);
	if (!raw) return 1;
	const std::vector<std::wstring> args(raw, raw + count);
	LocalFree(raw);
	try
	{
		if (count == 2 && args[1] == L"--check-preview")
		{
			HWND owner = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 800, 480,
				nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
			Require(owner != nullptr, "Preview host unavailable");
			dither::GradientPreview preview;
			for (bool hdr : { false, true })
			{
				Require(preview.Show(owner, { 10, 10, 780, 400 }, hdr, 4), "FP16 preview unavailable");
				preview.RequestFrame();
				Require(preview.Show(owner, { 10, 10, 780, 400 }, hdr, 4), "Preview reuse failed");
			}
			preview.Reset();
			DestroyWindow(owner);
			return 0;
		}
		if (count == 1 || args[1] == L"--patterns" || args[1] == L"--check-patterns")
			return cards::Run(count >= 3 ? args[2] : L"", count > 1 && args[1] == L"--check-patterns");
		if (count == 3 && (args[1] == L"--check-render" || args[1] == L"--check-render-hdr"))
		{
			Pattern pattern;
			pattern.Create(args[2], args[1] == L"--check-render-hdr");
			Require(reinterpret_cast<HCURSOR>(GetClassLongPtrW(pattern.window, GCLP_HCURSOR)) ==
			        LoadCursorW(nullptr, IDC_ARROW), "Missing arrow cursor");
			pattern.Show(dither::Trial(2, -1, 7, false), false);
			pattern.Show(dither::Trial(2, 0, 7, true), false);
			return 0;
		}
		if (count != 8 || args[1] != L"--test")
		{
			MessageBoxW(nullptr, L"Open MonitorMage, choose Dithering under Corrections and click Test modes or Blind A/B.",
				L"MonitorMage Display Tests", MB_ICONINFORMATION);
			return 0;
		}
		const auto editor = reinterpret_cast<HWND>(std::stoull(args[2]));
		const int other = std::stoi(args[5]);
		dither::Trial trial(std::stoi(args[4]), other, std::stoul(args[6]), other >= 0 && (std::random_device{}() & 1));
		return Run(editor, args[3], trial, args[7] == L"1");
	}
	catch (const std::exception&)
	{
		if (count == 1 || args[1] == L"--patterns")
			MessageBoxW(nullptr, L"Could not open the display patterns. Check your screens and try again.",
			            L"MonitorMage Display Tests", MB_ICONWARNING);
		return 1;
	}
}

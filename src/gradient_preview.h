#pragma once
#include "dither_gradient.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <DirectXPackedVector.h>
#include <wrl/client.h>
#include <algorithm>
#include <vector>

namespace dither
{
inline void FillGradient(DirectX::PackedVector::XMHALF4* line, int width, int row, bool hdr)
{
	for (int x = 0; x < width; ++x)
	{
		const float v = Gradient(row, float(x) / (width - 1), hdr);
		line[x] = DirectX::PackedVector::XMHALF4(v, v, v, 1.f);
	}
}

// Keep the FP16 surface separate from the editor's 8-bit GDI frame.
// A static gradient needs one presentation, with no idle rendering loop.
class GradientPreview
{
	HWND window = nullptr;
	Microsoft::WRL::ComPtr<IDXGISwapChain1> swap;
	RECT bounds {};
	bool hdr = false;
	int gap = 0;
	bool refresh = false;

	bool Create(HWND owner)
	{
		WNDCLASSW wc {};
		wc.lpfnWndProc = DefWindowProcW;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.lpszClassName = L"MonitorMageGradient";
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
		const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
		window = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_CHILD | WS_DISABLED,
			bounds.left, bounds.top, width, height, owner, nullptr, wc.hInstance, nullptr);
		if (!window) return false;

		using Microsoft::WRL::ComPtr;
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		ComPtr<IDXGIDevice> dxgi;
		ComPtr<IDXGIAdapter> adapter;
		ComPtr<IDXGIFactory2> factory;
		if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
			D3D11_SDK_VERSION, &device, nullptr, &context)) || FAILED(device.As(&dxgi)) ||
			FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;
		DXGI_SWAP_CHAIN_DESC1 desc {};
		desc.Width = width;
		desc.Height = height;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		if (FAILED(factory->CreateSwapChainForHwnd(device.Get(), window, &desc, nullptr, nullptr, &swap))) return false;
		factory->MakeWindowAssociation(owner, DXGI_MWA_NO_ALT_ENTER);
		ComPtr<IDXGISwapChain3> modern;
		constexpr auto space = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
		UINT flags = 0;
		if (FAILED(swap.As(&modern)) || FAILED(modern->CheckColorSpaceSupport(space, &flags)) ||
			!(flags & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) || FAILED(modern->SetColorSpace1(space))) return false;

		return Present();
	}

	bool Present()
	{
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
		if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&buffer)))) return false;
		buffer->GetDevice(&device);
		device->GetImmediateContext(&context);
		const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
		using Pixel = DirectX::PackedVector::XMHALF4;
		std::vector<Pixel> pixels(static_cast<size_t>(width) * height, Pixel(0.f, 0.f, 0.f, 1.f));
		for (int row = 0; row < 3; ++row)
		{
			const int top = (height + gap) * row / 3;
			const int end = (height + gap) * (row + 1) / 3 - gap;
			auto* line = pixels.data() + top * width;
			FillGradient(line, width, row, hdr);
			for (int y = top + 1; y < end; ++y)
				std::copy_n(line, width, pixels.data() + y * width);
		}
		context->UpdateSubresource(buffer.Get(), 0, nullptr, pixels.data(), width * sizeof(Pixel), 0);
		if (FAILED(swap->Present(0, 0))) return false;
		if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNOACTIVATE);
		refresh = false;
		return true;
	}

public:
	GradientPreview() = default;
	GradientPreview(const GradientPreview&) = delete;
	GradientPreview& operator=(const GradientPreview&) = delete;
	~GradientPreview() { Reset(); }

	void RequestFrame() { refresh = true; }

	void Reset()
	{
		swap.Reset();
		if (window) DestroyWindow(window);
		window = nullptr;
	}

	bool Show(HWND owner, RECT rect, bool use_hdr, int spacing)
	{
		if (window && EqualRect(&bounds, &rect) && hdr == use_hdr && gap == spacing)
		{
			if (!refresh) return true;
			try { if (Present()) return true; }
			catch (const std::bad_alloc&) {}
		}
		Reset();
		bounds = rect;
		hdr = use_hdr;
		gap = spacing;
		if (rect.right - rect.left < 2 || rect.bottom - rect.top < 3 + 2 * gap) return false;
		try
		{
			if (Create(owner)) return true;
		}
		catch (const std::bad_alloc&) {}
		Reset();
		return false;
	}
};
}

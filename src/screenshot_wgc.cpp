// Windows Graphics Capture for HDR and for an empty SDR desktop frame.
// HDR stays in floating-point scRGB. SDR uses encoded BGRA8.
#include "screenshot.h"
#include <d3d11.h>
#include <dxgi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <wrl/client.h>
#include <cstring>

namespace screenshot
{
Image CaptureMonitorFrame(HMONITOR monitor, bool hdr, ID3D11Device* device, ID3D11DeviceContext* context)
{
	namespace Capture = winrt::Windows::Graphics::Capture;
	namespace CaptureDx = winrt::Windows::Graphics::DirectX;
	using Microsoft::WRL::ComPtr;
	struct Apartment
	{
		Apartment() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
		~Apartment() { winrt::uninit_apartment(); }
	};
	try
	{
		const Apartment apartment;
		if (!Capture::GraphicsCaptureSession::IsSupported())
			throw std::runtime_error("Windows screen capture is unavailable on this PC");
		const auto factory = winrt::get_activation_factory<Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
		Capture::GraphicsCaptureItem item { nullptr };
		winrt::check_hresult(factory->CreateForMonitor(monitor, winrt::guid_of<Capture::GraphicsCaptureItem>(),
		                                              winrt::put_abi(item)));
		ComPtr<IDXGIDevice> dxgi_device;
		winrt::check_hresult(device->QueryInterface(IID_PPV_ARGS(&dxgi_device)));
		winrt::com_ptr<IInspectable> inspectable;
		winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi_device.Get(), inspectable.put()));
		const auto direct_device = inspectable.as<CaptureDx::Direct3D11::IDirect3DDevice>();
		struct CaptureLifetime
		{
			Capture::Direct3D11CaptureFramePool pool { nullptr };
			Capture::GraphicsCaptureSession session { nullptr };
			~CaptureLifetime()
			{
				try
				{
					if (session)
						session.Close();
					if (pool)
						pool.Close();
				}
				catch (...) {}
			}
		} capture;
		capture.pool = Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(direct_device,
			hdr ? CaptureDx::DirectXPixelFormat::R16G16B16A16Float :
			      CaptureDx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 1, item.Size());
		capture.session = capture.pool.CreateCaptureSession(item);
		// This optional property arrived after the first supported capture API.
		try
		{
			capture.session.IsCursorCaptureEnabled(false);
		}
		catch (const winrt::hresult_error&) {}
		struct Event
		{
			HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
			~Event() { if (handle) CloseHandle(handle); }
		};
		const auto ready = std::make_shared<Event>();
		if (!ready->handle)
			throw std::runtime_error("Windows could not prepare the screenshot");
		const auto arrived = capture.pool.FrameArrived(winrt::auto_revoke,
			[ready](auto&&, auto&&) { SetEvent(ready->handle); });
		capture.session.StartCapture();
		if (WaitForSingleObject(ready->handle, 2000) != WAIT_OBJECT_0)
			throw std::runtime_error("No screen image was available. Try again");
		const auto frame = capture.pool.TryGetNextFrame();
		if (!frame)
			throw std::runtime_error("No screen image was available. Try again");
		const auto size = frame.ContentSize();
		if (size.Width != item.Size().Width || size.Height != item.Size().Height)
			throw std::runtime_error("The display changed while taking the screenshot. Try again");
		const auto access = frame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
		ComPtr<ID3D11Texture2D> texture;
		winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&texture)));
		D3D11_TEXTURE2D_DESC desc {};
		texture->GetDesc(&desc);
		if (desc.Format != (hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM) || size.Width <= 0 || size.Height <= 0 ||
		    static_cast<UINT>(size.Width) > desc.Width || static_cast<UINT>(size.Height) > desc.Height)
			throw std::runtime_error("Windows did not provide a complete screen image");
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;
		ComPtr<ID3D11Texture2D> staging;
		winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, &staging));
		context->CopyResource(staging.Get(), texture.Get());
		D3D11_MAPPED_SUBRESOURCE mapped {};
		winrt::check_hresult(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
		struct Mapping
		{
			ID3D11DeviceContext* context;
			ID3D11Texture2D* texture;
			~Mapping() { context->Unmap(texture, 0); }
		} mapping { context, staging.Get() };
		Image image;
		image.width = static_cast<unsigned>(size.Width);
		image.height = static_cast<unsigned>(size.Height);
		image.hdr = hdr;
		image.matrix_in_capture = true;
		image.pixels.resize(static_cast<size_t>(image.width) * image.height);
		for (UINT y = 0; y < image.height; ++y)
			for (UINT x = 0; x < image.width; ++x)
			{
				if (!hdr)
				{
					const auto p = static_cast<const std::uint8_t*>(mapped.pData) + y * mapped.RowPitch + x * 4;
					image.pixels[static_cast<size_t>(y) * image.width + x] =
						{ p[2] / 255.f, p[1] / 255.f, p[0] / 255.f };
					continue;
				}
				std::array<std::uint16_t, 4> values;
				const auto pixel = static_cast<const std::uint8_t*>(mapped.pData) + y * mapped.RowPitch + x * 8;
				std::memcpy(values.data(), pixel, sizeof(values));
				image.pixels[static_cast<size_t>(y) * image.width + x] =
					{ HalfToFloat(values[0]), HalfToFloat(values[1]), HalfToFloat(values[2]) };
			}
		return image;
	}
	catch (const winrt::hresult_error&)
	{
		throw std::runtime_error("Windows could not capture this display. Try a windowed or borderless game");
	}
}
}

// On-demand display capture with one retry for blank frames. No D3D device or capture
// session survives the request, and no display settings are changed.
#include "screenshot.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstring>

namespace screenshot
{
Image CaptureMonitorFrame(HMONITOR monitor, bool hdr, ID3D11Device* device, ID3D11DeviceContext* context);
namespace
{
using Microsoft::WRL::ComPtr;

void Check(HRESULT result, const char* operation)
{
	if (FAILED(result))
		throw std::runtime_error(operation);
}

struct AcquiredFrame
{
	IDXGIOutputDuplication* duplication;
	~AcquiredFrame() { duplication->ReleaseFrame(); }
};

struct MappedTexture
{
	ID3D11DeviceContext* context;
	ID3D11Texture2D* texture;
	~MappedTexture() { context->Unmap(texture, 0); }
};

Image CaptureSdrGdi(const DXGI_OUTPUT_DESC& display)
{
	const int width = display.DesktopCoordinates.right - display.DesktopCoordinates.left;
	const int height = display.DesktopCoordinates.bottom - display.DesktopCoordinates.top;
	if (width <= 0 || height <= 0)
		throw std::runtime_error("The selected display has no screen image");
	struct ScreenDc
	{
		HDC value = GetDC(nullptr);
		~ScreenDc() { if (value) ReleaseDC(nullptr, value); }
	} screen;
	struct MemoryDc
	{
		HDC value;
		~MemoryDc() { if (value) DeleteDC(value); }
	} memory { CreateCompatibleDC(screen.value) };
	BITMAPINFO info {};
	info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	void* bits = nullptr;
	struct Bitmap
	{
		HBITMAP value;
		~Bitmap() { if (value) DeleteObject(value); }
	} bitmap { CreateDIBSection(screen.value, &info, DIB_RGB_COLORS, &bits, nullptr, 0) };
	if (!screen.value || !memory.value || !bitmap.value || !bits)
		throw std::runtime_error("Windows could not prepare the screenshot");
	const auto previous = SelectObject(memory.value, bitmap.value);
	const bool copied = BitBlt(memory.value, 0, 0, width, height, screen.value, display.DesktopCoordinates.left,
	                           display.DesktopCoordinates.top, SRCCOPY | CAPTUREBLT) != FALSE;
	SelectObject(memory.value, previous);
	if (!copied)
		throw std::runtime_error("Windows could not copy the screen image");
	GdiFlush();
	Image image;
	image.width = static_cast<unsigned>(width);
	image.height = static_cast<unsigned>(height);
	image.matrix_in_capture = true;
	image.pixels.resize(static_cast<size_t>(width) * height);
	const auto pixels = static_cast<const std::uint8_t*>(bits);
	for (size_t i = 0; i < image.pixels.size(); ++i)
		image.pixels[i] = { pixels[i * 4 + 2] / 255.0f, pixels[i * 4 + 1] / 255.0f, pixels[i * 4] / 255.0f };
	return image;
}

std::array<float, 3> ReadPixel(const std::uint8_t* pixel, DXGI_FORMAT format, bool pq)
{
	if (format == DXGI_FORMAT_R16G16B16A16_FLOAT)
	{
		std::array<std::uint16_t, 4> values;
		std::memcpy(values.data(), pixel, sizeof(values));
		return { HalfToFloat(values[0]), HalfToFloat(values[1]), HalfToFloat(values[2]) };
	}
	std::array<float, 3> rgb;
	if (format == DXGI_FORMAT_R10G10B10A2_UNORM)
	{
		std::uint32_t packed;
		std::memcpy(&packed, pixel, sizeof(packed));
		rgb = { (packed & 1023) / 1023.0f, ((packed >> 10) & 1023) / 1023.0f,
		        ((packed >> 20) & 1023) / 1023.0f };
	}
	else
		rgb = { pixel[2] / 255.0f, pixel[1] / 255.0f, pixel[0] / 255.0f };
	if (pq)
	{
		for (auto& value : rgb)
			value = static_cast<float>(color::PqToNits(value) / 80.0);
		rgb = Linear2020To709(rgb);
	}
	return rgb;
}
}

bool HasPicture(const Image& image)
{
	return std::any_of(image.pixels.begin(), image.pixels.end(), [](const auto& rgb) {
		return rgb[0] > 0 || rgb[1] > 0 || rgb[2] > 0;
	});
}

static Image CaptureOnce(const std::wstring& display_name, bool expect_hdr, bool retry, HMONITOR& target)
{
	ComPtr<IDXGIFactory1> factory;
	Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "Cannot find displays");
	ComPtr<IDXGIAdapter1> adapter;
	ComPtr<IDXGIOutput> output;
	DXGI_OUTPUT_DESC display {};
	bool found = false;
	for (UINT a = 0; !found; ++a)
	{
		const HRESULT adapter_result = factory->EnumAdapters1(a, &adapter);
		if (adapter_result == DXGI_ERROR_NOT_FOUND)
			break;
		Check(adapter_result, "Cannot read the graphics adapter");
		for (UINT o = 0;; ++o)
		{
			const HRESULT output_result = adapter->EnumOutputs(o, &output);
			if (output_result == DXGI_ERROR_NOT_FOUND)
				break;
			Check(output_result, "Cannot read the display output");
			Check(output->GetDesc(&display), "Cannot read display");
			if (display.AttachedToDesktop && display_name == display.DeviceName)
			{
				found = true;
				break;
			}
			output.Reset();
		}
		if (!found)
			adapter.Reset();
	}
	if (!found || (target && display.Monitor != target))
		throw std::runtime_error("The selected display is no longer connected");
	target = display.Monitor;
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	Check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
	                       D3D11_SDK_VERSION, &device, nullptr, &context), "Cannot start screen capture");
	ComPtr<IDXGIOutput5> modern_output;
	ComPtr<IDXGIOutputDuplication> duplication;
	ComPtr<IDXGIOutput6> color_output;
	DXGI_OUTPUT_DESC1 color_desc {};
	const bool color_known = SUCCEEDED(output.As(&color_output)) && SUCCEEDED(color_output->GetDesc1(&color_desc));
	const bool pq = color_known && color_desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
	const bool hdr_now = color_known ? pq : expect_hdr;
	if (hdr_now || retry)
		return CaptureMonitorFrame(display.Monitor, hdr_now, device.Get(), context.Get());
	HRESULT duplicate_result = DXGI_ERROR_UNSUPPORTED;
	if (SUCCEEDED(output.As(&modern_output)))
	{
		constexpr DXGI_FORMAT FORMATS[] { DXGI_FORMAT_R16G16B16A16_FLOAT,
		                                  DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM };
		duplicate_result = modern_output->DuplicateOutput1(device.Get(), 0, static_cast<UINT>(std::size(FORMATS)),
		                                                   FORMATS, &duplication);
	}
	if (FAILED(duplicate_result))
	{
		ComPtr<IDXGIOutput1> legacy_output;
		Check(output.As(&legacy_output), "Screen capture is unavailable");
		duplicate_result = legacy_output->DuplicateOutput(device.Get(), &duplication);
	}
	if (duplicate_result == DXGI_ERROR_UNSUPPORTED && !hdr_now)
		return CaptureSdrGdi(display);
	Check(duplicate_result, "Cannot capture this display mode");
	DXGI_OUTDUPL_FRAME_INFO info {};
	ComPtr<IDXGIResource> resource;
	Check(duplication->AcquireNextFrame(2000, &info, &resource), "No screen image was available. Try again");
	const AcquiredFrame frame { duplication.Get() };
	if (info.ProtectedContentMaskedOut)
		throw std::runtime_error("This image contains protected content and cannot be saved");
	// A mouse-only duplication notification can arrive before the first desktop image.
	if (!info.LastPresentTime.QuadPart) return {};
	ComPtr<ID3D11Texture2D> texture;
	Check(resource.As(&texture), "Cannot read the screen image");
	D3D11_TEXTURE2D_DESC desc {};
	texture->GetDesc(&desc);
	if (desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Format != DXGI_FORMAT_R10G10B10A2_UNORM &&
	    desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
		throw std::runtime_error("This screen image format is not supported yet");
	if (hdr_now && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM)
		throw std::runtime_error("Windows returned an SDR image for this HDR display. Try again in SDR mode");
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	desc.MiscFlags = 0;
	ComPtr<ID3D11Texture2D> staging;
	Check(device->CreateTexture2D(&desc, nullptr, &staging), "Cannot copy the screen image");
	context->CopyResource(staging.Get(), texture.Get());
	D3D11_MAPPED_SUBRESOURCE mapped {};
	Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Cannot read the copied image");
	const MappedTexture mapping { context.Get(), staging.Get() };
	DXGI_OUTDUPL_DESC duplicate_desc {};
	duplication->GetDesc(&duplicate_desc);
	const bool sideways = duplicate_desc.Rotation == DXGI_MODE_ROTATION_ROTATE90 ||
	                      duplicate_desc.Rotation == DXGI_MODE_ROTATION_ROTATE270;
	Image image;
	image.width = sideways ? desc.Height : desc.Width;
	image.height = sideways ? desc.Width : desc.Height;
	image.hdr = pq || desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
	image.matrix_in_capture = true;
	image.pixels.resize(static_cast<size_t>(image.width) * image.height);
	const unsigned stride = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
	for (UINT y = 0; y < desc.Height; ++y)
		for (UINT x = 0; x < desc.Width; ++x)
		{
			UINT target_x = x, target_y = y;
			switch (duplicate_desc.Rotation)
			{
				case DXGI_MODE_ROTATION_ROTATE90:
					target_x = desc.Height - 1 - y;
					target_y = x;
					break;
				case DXGI_MODE_ROTATION_ROTATE180:
					target_x = desc.Width - 1 - x;
					target_y = desc.Height - 1 - y;
					break;
				case DXGI_MODE_ROTATION_ROTATE270:
					target_x = y;
					target_y = desc.Width - 1 - x;
					break;
				default:
					break;
			}
			const auto pixel = static_cast<const std::uint8_t*>(mapped.pData) + y * mapped.RowPitch + x * stride;
			image.pixels[static_cast<size_t>(target_y) * image.width + target_x] = ReadPixel(pixel, desc.Format, pq);
		}
	return image;
}

Image Capture(const std::wstring& display_name, bool expect_hdr)
{
	// Drop the first capture and its GPU resources before opening a fresh session.
	// Never retry a protected-content error or silently capture a different screen.
	HMONITOR target = nullptr;
	for (int attempt = 0; attempt < 2; ++attempt)
	{
		auto image = CaptureOnce(display_name, expect_hdr, attempt != 0, target);
#ifdef MONITORMAGE_SIMULATE_EMPTY_FRAME
		if (!attempt && GetEnvironmentVariableW(L"MONITORMAGE_TEST_EMPTY_FRAME", nullptr, 0))
			image = {};
#endif
		if (HasPicture(image)) return image;
	}
	throw std::runtime_error("Windows returned a black picture twice. Try again with the game in borderless mode");
}
}

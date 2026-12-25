// Only the D3D device can survive a shot. Sessions and textures are always local.
#include "capture_device.h"
#include "pixel_codes.h"
#include "screenshot.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstring>

namespace screenshot
{
DeviceCache::~DeviceCache()
{
	Invalidate();
	if (_timer)
	{
		WaitForThreadpoolTimerCallbacks(_timer, TRUE);
		CloseThreadpoolTimer(_timer);
	}
}

DeviceCache::Entry DeviceCache::Take()
{
	Entry entry;
	{
		std::lock_guard<std::mutex> lock(_mutex);
		entry = std::move(_idle);
		entry.generation = _generation;
		if (GetTickCount64() < _deadline)
			return entry;
	}
	entry.device.Reset();
	return entry;
}

static void ArmExpiry(PTP_TIMER timer, ULONGLONG milliseconds)
{
	LARGE_INTEGER relative {};
	relative.QuadPart = -static_cast<LONGLONG>(milliseconds) * 10000;
	FILETIME due { relative.LowPart, static_cast<DWORD>(relative.HighPart) };
	SetThreadpoolTimer(timer, &due, 0, 0);
}

void DeviceCache::Return(Entry entry)
{
	// All capture surfaces have gone out of scope. Trim outside the cache lock.
	Microsoft::WRL::ComPtr<IDXGIDevice3> dxgi;
	if (entry.device && SUCCEEDED(entry.device.As(&dxgi)))
		dxgi->Trim();
	constexpr ULONGLONG IDLE_MS = 30000;
	std::lock_guard<std::mutex> lock(_mutex);
	if (entry.generation != _generation || !entry.device)
		return;
	if (!_timer)
		_timer = CreateThreadpoolTimer(Expire, this, nullptr);
	if (!_timer)
		return; // A timer allocation failure only disables reuse.
	_idle = std::move(entry);
	_deadline = GetTickCount64() + IDLE_MS;
	ArmExpiry(_timer, IDLE_MS);
}

void DeviceCache::Invalidate()
{
	Entry release;
	std::lock_guard<std::mutex> lock(_mutex);
	++_generation;
	if (_timer)
		SetThreadpoolTimer(_timer, nullptr, 0, 0);
	release = std::move(_idle); // Release the driver object outside the lock.
}

void CALLBACK DeviceCache::Expire(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER timer)
{
	auto& cache = *static_cast<DeviceCache*>(context);
	Entry release;
	std::lock_guard<std::mutex> lock(cache._mutex);
	if (!cache._idle.device)
		return;
	// A callback for the previous deadline can already be queued on reuse.
	const auto now = GetTickCount64();
	if (now < cache._deadline)
		ArmExpiry(timer, cache._deadline - now);
	else
		release = std::move(cache._idle);
}

#ifdef MONITORMAGE_SIMULATE_EMPTY_FRAME
bool DeviceCache::HasDevice()
{
	std::lock_guard<std::mutex> lock(_mutex);
	return _idle.device != nullptr;
}
#endif

float HalfToFloat(std::uint16_t value)
{
	const unsigned exponent = (value >> 10) & 31;
	const unsigned mantissa = value & 1023;
	if (exponent == 0 || exponent == 31)
	{
		// Subnormals are multiples of 2^-24. Map NaNs to black and infinities
		// to the signed scRGB limit (125 units = 10,000 nits).
		const float magnitude = exponent == 0 ? mantissa * 0x1p-24f : (mantissa ? 0.0f : 125.0f);
		return (value & 0x8000) ? -magnitude : magnitude;
	}
	// Rebase the exponent from 15 to 127 and align the ten fraction bits.
	const std::uint32_t bits = ((value & 0x8000u) << 16) | ((exponent + 112u) << 23) | (mantissa << 13);
	float result;
	std::memcpy(&result, &bits, sizeof(result));
	return result;
}

void Image::AllocateCapture()
{
	if (hdr)
		half.resize(Count() * 3);
	else if (byte_sdr)
		rgb8.resize(Count() * 3);
	else
		rgb10.resize(Count());
}

static void CopySample(Image& image, size_t i, const std::uint8_t* src)
{
	if (image.hdr)
		std::memcpy(image.half.data() + i * 3, src, 6);
	else if (image.byte_sdr)
	{
		auto out = image.rgb8.data() + i * 3;
		out[0] = src[2];
		out[1] = src[1];
		out[2] = src[0];
	}
	else
	{
		std::memcpy(&image.rgb10[i], src, 4);
		image.rgb10[i] &= 0x3fffffff;
	}
}

void ConvertCaptureRows(Image& image, const void* pixels, size_t pitch)
{
	const size_t stride = image.hdr ? 8 : 4;
	pixel_codes::Parallel(image.height, [&](size_t y, size_t end)
	{
		for (; y < end; ++y)
		{
			const auto row = static_cast<const std::uint8_t*>(pixels) + y * pitch;
			for (size_t x = 0; x < image.width; ++x)
				CopySample(image, y * image.width + x, row + x * stride);
		}
	});
}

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
	image.byte_sdr = true;
	image.AllocateCapture();
	ConvertCaptureRows(image, bits, image.width * 4);
	return image;
}

}

std::array<float, 3> Image::Pixel(size_t i) const
{
	if (!half.empty())
	{
		const auto p = half.data() + 3 * i;
		return { HalfToFloat(p[0]), HalfToFloat(p[1]), HalfToFloat(p[2]) };
	}
	if (!rgb10.empty())
	{
		const auto packed = rgb10[i];
		return { (packed & 1023) / 1023.0f, ((packed >> 10) & 1023) / 1023.0f,
		         ((packed >> 20) & 1023) / 1023.0f };
	}
	if (!rgb8.empty())
	{
		const auto p = rgb8.data() + 3 * i;
		return { p[0] / 255.f, p[1] / 255.f, p[2] / 255.f };
	}
	return pixels[i];
}

bool HasPicture(const Image& image)
{
	if (!image.half.empty())
		return std::any_of(image.half.begin(), image.half.end(), [](auto v) { return HalfToFloat(v) > 0; });
	if (!image.rgb8.empty())
		return std::any_of(image.rgb8.begin(), image.rgb8.end(), [](auto v) { return v != 0; });
	if (!image.rgb10.empty())
		return std::any_of(image.rgb10.begin(), image.rgb10.end(), [](auto v) { return v != 0; });
	return std::any_of(image.pixels.begin(), image.pixels.end(), [](const auto& rgb) {
		return rgb[0] > 0 || rgb[1] > 0 || rgb[2] > 0;
	});
}

static Image CaptureOnce(const std::wstring& display_name, bool expect_hdr, bool retry, HMONITOR& target,
                         DeviceCache::Entry& entry)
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
	ComPtr<IDXGIOutput5> modern_output;
	ComPtr<IDXGIOutputDuplication> duplication;
	ComPtr<IDXGIOutput6> color_output;
	DXGI_OUTPUT_DESC1 color_desc {};
	const bool color_known = SUCCEEDED(output.As(&color_output)) && SUCCEEDED(color_output->GetDesc1(&color_desc));
	const bool pq = color_known && color_desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
	const bool hdr_now = color_known ? pq : expect_hdr;
	DXGI_ADAPTER_DESC1 adapter_desc {};
	Check(adapter->GetDesc1(&adapter_desc), "Cannot identify the graphics adapter");
	const auto id = adapter_desc.AdapterLuid;
	auto& device = entry.device;
	if (device && (entry.monitor != target || entry.hdr != hdr_now ||
	               entry.adapter.LowPart != id.LowPart || entry.adapter.HighPart != id.HighPart ||
	               FAILED(device->GetDeviceRemovedReason())))
		device.Reset();
	ComPtr<ID3D11DeviceContext> context;
	if (device)
		device->GetImmediateContext(&context);
	else
	{
		Check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
		                       nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context), "Cannot start screen capture");
		entry.monitor = target;
		entry.hdr = hdr_now;
		entry.adapter = id;
	}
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
	context->Flush(); // Overlap GPU readback with allocating the CPU image.
	DXGI_OUTDUPL_DESC duplicate_desc {};
	duplication->GetDesc(&duplicate_desc);
	const bool sideways = duplicate_desc.Rotation == DXGI_MODE_ROTATION_ROTATE90 ||
	                      duplicate_desc.Rotation == DXGI_MODE_ROTATION_ROTATE270;
	Image image;
	image.width = sideways ? desc.Height : desc.Width;
	image.height = sideways ? desc.Width : desc.Height;
	image.byte_sdr = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
	image.hdr = pq || desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
	image.matrix_in_capture = true;
	image.AllocateCapture();
	D3D11_MAPPED_SUBRESOURCE mapped {};
	Check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Cannot read the copied image");
	const MappedTexture mapping { context.Get(), staging.Get() };
	if (duplicate_desc.Rotation == DXGI_MODE_ROTATION_UNSPECIFIED ||
	     duplicate_desc.Rotation == DXGI_MODE_ROTATION_IDENTITY)
	{
		ConvertCaptureRows(image, mapped.pData, mapped.RowPitch);
		return image;
	}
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
			CopySample(image, static_cast<size_t>(target_y) * image.width + target_x, pixel);
		}
	return image;
}

Image Capture(const std::wstring& display_name, bool expect_hdr, DeviceCache* cache)
{
	auto entry = cache ? cache->Take() : DeviceCache::Entry {};
	// Drop the first frame and its session before opening a fresh session.
	// Never retry a protected-content error or silently capture a different screen.
	HMONITOR target = nullptr;
	for (int attempt = 0; attempt < 2; ++attempt)
	{
		auto image = CaptureOnce(display_name, expect_hdr, attempt != 0, target, entry);
#ifdef MONITORMAGE_SIMULATE_EMPTY_FRAME
		if (!attempt && GetEnvironmentVariableW(L"MONITORMAGE_TEST_EMPTY_FRAME", nullptr, 0))
			image = {};
#endif
		if (HasPicture(image))
		{
			if (cache)
				cache->Return(std::move(entry));
			return image;
		}
		entry.device.Reset();
	}
	throw std::runtime_error("Windows returned a black picture twice. Try again with the game in borderless mode");
}
}

#pragma once
#include "live_lut.h"
#include "matrix_math.h"
#include <atomic>
#include <filesystem>
#include <memory>
#include <thread>

namespace screenshot
{
// Immutable snapshot taken on the UI thread. The worker never reads app globals.
struct Request
{
	live::Output output;
	live::Settings settings;
	matrix_color::Matrix matrix = matrix_color::IdentityMatrix();
	std::filesystem::path folder;
	bool save_original = false;
	bool sdr_copy = true;
	bool capture_sound = true;
};

struct Image
{
	unsigned width = 0, height = 0;
	bool hdr = false;
	// SDR: encoded sRGB. HDR: linear scRGB, where 1.0 represents 80 nits.
	std::vector<std::array<float, 3>> pixels;
	// Compositor color effects belong to the captured image, unlike output LUTs.
	bool matrix_in_capture = false;
	// Only true while the pixels are the original 8-bit SDR samples.
	bool byte_sdr = false;

	// Live frames use one compact source instead of the float reference above.
	std::vector<std::uint8_t> rgb8;
	std::vector<std::uint32_t> rgb10;
	std::vector<std::uint16_t> half;
	// After processing, the half buffer becomes PQ codes. A requested SDR
	// companion is made from the same unquantized samples and stored in rgb8.
	std::vector<std::uint16_t> pq16;
	size_t Count() const { return static_cast<size_t>(width) * height; }
	void AllocateCapture();
	std::array<float, 3> Pixel(size_t i) const;
};

struct Result
{
	std::filesystem::path file, sdr_file, original, original_sdr;
	std::wstring error;
};

class DeviceCache;
bool HasPicture(const Image& image);
bool CanUseAvx2();
std::vector<std::uint8_t> EncodeLevel4(const Image& image, const void* rgb, bool hdr, bool avx2);
Image Capture(const std::wstring& display_name, bool expect_hdr = false, DeviceCache* cache = nullptr);
void ConvertCaptureRows(Image& image, const void* pixels, size_t pitch);
Image Process(Image image, const Request& request);
Result ProcessAndSave(Image image, const Request& request);
Result Save(const Image& image, const Request& request);
float HalfToFloat(std::uint16_t value);
std::array<float, 3> Linear709To2020(const std::array<float, 3>& rgb);
std::array<float, 3> Linear2020To709(const std::array<float, 3>& rgb);
std::vector<std::uint8_t> EncodeSdr(const Image& image, double white_nits);
std::vector<std::uint8_t> EncodeHdr(const Image& image);

class Worker
{
	std::unique_ptr<DeviceCache> _cache;
	std::thread _thread;
	std::atomic<bool> _busy { false };
	Result _result;

public:
	Worker();
	~Worker();
	void DisplayChanged();
	bool Start(Request request, HWND notification_window, UINT message);
	Result Finish();
	bool IsBusy() const noexcept { return _busy.load(); }
};
}

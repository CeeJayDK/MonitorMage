#pragma once
#include "live_lut.h"
#include "matrix_math.h"
#include <atomic>
#include <filesystem>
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
};

struct Result
{
	std::filesystem::path file, sdr_file, original, original_sdr;
	std::wstring error;
};

bool HasPicture(const Image& image);
bool CanUseFpnge();
std::vector<std::uint8_t> EncodeLevel4(const Image& image, const void* rgb, bool hdr);
Image Capture(const std::wstring& display_name, bool expect_hdr = false);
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
	std::thread _thread;
	std::atomic<bool> _busy { false };
	Result _result;

public:
	~Worker();
	bool Start(Request request, HWND notification_window, UINT message);
	Result Finish();
	bool IsBusy() const noexcept { return _busy.load(); }
};
}

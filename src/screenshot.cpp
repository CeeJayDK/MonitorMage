#include "screenshot.h"
#include "tone_map.h"
#include "screenshot_sound.h"
#include "gamut_math.h"
#include "presets.h"
#include "third_party/fpng/fpng.h"
#include <cstring>
#include <limits>

namespace screenshot
{
namespace
{
void ValidateImage(const Image& image)
{
	if (!image.width || !image.height || image.width > 32768 || image.height > 32768 ||
	    image.pixels.size() != static_cast<size_t>(image.width) * image.height)
		throw std::invalid_argument("Invalid screenshot dimensions");
}

std::array<float, 3> ApplyMatrix(const std::array<float, 3>& pixel, const matrix_color::Matrix& matrix)
{
	std::array<float, 3> result {};
	for (size_t c = 0; c < result.size(); ++c)
		result[c] = pixel[0] * matrix[0][c] + pixel[1] * matrix[1][c] + pixel[2] * matrix[2][c] +
		            matrix[3][c] + matrix[4][c];
	return result;
}

std::filesystem::path NewFilename(const std::filesystem::path& folder)
{
	SYSTEMTIME now {};
	GetLocalTime(&now);
	wchar_t name[96] {};
	swprintf_s(name, L"MonitorMage-%04u-%02u-%02u_%02u-%02u-%02u-%03u-%lu.png", now.wYear, now.wMonth,
	           now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, GetCurrentProcessId());
	return folder / name;
}

void WritePng(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes)
{
	if (bytes.empty())
		throw std::runtime_error("The PNG image could not be created");
	try
	{
		presets::WriteBytes(path, std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), false);
	}
	catch (const std::exception&)
	{
		throw std::runtime_error("The screenshot could not be saved. Choose another folder in screenshot settings");
	}
}
}

float HalfToFloat(std::uint16_t value)
{
	const int exponent = (value >> 10) & 31;
	const int mantissa = value & 1023;
	float magnitude = 0.0f;
	if (exponent == 0)
		magnitude = std::ldexp(static_cast<float>(mantissa), -24);
	// Sanitize capture artifacts. Map NaN to black and infinities to signed
	// scRGB limits (125 units = 10,000 nits) before further color math.
	else if (exponent == 31)
		magnitude = mantissa ? 0.0f : 125.0f;
	else
		magnitude = std::ldexp(1.0f + mantissa / 1024.0f, exponent - 15);
	return (value & 0x8000) ? -magnitude : magnitude;
}

std::array<float, 3> Linear709To2020(const std::array<float, 3>& rgb)
{
	return { .6274039f * rgb[0] + .3292830f * rgb[1] + .0433131f * rgb[2],
	         .0690973f * rgb[0] + .9195404f * rgb[1] + .0113623f * rgb[2],
	         .0163914f * rgb[0] + .0880133f * rgb[1] + .8955953f * rgb[2] };
}

std::array<float, 3> Linear2020To709(const std::array<float, 3>& rgb)
{
	return { 1.6604910f * rgb[0] - .5876411f * rgb[1] - .0728499f * rgb[2],
	         -.1245505f * rgb[0] + 1.1328999f * rgb[1] - .0083494f * rgb[2],
	         -.0181508f * rgb[0] - .1005789f * rgb[1] + 1.1187297f * rgb[2] };
}

Image Process(Image image, const Request& request)
{
	ValidateImage(image);
	auto output = request.output;
	output.hdr = image.hdr;
	// Compile the exact same curves used by the live output path. The capture
	// contains no hardware gamma-ramp calibration; do not bake panel calibration
	// into a picture destined for someone else's display.
	constexpr size_t ENTRIES = 16385;
	std::array<std::vector<double>, 3> curves;
	bool curves_changed = false;
	const bool expand_gamut = image.hdr && !request.settings.Bypass && request.settings.GamutExpansion > 0;
	gamut::Matrix expansion = gamut::IDENTITY;
	if (expand_gamut)
	{
		const auto rgb_xyz = gamut::RgbToXyz(gamut::SRGB);
		const double limit = gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
		expansion = gamut::Multiply(gamut::Inverse(rgb_xyz),
			gamut::Multiply(gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3,
				request.settings.GamutExpansion / 100.0 * limit), rgb_xyz));
	}
	for (size_t c = 0; c < curves.size(); ++c)
	{
		curves[c].resize(ENTRIES);
		for (size_t i = 0; i < ENTRIES; ++i)
		{
			const double position = static_cast<double>(i) / (ENTRIES - 1);
			const double code = image.hdr ? color::NitsToPq(10000.0 * position * position) : position;
			const double mapped = live::EvaluateOutputCode(code, static_cast<int>(c), output, request.settings);
			curves_changed = curves_changed || std::abs(mapped - code) > 1e-10;
			curves[c][i] = image.hdr ? color::PqToNits(mapped) / 80.0 : mapped;
		}
	}
	if (!expand_gamut && !curves_changed && (image.matrix_in_capture ||
	    matrix_color::MaxDifference(request.matrix, matrix_color::IdentityMatrix()) < 1e-7f))
		return image;
	// A square-root-spaced HDR table allocates precision to the shadows. It
	// replaces four PQ power operations per channel with one square root.
	for (auto& pixel : image.pixels)
	{
		if (!image.matrix_in_capture)
			pixel = ApplyMatrix(pixel, request.matrix);
		if (expand_gamut)
		{
			const auto expanded = gamut::Multiply(expansion, gamut::Vector { pixel[0], pixel[1], pixel[2] });
			for (size_t c = 0; c < 3; ++c) pixel[c] = static_cast<float>(expanded[c]);
		}
		if (image.hdr)
			pixel = Linear709To2020(pixel);
		for (size_t c = 0; c < pixel.size(); ++c)
		{
			const double position = image.hdr ? std::sqrt(std::clamp(pixel[c] / 125.0, 0.0, 1.0)) :
			                                   std::clamp(static_cast<double>(pixel[c]), 0.0, 1.0);
			const double at = position * (ENTRIES - 1);
			const auto lower = static_cast<size_t>(at), upper = std::min(lower + 1, ENTRIES - 1);
			pixel[c] = static_cast<float>(curves[c][lower] + (curves[c][upper] - curves[c][lower]) * (at - lower));
		}
		if (image.hdr)
			pixel = Linear2020To709(pixel);
	}
	return image;
}

std::vector<std::uint8_t> EncodeSdr(const Image& image, double white_nits)
{
	ValidateImage(image);
	color::RequireRange(white_nits, 1.0, 10000.0);
	std::vector<std::uint8_t> rgb(image.pixels.size() * 3);
	for (size_t i = 0; i < image.pixels.size(); ++i)
	{
		auto pixel = image.pixels[i];
		if (image.hdr)
		{
			for (auto& value : pixel)
				value = static_cast<float>(value * 80.0 / white_nits);
			pixel = tone_map::ToSdr(pixel);
			for (auto& value : pixel)
				value = static_cast<float>(color::SrgbEncode(value));
		}
		for (size_t c = 0; c < 3; ++c)
			rgb[i * 3 + c] = static_cast<std::uint8_t>(std::lround(std::clamp(pixel[c], 0.0f, 1.0f) * 255.0f));
	}
	// Called only by a screenshot worker (or an isolated test), never on startup.
	if (CanUseFpnge()) return EncodeLevel4(image, rgb.data(), false);
	static const bool initialized = [] { fpng::fpng_init(); return true; }();
	(void)initialized;
	std::vector<std::uint8_t> png;
	if (!fpng::fpng_encode_image_to_memory(rgb.data(), image.width, image.height, 3, png))
		throw std::runtime_error("The SDR PNG could not be created");
	return png;
}

static Result SaveVersion(const Image& image, const Request& request, const std::filesystem::path& path)
{
	std::filesystem::create_directories(request.folder);
	Result result;
	result.file = path;
	if (image.hdr)
	{
		WritePng(result.file, EncodeHdr(image));
		if (request.sdr_copy)
		{
			result.sdr_file = result.file.parent_path() / (result.file.stem().wstring() + L"-SDR.png");
			try
			{
				WritePng(result.sdr_file, EncodeSdr(image, request.output.white));
			}
			catch (const std::exception&)
			{
				result.sdr_file.clear();
				result.error = L"The HDR picture was saved, but its SDR copy could not be saved.";
			}
		}
	}
	else
		WritePng(result.file, EncodeSdr(image, request.output.white));
	return result;
}

Result Save(const Image& image, const Request& request)
{
	return SaveVersion(image, request, NewFilename(request.folder));
}

Result ProcessAndSave(Image image, const Request& request)
{
	const auto path = NewFilename(request.folder);
	if (!request.save_original)
		return SaveVersion(Process(std::move(image), request), request, path);

	// Encode before modifying the single captured buffer. At 4K a second
	// floating-point frame would cost another 95 MiB.
	Result original;
	try
	{
		original = SaveVersion(image, request, path.parent_path() / (path.stem().wstring() + L"-Original.png"));
	}
	catch (const std::exception&)
	{
		// Still try to save the edited picture.
	}
	Result result;
	try
	{
		result = SaveVersion(Process(std::move(image), request), request, path);
	}
	catch (const std::exception&)
	{
		if (original.file.empty())
			throw;
		original.error = L"Only the original was saved. Check the screenshot folder and free space.";
		return original;
	}
	result.original = original.file;
	result.original_sdr = original.sdr_file;
	if (original.file.empty())
		result.error += L" The original could not be saved.";
	else if (!original.error.empty())
		result.error += L" The original's SDR copy could not be saved.";
	return result;
}

Worker::~Worker()
{
	if (_thread.joinable())
		_thread.join();
}

bool Worker::Start(Request request, HWND notification_window, UINT message)
{
	if (_busy.exchange(true))
		return false;
	if (_thread.joinable())
		_thread.join();
	_result = {};
	try
	{
		_thread = std::thread([this, request = std::move(request), notification_window, message]()
		{
			try
			{
				auto image = Capture(request.output.name, request.output.hdr);
				_result = ProcessAndSave(std::move(image), request);
				if (request.capture_sound && !_result.file.empty()) PlayCaptureSound();
			}
			catch (const std::exception& error)
			{
				const std::string text = error.what();
				_result.error.assign(text.begin(), text.end());
			}
			PostMessageW(notification_window, message, 0, 0);
		});
	}
	catch (...)
	{
		_busy.store(false);
		throw;
	}
	return true;
}

Result Worker::Finish()
{
	if (_thread.joinable())
		_thread.join();
	_busy.store(false);
	return _result;
}
}

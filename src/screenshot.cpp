#include "screenshot.h"
#include "capture_device.h"
#include "tone_map.h"
#include "screenshot_sound.h"
#include "gamut_math.h"
#include "pixel_codes.h"
#include "presets.h"
#include <cstring>
#include <limits>
#include <emmintrin.h>

namespace screenshot
{
namespace
{
void ValidateImage(const Image& image)
{
	if (!image.width || !image.height || image.width > 32768 || image.height > 32768)
		throw std::invalid_argument("Invalid screenshot dimensions");
	const size_t n = image.Count();
	const bool bytes = !image.rgb8.empty();
	const int sources = !image.pixels.empty() + !image.rgb10.empty() + !image.half.empty() +
	                    !image.pq16.empty() + (bytes && !image.hdr);
	if (sources != 1 || (!image.pixels.empty() && image.pixels.size() != n) ||
	    (!image.rgb10.empty() && (image.hdr || image.rgb10.size() != n)) ||
	    (!image.half.empty() && (!image.hdr || image.half.size() != n * 3)) ||
	    (!image.pq16.empty() && (!image.hdr || image.pq16.size() != n * 3)) ||
	    (bytes && (image.rgb8.size() != n * 3 || (image.hdr && image.pq16.empty()))))
		throw std::invalid_argument("Invalid screenshot buffer");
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

static std::uint8_t Byte(float value)
{
	return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + .5f);
}

static void StoreSdr(std::uint8_t* out, std::array<float, 3> pixel, bool hdr, double white)
{
	if (hdr)
	{
		static const pixel_codes::Table srgb([](double x) { return color::SrgbEncode(x); }, 255.0);
		for (auto& value : pixel)
			value = static_cast<float>(value * 80.0 / white);
		pixel = tone_map::ToSdr(pixel);
		for (size_t c = 0; c < 3; ++c)
			out[c] = static_cast<std::uint8_t>(srgb(pixel[c]));
	}
	else
		for (size_t c = 0; c < 3; ++c)
			out[c] = Byte(pixel[c]);
}

static void StoreHdr(std::uint16_t* out, const std::array<float, 3>& linear)
{
	static const pixel_codes::Table pq([](double x) { return color::NitsToPq(x * 10000.0); }, 65535.0);
	const auto pixel = Linear709To2020(linear);
	for (size_t c = 0; c < 3; ++c)
		out[c] = static_cast<std::uint16_t>(pq(pixel[c] * (80.0f / 10000.0f)));
}

Image Process(Image image, const Request& request)
{
	ValidateImage(image);
	if (!image.pq16.empty())
		throw std::invalid_argument("Cannot reprocess an encoded HDR picture");
	auto output = request.output;
	output.hdr = image.hdr;
	// Compile the exact same curves used by the live output path. The capture
	// contains no hardware gamma-ramp calibration; do not bake panel calibration
	// into a picture destined for someone else's display.
	constexpr size_t ENTRIES = 16385;
	std::array<std::vector<double>, 3> curves;
	std::array<bool, 3> changed {};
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
	const auto gains = color::BalanceGains(request.settings.Adjustments);
	// Each worker owns complete channels. All curves are ready before the pixel pass.
	pixel_codes::Parallel(curves.size(), [&](size_t c, size_t end)
	{
		for (; c < end; ++c)
		{
			// Duplicate the endpoint so interpolation can always read the next entry.
			curves[c].resize(ENTRIES + 1);
			for (size_t i = 0; i < ENTRIES; ++i)
			{
				const double position = static_cast<double>(i) / (ENTRIES - 1);
				const double code = image.hdr ? color::NitsToPq(10000.0 * position * position) : position;
				const double mapped = live::EvaluateOutputCode(code, static_cast<int>(c), output, request.settings, &gains);
				changed[c] = changed[c] || std::abs(mapped - code) > 1e-10;
				curves[c][i] = image.hdr ? color::PqToNits(mapped) / 80.0 : mapped;
			}
			curves[c][ENTRIES] = curves[c][ENTRIES - 1];
		}
	});
	const bool curves_changed = std::any_of(changed.begin(), changed.end(), [](bool value) { return value; });
	const bool neutral = !expand_gamut && !curves_changed && (image.matrix_in_capture ||
	    matrix_color::MaxDifference(request.matrix, matrix_color::IdentityMatrix()) < 1e-7f);
	if (neutral && image.half.empty())
		return image;
	const bool apply_matrix = !image.matrix_in_capture && request.matrix != matrix_color::IdentityMatrix();
	const auto sample = [&](size_t c, double position)
	{
		const double at = position * (ENTRIES - 1);
		const auto lower = static_cast<size_t>(at);
		const auto& curve = curves[c];
		return static_cast<float>(curve[lower] + (curve[lower + 1] - curve[lower]) * (at - lower));
	};
	const bool use_bytes = image.byte_sdr && !image.hdr && !apply_matrix;
	image.byte_sdr = false;
	if (use_bytes && !image.rgb8.empty())
	{
		// Sample the same curve as the float path once for each possible input.
		std::array<std::array<std::uint8_t, 256>, 3> codes;
		for (size_t c = 0; c < codes.size(); ++c)
			for (size_t j = 0; j < codes[c].size(); ++j)
				codes[c][j] = Byte(sample(c, static_cast<float>(j) / 255.0f));
		pixel_codes::Parallel(image.Count(), [&](size_t i, size_t end)
		{
			for (; i < end; ++i)
				for (size_t c = 0; c < 3; ++c)
				{
					auto& value = image.rgb8[3 * i + c];
					value = codes[c][value];
				}
		});
		return image;
	}
	const auto transform = [&](std::array<float, 3>& pixel)
	{
		if (neutral)
			return;
		if (apply_matrix)
			pixel = ApplyMatrix(pixel, request.matrix);
		if (expand_gamut)
		{
			const auto expanded = gamut::Multiply(expansion, gamut::Vector { pixel[0], pixel[1], pixel[2] });
			for (size_t c = 0; c < 3; ++c) pixel[c] = static_cast<float>(expanded[c]);
		}
		if (image.hdr)
		{
			pixel = Linear709To2020(pixel);
			// The HDR table is spaced by square root. Evaluate red and green
			// together with SSE2, keeping the scalar path's double precision.
			const auto rg = _mm_div_pd(_mm_set_pd(pixel[1], pixel[0]), _mm_set1_pd(125.0));
			double positions[2];
			_mm_storeu_pd(positions, _mm_sqrt_pd(_mm_min_pd(_mm_max_pd(rg, _mm_setzero_pd()), _mm_set1_pd(1.0))));
			pixel[0] = sample(0, positions[0]);
			pixel[1] = sample(1, positions[1]);
			pixel[2] = sample(2, std::sqrt(std::clamp(pixel[2] / 125.0, 0.0, 1.0)));
			pixel = Linear2020To709(pixel);
		}
		else
			for (size_t c = 0; c < pixel.size(); ++c)
				pixel[c] = sample(c, std::clamp(static_cast<double>(pixel[c]), 0.0, 1.0));
	};
	// Each worker reads all three channels before overwriting its own pixel.
	// Keep the arithmetic in float until the final PNG quantization.
	const bool packed = image.pixels.empty();
	if (packed && !image.rgb10.empty())
		image.rgb8.resize(image.Count() * 3);
	if (packed && image.hdr && request.sdr_copy)
	{
		try
		{
			color::RequireRange(request.output.white, 1.0, 10000.0);
			image.rgb8.resize(image.Count() * 3);
		}
		catch (const std::exception&)
		{
			// SaveVersion can still save the primary HDR picture.
		}
	}
	pixel_codes::Parallel(image.Count(), [&](size_t i, size_t end)
	{
		for (; i < end; ++i)
		{
			if (!packed)
			{
				transform(image.pixels[i]);
				continue;
			}
			auto pixel = image.Pixel(i);
			transform(pixel);
			if (!image.rgb8.empty())
				StoreSdr(image.rgb8.data() + 3 * i, pixel, image.hdr, request.output.white);
			if (image.hdr)
				StoreHdr(image.half.data() + 3 * i, pixel);
		}
	});
	image.pq16 = std::move(image.half);
	std::vector<std::uint32_t>().swap(image.rgb10);
	return image;
}

std::vector<std::uint8_t> EncodeSdr(const Image& image, double white_nits)
{
	ValidateImage(image);
	color::RequireRange(white_nits, 1.0, 10000.0);
	if (!image.rgb8.empty())
		return EncodeLevel4(image, image.rgb8.data(), false, CanUseAvx2());
	if (!image.pq16.empty())
		throw std::invalid_argument("No SDR copy was requested");
	std::vector<std::uint8_t> rgb(image.Count() * 3);
	pixel_codes::Parallel(image.Count(), [&](size_t i, size_t end)
	{
		for (; i < end; ++i)
			StoreSdr(rgb.data() + 3 * i, image.Pixel(i), image.hdr, white_nits);
	});
	return EncodeLevel4(image, rgb.data(), false, CanUseAvx2());
}

std::vector<std::uint8_t> EncodeHdr(const Image& image)
{
	ValidateImage(image);
	if (!image.hdr)
		throw std::invalid_argument("Invalid HDR screenshot");
	if (!image.pq16.empty())
		return EncodeLevel4(image, image.pq16.data(), true, CanUseAvx2());
	std::vector<std::uint16_t> rgb(image.Count() * 3);
	pixel_codes::Parallel(image.Count(), [&](size_t i, size_t end)
	{
		for (; i < end; ++i)
			StoreHdr(rgb.data() + 3 * i, image.Pixel(i));
	});
	return EncodeLevel4(image, rgb.data(), true, CanUseAvx2());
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

	// Encode before modifying the single captured buffer. Keep the original
	// at its captured precision until both versions have been prepared.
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

Worker::Worker() : _cache(std::make_unique<DeviceCache>()) {}

void Worker::DisplayChanged()
{
	_cache->Invalidate();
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
				auto image = Capture(request.output.name, request.output.hdr, _cache.get());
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

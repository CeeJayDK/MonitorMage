#include "screenshot.h"
#include "tone_map.h"
#include <fstream>
#include "third_party/fpng/fpng.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <iostream>
#include <cstring>

namespace
{
void Check(bool condition, const char* text)
{
	if (!condition)
		throw std::runtime_error(text);
}

std::vector<std::uint8_t> ReadFileBytes(const std::filesystem::path& path)
{
	std::ifstream stream(path, std::ios::binary);
	Check(stream.good(), "Missing screenshot");
	return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

void CheckPair(const screenshot::Image& image)
{
	screenshot::Request request;
	request.settings.HdrFix = false;
	request.settings.Contrast = .2;
	request.output.white = 200;
	request.save_original = true;
	request.folder = std::filesystem::temp_directory_path() /
	                 (L"MonitorMagePair-" + std::to_wstring(GetCurrentProcessId()) + (image.hdr ? L"HDR" : L"SDR"));
	Check(std::filesystem::create_directory(request.folder), "Test folder already exists");
	const auto pair = screenshot::ProcessAndSave(image, request);
	Check(pair.error.empty() && pair.original.stem() == pair.file.stem().wstring() + L"-Original", "Pair naming");
	const auto edited = screenshot::Process(image, request);
	const auto before = ReadFileBytes(pair.original);
	const auto after = ReadFileBytes(pair.file);
	Check(before != after, "Missing adjustment");
	if (image.hdr)
	{
		Check(before == screenshot::EncodeHdr(image) && after == screenshot::EncodeHdr(edited), "HDR pair");
		Check(ReadFileBytes(pair.original_sdr) == screenshot::EncodeSdr(image, 200) &&
		      ReadFileBytes(pair.sdr_file) == screenshot::EncodeSdr(edited, 200), "SDR pair");
	}
	else
	{
		Check(before == screenshot::EncodeSdr(image, 200) && after == screenshot::EncodeSdr(edited, 200), "SDR pair");
		Check(pair.original_sdr.empty() && pair.sdr_file.empty(), "Unexpected copies");
	}
	for (const auto& file : { pair.original, pair.file, pair.original_sdr, pair.sdr_file })
		if (!file.empty())
			std::filesystem::remove(file);
	std::filesystem::remove(request.folder);
}

void Near(double actual, double expected, double tolerance = 0.0001)
{
	Check(std::abs(actual - expected) <= tolerance, "Screenshot pixel differs from the expected value");
}

std::uint32_t Read32(const std::uint8_t* value)
{
	return (static_cast<std::uint32_t>(value[0]) << 24) | (static_cast<std::uint32_t>(value[1]) << 16) |
	       (static_cast<std::uint32_t>(value[2]) << 8) | value[3];
}

void CheckPngChunks(const std::vector<std::uint8_t>& png)
{
	bool cicp = false, iccp = false, end = false;
	for (size_t offset = 8; offset + 12 <= png.size();)
	{
		const size_t count = Read32(png.data() + offset);
		Check(count <= png.size() - offset - 12, "Truncated PNG chunk");
		const auto type = png.data() + offset + 4;
		const auto data = type + 4;
		const auto crc = fpng::fpng_crc32(type, count + 4);
		Check(crc == Read32(data + count), "PNG CRC mismatch");
		if (std::memcmp(type, "cICP", 4) == 0)
			cicp = count == 4 && data[0] == 9 && data[1] == 16 && data[2] == 0 && data[3] == 1;
		if (std::memcmp(type, "iCCP", 4) == 0)
			iccp = count > 100;
		if (std::memcmp(type, "IEND", 4) == 0)
			end = true;
		offset += count + 12;
	}
	Check(cicp && iccp && end, "HDR color metadata missing");
	Check(png[24] == 16 && png[25] == 2, "HDR PNG is not 16-bit RGB");
}

std::vector<std::uint16_t> Decode16(const std::vector<std::uint8_t>& png, UINT width, UINT height)
{
	using Microsoft::WRL::ComPtr;
	ComPtr<IWICImagingFactory> factory;
	Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))), "WIC factory failed");
	ComPtr<IWICStream> stream;
	Check(SUCCEEDED(factory->CreateStream(&stream)), "WIC stream failed");
	Check(SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size()))), "WIC memory stream failed");
	ComPtr<IWICBitmapDecoder> decoder;
	Check(SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)), "HDR PNG did not decode");
	ComPtr<IWICBitmapFrameDecode> frame;
	Check(SUCCEEDED(decoder->GetFrame(0, &frame)), "PNG frame missing");
	std::vector<std::uint16_t> rgb(static_cast<size_t>(width) * height * 3);
	ComPtr<IWICFormatConverter> converted;
	Check(SUCCEEDED(factory->CreateFormatConverter(&converted)), "PNG conversion failed");
	Check(SUCCEEDED(converted->Initialize(frame.Get(), GUID_WICPixelFormat48bppRGB, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)), "48-bit PNG conversion failed");
	Check(SUCCEEDED(converted->CopyPixels(nullptr, width * 6, static_cast<UINT>(rgb.size() * 2), reinterpret_cast<BYTE*>(rgb.data()))), "PNG pixels missing");
	return rgb;
}
}

int main(int argc, char** argv)
{
	try
	{
		if (argc > 1)
		{
			// Explicit opt-in read-only hardware probe; not part of CTest.
			const auto outputs = live::ActiveOutputs();
			Check(!outputs.empty(), "No display for capture probe");
			if (argc == 2 && std::string(argv[1]) == "--verify-capture")
			{
				Check(outputs.size() == 1, "Use a single screen for this check");
				const auto& output = outputs.front();
				Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "COM initialization failed");
				auto image = screenshot::Capture(output.name, output.hdr);
				screenshot::Request request;
				request.output = output;
				request.settings.HdrFix = false;
				image = screenshot::Process(std::move(image), request);
				const auto png = image.hdr ? screenshot::EncodeHdr(image) : screenshot::EncodeSdr(image, output.white);
				const auto pixels = Decode16(png, image.width, image.height);
				const auto range = std::minmax_element(pixels.begin(), pixels.end());
				Check(*range.first < *range.second, "Uniform capture");
				std::cout << image.width << 'x' << image.height << " depth=" << unsigned(png[24])
				          << " fpnge=" << screenshot::CanUseFpnge() << " nonuniform capture verified in memory\n";
				CoUninitialize();
				return 0;
			}
			if (argc == 3 && std::string(argv[1]) == "--worker-probe")
			{
				const HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
				Check(window != nullptr, "Capture probe window failed");
				screenshot::Request request;
				request.output = outputs.front();
				request.settings.HdrFix = false;
				request.folder = std::filesystem::absolute(std::filesystem::u8path(argv[2]));
				screenshot::Worker worker;
				Check(worker.Start(request, window, WM_APP + 1), "Capture worker did not start");
				MSG message {};
				while (GetMessageW(&message, nullptr, 0, 0) > 0)
				{
					if (message.hwnd == window && message.message == WM_APP + 1) break;
					DispatchMessageW(&message);
				}
				const auto result = worker.Finish();
				DestroyWindow(window);
				if (!result.error.empty()) std::wcerr << result.error << L'\n';
				Check(result.error.empty() && !result.file.empty(), "Capture worker did not save the screenshot");
				std::cout << "Worker capture, shutter sound request and PNG saving completed\n";
				return 0;
			}
			const auto image = screenshot::Capture(outputs.front().name, outputs.front().hdr);
			std::cout << image.width << 'x' << image.height << ", HDR=" << image.hdr << '\n';
			if (argc > 2)
			{
				screenshot::Request request;
				request.output = outputs.front();
				request.settings.HdrFix = false;
				request.settings.Contrast = .1;
				request.folder = std::filesystem::absolute(std::filesystem::u8path(argv[2]));
				const auto processed = screenshot::Process(image, request);
				const auto saved = screenshot::Save(processed, request);
				Check(saved.error.empty() && std::filesystem::file_size(saved.file) > 100, "Capture was not saved");
				if (image.hdr)
					Check(!saved.sdr_file.empty() && std::filesystem::file_size(saved.sdr_file) > 100, "Sharing copy was not saved");
				std::cout << "Full capture, transform and save completed\n";
			}
			return 0;
		}
		Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "COM initialization failed");
		const tone_map::Rgb patch { -.2f, .5f, 1.4f };
		const auto mapped = tone_map::ToSdr(patch);
		const auto luma = [](tone_map::Rgb p) { return .2126 * p[0] + .7152 * p[1] + .0722 * p[2]; };
		Near(luma(mapped), .8 * luma(patch));
		Near((mapped[1] - mapped[0]) / (mapped[2] - mapped[0]), .7 / 1.6);
		Check(mapped[0] >= 0 && mapped[2] <= 1, "Gamut overflow");
		float previous = 0;
		for (int i = 0; i <= 1250; ++i)
		{
			const float v = i * .1f;
			const auto gray_patch = tone_map::ToSdr({ v, v, v });
			Near(gray_patch[0], gray_patch[1]);
			Near(gray_patch[2], gray_patch[1]);
			Check(gray_patch[0] >= previous && gray_patch[0] <= 1, "Gray ramp");
			previous = gray_patch[0];
		}
		Near(screenshot::HalfToFloat(0x7c00), 125.0);
		Near(screenshot::HalfToFloat(0xfc00), -125.0);
		Near(screenshot::HalfToFloat(0x7e00), 0.0);
		Near(screenshot::HalfToFloat(0x3c00), 1.0);
		Near(screenshot::HalfToFloat(0xc000), -2.0);
		Near(screenshot::HalfToFloat(1), std::ldexp(1.0, -24), 1e-12);
		for (const auto& color : { std::array<float, 3> { .2f, .5f, .9f }, std::array<float, 3> { 10.0f, 10.0f, 10.0f } })
		{
			const auto roundtrip = screenshot::Linear2020To709(screenshot::Linear709To2020(color));
			for (size_t c = 0; c < 3; ++c)
				Near(roundtrip[c], color[c]);
		}
		screenshot::Image image { 3, 1, false, { { .2f, .5f, .9f }, { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } } };
		screenshot::Request request;
		request.settings.HdrFix = false;
		auto processed = screenshot::Process(image, request);
		for (size_t i = 0; i < image.pixels.size(); ++i)
			for (size_t c = 0; c < 3; ++c)
				Near(processed.pixels[i][c], image.pixels[i][c]);
		request.matrix = matrix_color::SaturationMatrix(0.0f);
		request.settings.Contrast = .2;
		processed = screenshot::Process(image, request);
		const double gray = .2 * .2126 + .5 * .7152 + .9 * .0722;
		for (float value : processed.pixels[0])
			Near(value, color::ApplyContrast(gray, .2, .5));
		CheckPair(image);
		const auto sdr = screenshot::EncodeSdr(image, 200.0);
		auto decoded = Decode16(sdr, 3, 1);
		Check(sdr[24] == 8 && decoded[0] == 51 * 257 && decoded[1] == 128 * 257 && decoded[2] == 230 * 257, "SDR pixel mismatch");
		Check(screenshot::HasPicture(image) && !screenshot::HasPicture({ 1, 1, false, { { 0, 0, 0 } } }), "Black frame detection");
		std::cout << "Encoder: " << (screenshot::CanUseFpnge() ? "fpnge level 4" : "legacy") << '\n';
		// Odd row widths exercise the vector tail and PNG row filtering.
		screenshot::Image pattern { 513, 47, false };
		for (unsigned i = 0; i < pattern.width * pattern.height; ++i)
			pattern.pixels.push_back({ (i & 255) / 255.f, ((i >> 3) & 255) / 255.f, ((i * 73) & 255) / 255.f });
		const auto rgb = Decode16(screenshot::EncodeSdr(pattern, 200), pattern.width, pattern.height);
		for (size_t i = 0; i < pattern.pixels.size(); ++i)
			for (int c = 0; c < 3; ++c)
				Check(rgb[3 * i + c] == std::lround(pattern.pixels[i][c] * 65535), "SDR row mismatch");
		screenshot::Image highlights { 4, 1, true };
		for (float nits : { 500.f, 700.f, 1000.f, 2000.f })
		{
			const float value = nits / 80;
			highlights.pixels.push_back({ value, value, value });
		}
		for (double white : { 80., 160., 203., 300., 480. })
		{
			const auto copy = screenshot::EncodeSdr(highlights, white);
			decoded = Decode16(copy, 4, 1);
			for (size_t i = 0; i < 12; i += 3)
			{
				Check(decoded[i] == decoded[i + 1] && decoded[i] == decoded[i + 2], "Tinted highlights");
				Check(i == 0 || decoded[i] > decoded[i - 3], "Highlight detail lost");
			}
		}
		image = { 3, 2, true, { { 1.0f, 1.0f, 1.0f }, { 2.5f, 2.5f, 2.5f }, { 12.5f, 12.5f, 12.5f },
		                       { .3f, .5f, .9f }, { 0.0f, 0.0f, 0.0f }, { 5.0f, 2.0f, 1.0f } } };
		request.matrix = matrix_color::IdentityMatrix();
		request.settings.Contrast = 0.0;
		processed = screenshot::Process(image, request);
		for (size_t i = 0; i < image.pixels.size(); ++i)
			for (size_t c = 0; c < 3; ++c)
				Near(processed.pixels[i][c], image.pixels[i][c], .001);
		request.settings.GamutExpansion = 100;
		const auto expanded = screenshot::Process(image, request);
		for (size_t i : { 0u, 1u, 2u, 4u })
			for (size_t c = 0; c < 3; ++c)
				Near(expanded.pixels[i][c], image.pixels[i][c], .002);
		Check(expanded.pixels[5][0] > image.pixels[5][0], "HDR screenshot is missing gamut expansion");
		request.settings.Bypass = true;
		const auto bypassed = screenshot::Process(image, request);
		Near(bypassed.pixels[5][0], image.pixels[5][0], .002);
		request.settings.Bypass = false;
		request.settings.GamutExpansion = 0;
		CheckPair(image);
		const auto hdr = screenshot::EncodeHdr(image);
		CheckPngChunks(hdr);
		const auto hdr_pixels = Decode16(hdr, image.width, image.height);
		for (size_t i = 0; i < image.pixels.size(); ++i)
		{
			const auto expected = screenshot::Linear709To2020(image.pixels[i]);
			for (size_t c = 0; c < 3; ++c)
				Near(hdr_pixels[i * 3 + c], std::lround(color::NitsToPq(expected[c] * 80.0) * 65535.0), 1.0);
		}
		const auto preview = screenshot::EncodeSdr(image, 200.0);
		Check(!preview.empty(), "SDR sharing copy failed");
		request.settings.HdrFix = true;
		request.settings.Gamma = 2.4;
		processed = screenshot::Process(image, request);
		Check(processed.pixels[0][0] < image.pixels[0][0], "HDR gamma correction missing");
		Near(processed.pixels[2][0], image.pixels[2][0], .001);
		CoUninitialize();
		std::cout << "Screenshot processing, SDR PNG roundtrip, HDR PNG pixels and metadata passed\n";
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}

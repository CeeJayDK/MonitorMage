// Keep the ReShade HDR ICC profile and the legacy writers for older CPUs.
// These vendored writers retain their original public-domain license notices.
#include "screenshot.h"
#include "third_party/fpnge/fpnge.h"
#include <intrin.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "third_party/stb/stb_image_write.h"
using stbi_us = unsigned short;
#include "third_party/stb/stb_image_write_hdr_png.h"

namespace screenshot
{
bool CanUseFpnge()
{
	static const bool available = [] {
		int regs[4] {};
		__cpuid(regs, 0);
		if (regs[0] < 7 || !IsProcessorFeaturePresent(PF_AVX2_INSTRUCTIONS_AVAILABLE)) return false;
		__cpuid(regs, 1);
		constexpr int required = (1 << 1) | (1 << 12) | (1 << 19); // PCLMUL, FMA, SSE4.1
		if ((regs[2] & required) != required) return false;
		__cpuidex(regs, 7, 0);
		return (regs[1] & (1 << 8)) != 0; // BMI2
	}();
	return available;
}

std::vector<std::uint8_t> EncodeLevel4(const Image& image, const void* rgb, bool hdr)
{
	FPNGEOptions options {};
	FPNGEFillOptions(&options, 4, hdr ? FPNGE_CICP_PQ : FPNGE_CICP_NONE);
	options.byte_order = FPNGE_ENDIAN_NATIVE;
	// Keep the same compressed ICC profile and BT.2020 chromaticities as the fallback.
	static const auto profile = [] {
		constexpr char name[] = "RGB_D65_202_Rel_PeQ";
		std::array<char, sizeof(name) + 1 + sizeof(ICC_RGB_D65_202_Rel_PeQ)> bytes {};
		std::memcpy(bytes.data(), name, sizeof(name));
		std::memcpy(bytes.data() + sizeof(name) + 1, ICC_RGB_D65_202_Rel_PeQ, sizeof(ICC_RGB_D65_202_Rel_PeQ));
		return bytes;
	}();
	static const auto chroma = [] {
		std::array<char, 32> data {};
		size_t i = 0;
		for (unsigned value : { 31270u, 32900u, 70800u, 29200u, 17000u, 79700u, 13100u, 4600u })
			for (int shift : { 24, 16, 8, 0 }) data[i++] = static_cast<char>(value >> shift);
		return data;
	}();
	const FPNGEAdditionalChunk chunks[] {
		{ { 'i','C','C','P' }, profile.data(), static_cast<int>(profile.size()) },
		{ { 'c','H','R','M' }, chroma.data(), static_cast<int>(chroma.size()) }
	};
	if (hdr)
	{
		options.num_additional_chunks = 2;
		options.additional_chunks = chunks;
	}
	const size_t bytes = hdr ? 2 : 1;
	const size_t capacity = FPNGEOutputAllocSize(bytes, 3, image.width, image.height, &options);
	if (!capacity) throw std::runtime_error("Invalid screenshot dimensions");
	std::vector<std::uint8_t> png(capacity);
	const size_t size = FPNGEEncode(bytes, 3, rgb, image.width, image.width * 3 * bytes, image.height,
	                              png.data(), png.size(), &options);
	if (!size || size > capacity) throw std::runtime_error("The PNG image could not be created");
	png.resize(size);
	return png;
}

std::vector<std::uint8_t> EncodeHdr(const Image& image)
{
	if (!image.hdr || !image.width || !image.height || image.width > 32768 || image.height > 32768 ||
	    image.pixels.size() != static_cast<size_t>(image.width) * image.height)
		throw std::invalid_argument("Invalid HDR screenshot");
	std::vector<std::uint16_t> rgb(image.pixels.size() * 3);
	for (size_t i = 0; i < image.pixels.size(); ++i)
	{
		const auto pixel = Linear709To2020(image.pixels[i]);
		for (size_t c = 0; c < 3; ++c)
			rgb[i * 3 + c] = static_cast<std::uint16_t>(std::lround(
				color::NitsToPq(std::clamp(pixel[c] * 80.0, 0.0, 10000.0)) * 65535.0));
	}
	if (CanUseFpnge()) return EncodeLevel4(image, rgb.data(), true);
	std::vector<std::uint8_t> png;
	const auto append = [](void* context, void* data, int length)
	{
		auto& bytes = *static_cast<std::vector<std::uint8_t>*>(context);
		const auto begin = static_cast<const std::uint8_t*>(data);
		bytes.insert(bytes.end(), begin, begin + length);
	};
	// BT.2020 primaries, ST 2084/PQ transfer, full-range RGB. The writer also
	// embeds an ICC profile for image viewers that do not yet read cICP tags.
	if (!stbi_write_hdr_png_to_func(append, &png, static_cast<int>(image.width), static_cast<int>(image.height),
	                               3, rgb.data(), 0, 9, 16))
		throw std::runtime_error("The HDR PNG could not be created");
	return png;
}
}

// ReShade uses this same HDR PNG extension and fpng for its SDR screenshots.
// These vendored writers retain their original public-domain license notices.
#include "screenshot.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "third_party/stb/stb_image_write.h"
using stbi_us = unsigned short;
#include "third_party/stb/stb_image_write_hdr_png.h"

namespace screenshot
{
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

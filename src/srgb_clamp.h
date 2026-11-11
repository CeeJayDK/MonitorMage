#pragma once
#include "gamut_math.h"
#include "mhc_profile.h"
#include <string>
#include <vector>

namespace clamp
{
inline constexpr gamut::Primaries ADOBE_RGB { { 0.64, 0.33 }, { 0.21, 0.71 }, { 0.15, 0.06 }, { 0.3127, 0.3290 } };
struct Config
{
	bool Enabled = false;
	int Mode = 0; // Display report, Display P3, Adobe RGB, sRGB, imported ICC.
	gamut::Primaries Imported = gamut::SRGB;
};

inline gamut::Matrix SdrMatrix(const gamut::Primaries& panel)
{
	// Windows' SDR wire is sRGB, even when the panel interprets its RGB
	// numbers using wider primaries. Compensate that interpretation in XYZ.
	const auto wire = gamut::RgbToXyz(gamut::SRGB);
	const auto source_to_panel = gamut::Multiply(gamut::Inverse(gamut::RgbToXyz(panel)), wire);
	return gamut::Multiply(wire, gamut::Multiply(source_to_panel, gamut::Inverse(wire)));
}

inline gamut::Primaries EdidPrimaries(const std::vector<unsigned char>& bytes)
{
	constexpr unsigned char HEADER[] { 0, 255, 255, 255, 255, 255, 255, 0 };
	if (bytes.size() < 128 || !std::equal(std::begin(HEADER), std::end(HEADER), bytes.begin()))
		throw std::invalid_argument("The display's color information is missing. Choose its gamut manually or use an ICC profile.");
	unsigned checksum = 0;
	for (size_t i = 0; i < 128; ++i) checksum += bytes[i];
	if (checksum % 256 != 0)
		throw std::invalid_argument("The display's color information is damaged. Choose its gamut manually or use an ICC profile.");
	const auto component = [&](int high, int low_byte, int shift)
	{
		return ((static_cast<unsigned>(bytes[high]) << 2) | ((bytes[low_byte] >> shift) & 3)) / 1024.0;
	};
	gamut::Primaries result { { component(27, 25, 6), component(28, 25, 4) },
	                         { component(29, 25, 2), component(30, 25, 0) },
	                         { component(31, 26, 6), component(32, 26, 4) }, gamut::SRGB.white };
	gamut::RgbToXyz(result); // Reject absent/degenerate primaries, not a guessed gamut.
	return result;
}

inline gamut::Primaries IccPrimaries(const mhc::Bytes& bytes)
{
	// Import only bounded profiles: a malformed tag table must not make
	// ReadTags duplicate gigabytes of overlapping data into temporary vectors.
	const size_t count = mhc::Read32(bytes, 128);
	if (count > 256) throw std::invalid_argument("The ICC profile contains too many tags.");
	size_t remaining = 64 * 1024 * 1024;
	for (size_t i = 0; i < count; ++i)
	{
		const size_t length = mhc::Read32(bytes, 140 + i * 12);
		if (length > remaining) throw std::invalid_argument("The ICC profile contains too much tag data.");
		remaining -= length;
	}
	const auto tags = mhc::ReadTags(bytes);
	const auto fixed = [](const mhc::Bytes& data, size_t at)
	{
		return static_cast<std::int32_t>(mhc::Read32(data, at)) / 65536.0;
	};
	const auto find = [&](std::uint32_t signature) -> const mhc::Bytes&
	{
		const auto at = std::find_if(tags.begin(), tags.end(), [&](const mhc::Tag& tag) { return tag.signature == signature; });
		if (at == tags.end()) throw std::invalid_argument("Choose a matrix-based RGB display ICC profile.");
		return at->data;
	};
	// ICC colorants are normally adapted to D50. Prefer the profile's own
	// adaptation matrix, otherwise use Bradford D50 -> D65. White balance is
	// deliberately kept separate from this gamut-only correction.
	gamut::Matrix adaptation { gamut::Vector { 0.9555766, -0.0230393, 0.0631636 },
	                          gamut::Vector { -0.0282895, 1.0099416, 0.0210077 },
	                          gamut::Vector { 0.0122982, -0.0204830, 1.3299098 } };
	for (const auto& tag : tags)
		if (tag.signature == 0x63686164)
		{
			if (tag.data.size() < 44 || mhc::Read32(tag.data, 0) != 0x73663332)
				throw std::invalid_argument("The ICC profile's color adaptation is damaged.");
			gamut::Matrix chad {};
			for (size_t r = 0; r < 3; ++r)
				for (size_t c = 0; c < 3; ++c) chad[r][c] = fixed(tag.data, 8 + (r * 3 + c) * 4);
			adaptation = gamut::Inverse(chad);
		}
	gamut::Primaries result = gamut::SRGB;
	gamut::Chromaticity* channels[] { &result.red, &result.green, &result.blue };
	const std::uint32_t signatures[] { 0x7258595a, 0x6758595a, 0x6258595a };
	for (size_t c = 0; c < 3; ++c)
	{
		const auto& tag = find(signatures[c]);
		if (tag.size() < 20 || mhc::Read32(tag, 0) != 0x58595a20)
			throw std::invalid_argument("The ICC profile's color primaries are damaged.");
		const auto xyz = gamut::Multiply(adaptation, gamut::Vector { fixed(tag, 8), fixed(tag, 12), fixed(tag, 16) });
		const double sum = xyz[0] + xyz[1] + xyz[2];
		if (!std::isfinite(sum) || sum <= 0.0) throw std::invalid_argument("The ICC profile has invalid color primaries.");
		*channels[c] = { xyz[0] / sum, xyz[1] / sum };
		const double xy_sum = channels[c]->x + channels[c]->y;
		// Quantized ICC colorants can put an otherwise valid boundary primary
		// a few millionths beyond x+y=1. Normalize only that rounding sliver.
		if (xy_sum > 1.0 && xy_sum <= 1.0001)
		{
			channels[c]->x /= xy_sum;
			channels[c]->y /= xy_sum;
		}
	}
	gamut::RgbToXyz(result);
	return result;
}
}

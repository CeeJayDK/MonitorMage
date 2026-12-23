#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>

namespace virtual_hdr
{
using Edid = std::array<std::uint8_t, 256>;

inline bool ValidBlock(const std::uint8_t* block)
{
	unsigned sum = 0;
	for (int i = 0; i < 128; ++i) sum += block[i];
	return sum % 256 == 0;
}

// Keep the monitor's identity, bit depth, timings and audio capabilities.
// Only the two CTA data blocks from the verified DisplayPort trial are added.
inline Edid Prepare(const Edid& original)
{
	constexpr std::uint8_t header[] { 0, 255, 255, 255, 255, 255, 255, 0 };
	if (!std::equal(std::begin(header), std::end(header), original.begin()) ||
	    !ValidBlock(original.data()) || !ValidBlock(original.data() + 128))
		throw std::runtime_error("The monitor description is incomplete or damaged.");
	if (original[18] != 1 || original[19] != 4 || original[20] != 0xb5)
		throw std::runtime_error("This test needs a monitor that reports 10-bit DisplayPort input.");
	if (original[126] != 1 || original[128] != 2 || original[129] != 3)
		throw std::runtime_error("This monitor uses a different description format.");
	Edid result = original;
	auto* cta = result.data() + 128;
	constexpr std::uint8_t extra[] { 0xe3, 5, 0xc0, 0, 0xe3, 6, 5, 1 };
	const int end = cta[2];
	if (end < 4 || end > 118 || std::any_of(cta + 119, cta + 127, [](auto v) { return v != 0; }))
		throw std::runtime_error("There is no space to add HDR without changing the monitor timings.");
	for (int i = 4; i < end;)
	{
		const int length = cta[i] & 31;
		const bool extended = (cta[i] >> 5) == 7;
		if (i + length >= end || (extended && !length))
			throw std::runtime_error("Invalid monitor data block.");
		if (extended && (cta[i + 1] == 5 || cta[i + 1] == 6))
			throw std::runtime_error("The monitor already lists color or HDR modes. Setup will leave them alone.");
		i += 1 + length;
	}
	std::copy_backward(cta + end, cta + 119, cta + 127);
	std::copy(std::begin(extra), std::end(extra), cta + end);
	cta[2] += 8;
	unsigned sum = 0;
	for (int i = 0; i < 127; ++i) sum += cta[i];
	cta[127] = static_cast<std::uint8_t>(0u - sum);
	return result;
}
}

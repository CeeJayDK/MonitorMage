#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace tone_map
{
using Rgb = std::array<float, 3>;

// Linear Rec.709, relative to paper white. Preserve the direction of the
// color from neutral by reducing chroma equally across all three channels.
inline Rgb ToSdr(Rgb rgb)
{
	// Differences vanish exactly on a gray ramp, including very bright whites.
	const float y = rgb[1] + .2126f * (rgb[0] - rgb[1]) + .0722f * (rgb[2] - rgb[1]);
	if (y <= 0.0f)
		return {};

	const auto [low, high] = std::minmax_element(rgb.begin(), rgb.end());
	if (y <= .75f && *low >= 0.0f && *high <= 1.0f)
		return rgb;

	const float mapped = y <= .75f ? y : 1.0f - .25f * std::exp(-4.0f * (y - .75f));
	float scale = mapped / y;
	if (*low < 0.0f)
		scale = mapped / (y - *low);
	if (*high > y)
		scale = std::min(scale, (1.0f - mapped) / (*high - y));
	for (float& channel : rgb)
		channel = std::clamp(mapped + (channel - y) * scale, 0.0f, 1.0f);
	return rgb;
}
}

#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace tone_map
{
using Rgb = std::array<float, 3>;

// Match the research presenter's highlight curve. Both branches have
// the same value and slope at the join. Units are multiples of paper white.
template <typename T>
inline T Shoulder(T relative)
{
	const T excess = relative - T(.75);
	return excess <= 0 ? T(.8) * relative : T(.6) + T(.4) * excess / (excess + T(.5));
}

// Linear Rec.709, relative to paper white. Preserve the direction of the
// color from neutral by reducing chroma equally across all three channels.
inline Rgb ToSdr(Rgb rgb)
{
	// Differences vanish exactly on a gray ramp, including very bright whites.
	const float y = rgb[1] + .2126f * (rgb[0] - rgb[1]) + .0722f * (rgb[2] - rgb[1]);
	if (y <= 0.0f)
		return {};

	const auto [low, high] = std::minmax_element(rgb.begin(), rgb.end());
	const float mapped = Shoulder(y);
	if (y <= .75f && *low >= 0.0f && *high <= 1.25f)
		return { .8f * rgb[0], .8f * rgb[1], .8f * rgb[2] };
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

#pragma once

namespace dither
{
// Linear light in scRGB units. Fit all three ranges within SDR white
// for the editor and the SDR version of the full-screen test.
constexpr float Gradient(int row, float x, bool hdr)
{
	const float peak[] { 0.1f, 0.6f, 3.0f };
	return peak[row] * x * x / (hdr ? 1.f : 3.f);
}
static_assert(Gradient(0, 0, false) == 0 && Gradient(2, 1, false) == 1 && Gradient(2, 1, true) == 3);
}

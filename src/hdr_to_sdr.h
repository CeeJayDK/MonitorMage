#pragma once
#include "color_math.h"
#include "gamut_math.h"
#include "tone_map.h"
#include <array>
#include <vector>

namespace hdr_to_sdr
{
// Offline experiment for an SDR panel accepting an HDR10 signal. This
// assumes full-range RGB and a panel that ignores HDR metadata. An actual
// HDR display would decode the resulting SDR values as PQ and look wrong.
inline gamut::Matrix PanelCompensation(const gamut::Primaries& panel)
{
	// Windows supplies XYZ -> BT.2020. Make its output the panel's RGB
	// coordinates instead. Both sets of primaries use D65.
	return gamut::ExpansionXyz(panel, gamut::BT2020, 1.0);
}

enum class Encoding { Srgb, Gamma22, Gamma24 };

inline double MapPq(double pq, double white_nits, Encoding encoding)
{
	color::RequireRange(white_nits, 80, 1000);
	const double linear = tone_map::Shoulder(color::PqToNits(pq) / white_nits);
	if (encoding == Encoding::Srgb)
		return color::SrgbEncode(linear);
	return std::pow(linear, 1.0 / (encoding == Encoding::Gamma22 ? 2.2 : 2.4));
}

// Each channel must be mapped independently in hardware. This cannot
// preserve hue in very bright saturated areas like a full RGB shader can.
inline std::array<std::vector<double>, 3> Curves(double white_nits, Encoding encoding)
{
	std::vector<double> curve(4096);
	for (size_t i = 0; i < curve.size(); ++i)
		curve[i] = MapPq(static_cast<double>(i) / (curve.size() - 1), white_nits, encoding);
	return { curve, curve, curve };
}
}

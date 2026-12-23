#pragma once
#include "color_math.h"
#include "gamut_math.h"
#include "tone_map.h"
#include "srgb_clamp.h"
#include <array>
#include <vector>

namespace hdr_to_sdr
{
// Output correction for an SDR panel accepting an HDR10 signal. This
// assumes full-range RGB and a panel that ignores HDR metadata. An actual
// HDR display would decode the resulting SDR values as PQ and look wrong.
inline gamut::Matrix PanelCompensation(const gamut::Primaries& panel)
{
	// Windows supplies XYZ -> BT.2020. Make its output the panel's RGB
	// coordinates instead. Both sets of primaries use D65.
	return gamut::ExpansionXyz(panel, gamut::BT2020, 1.0);
}

enum class Target { Off, Srgb, DisplayP3, AdobeRgb };
enum class Encoding { Srgb, Gamma22, Gamma24, AdobeRgb };

inline gamut::Matrix PanelMatrix(Target target)
{
	switch (target)
	{
		case Target::Srgb: return PanelCompensation(gamut::SRGB);
		case Target::DisplayP3: return PanelCompensation(gamut::DISPLAY_P3);
		case Target::AdobeRgb: return PanelCompensation(clamp::ADOBE_RGB);
		default: throw std::invalid_argument("Invalid SDR display mode");
	}
}

inline void ValidatePanelWhite(double nits)
{
	if (!std::isfinite(nits) || nits < 80 || nits > 1000)
		throw std::invalid_argument("HDR to SDR needs Windows SDR white between 80 and 1000 nits.");
}

inline double MapPq(double pq, double white_nits, Encoding encoding)
{
	ValidatePanelWhite(white_nits);
	const double linear = tone_map::Shoulder(color::PqToNits(pq) / white_nits);
	if (encoding == Encoding::Srgb)
		return color::SrgbEncode(linear);
	if (encoding == Encoding::AdobeRgb)
		return std::pow(linear, 256.0 / 563.0);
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

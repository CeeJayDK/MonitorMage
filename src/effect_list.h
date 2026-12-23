#pragma once
#include <windows.h>
#include <functional>
#include <vector>
#include <array>
// Effect numbers, in the same order as effects::EFFECT_NAMES.
namespace effect
{
enum Id : int
{
	ContrastCurves,
	HdrGamma,
	ColorBalance,
	MidtoneGamma,
	Levels,
	ShadowsHighlights,
	CustomCurves,
	Imported1dLut,
	SplitToning,
	ColorFilters,
	NightLight,
	Saturation,
	ChannelMixer,
	GamutExpansion,
	SrgbClamp,
	HdrToSdr,
	Dithering,
	Count,
	FirstCreative = ColorBalance,
	FirstWindows = ColorFilters,
};
}

namespace effects
{
inline constexpr int ROW_HEIGHT = 34;
// The viewport uses parent-client pixels, including room for overflow arrows.
void Layout(HWND list, const RECT& viewport, bool visible = true);
bool RouteWheel(HWND target, WPARAM keys_and_delta, LPARAM screen_point);
void AttachHeading(HWND heading, HWND list, bool& expanded, std::function<void()> changed);
void Attach(HWND list, std::function<void(int)> toggle, std::function<void(int, int)> move);
inline constexpr const wchar_t* EFFECT_NAMES[] { L"Contrast curves", L"HDR gamma",       L"Color balance",
	                                             L"Midtone gamma",   L"Levels",          L"Shadows / highlights",
	                                             L"Custom curves",   L"Imported 1D LUT", L"Split toning", L"Color filters",
	                                             L"Night light",     L"Saturation",      L"Channel mixer", L"Gamut expansion", L"sRGB clamp", L"HDR to SDR", L"Dithering" };
void Update(HWND list, const std::vector<int>& order, const std::array<bool, effect::Count>& enabled, bool hdr_paused,
            int selected_role, bool powered, bool gamut_powered = true, bool clamp_powered = true, bool panel_powered = true, bool dither_powered = true);
bool Draw(const DRAWITEMSTRUCT&);
}

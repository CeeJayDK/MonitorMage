#pragma once
#include <windows.h>
#include <stdexcept>

namespace depth
{
// NVIDIA NV_COLOR_DATA_V5. Keep the existing pixel format, color space and
// range when querying a different bit depth for the current video timing.
struct Signal
{
	UINT version = 0x50018;
	USHORT size = 24;
	BYTE command = 1, pad = 0;
	BYTE format = 0, colorimetry = 0xff, range = 0, reserved = 0;
	UINT bpc = 0, policy = 0, depth = 0;
};
static_assert(sizeof(Signal) == 24);
using Control = int(__cdecl*)(UINT, Signal*);
inline constexpr UINT bits[] { 0, 6, 8, 10, 12, 16 };

inline bool Valid(const Signal& signal)
{
	return signal.bpc >= 1 && signal.bpc <= 5 && signal.policy <= 1;
}

inline Signal Request(const Signal& current, UINT choice)
{
	if (!Valid(current) || choice > 5) throw std::invalid_argument("Unknown output depth");
	Signal request = current;
	request.bpc = choice;
	request.policy = choice == 0 ? 1 : 0;
	request.command = 3;
	return request;
}

inline bool Matches(const Signal& actual, const Signal& wanted)
{
	return Valid(actual) && actual.format == wanted.format && actual.range == wanted.range &&
	       actual.colorimetry == wanted.colorimetry && actual.policy == wanted.policy &&
	       (wanted.bpc == 0 || actual.bpc == wanted.bpc);
}

// Apply must independently check the physical connection. Readback can
// fail during a rejected link change even while the target remains present.
template<class Display, class Delay>
bool Restore(Display& display, const Signal& original, Delay delay)
{
	for (int attempt = 0; attempt < 4; ++attempt)
	{
		try
		{
			if (Matches(display.Read(), original)) return true;
		}
		catch (const std::exception&) {}
		try
		{
			display.Apply(original);
			delay(900);
			if (Matches(display.Read(), original)) return true;
		}
		catch (const std::exception&) {}
		delay(500);
	}
	return false;
}

inline bool Supported(Control control, UINT id, Signal request)
{
	request.command = 3;
	return control && control(id, &request) == 0;
}
}

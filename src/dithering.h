#pragma once
#include <windows.h>
#include <array>
#include <string>
#include <stdexcept>

namespace dither
{
constexpr UINT PREVIEW = WM_APP + 73;
constexpr DWORD KEEP = 0x4d4d0100;
constexpr int DEFAULT_MODE = 2;
constexpr int MODE_COUNT = 17;
struct Mode
{
	UINT state = 0, bits = 0, type = 0;
};
struct Reading
{
	UINT version = 0x10018;
	Mode mode {};
	UINT bits_caps = 0, mode_caps = 0;
};
static_assert(sizeof(Reading) == 24);

constexpr Mode Value(int i)
{
	if (i < 2) return { i == 0 ? 0u : 2u, 0, 0 };
	constexpr UINT BITS[] { 1, 2, 0 };
	return { 1, BITS[(i - 2) / 5], static_cast<UINT>((i + 2) % 5) };
}

constexpr bool Same(Mode a, Mode b)
{
	return a.state == b.state && (a.state != 1 || (a.bits == b.bits && a.type == b.type));
}

inline std::wstring Label(int index)
{
	if (index == 0) return L"Driver auto";
	if (index == 1) return L"Disabled";
	constexpr const wchar_t* TYPES[] { L"dynamic", L"static", L"dynamic 2x2", L"static 2x2", L"temporal" };
	const auto mode = Value(index);
	return std::to_wstring(6 + mode.bits * 2) + L"-bit " + TYPES[mode.type];
}

struct Config
{
	bool enabled = false;
	int index = DEFAULT_MODE;
};

constexpr int ModeIndex(Mode actual)
{
	for (int i = 0; i < MODE_COUNT; ++i)
		if (Same(actual, Value(i))) return i;
	return -1;
}

inline std::wstring CurrentStatus(int actual, Config config, bool powered)
{
	if (actual < 0 || actual >= MODE_COUNT) return L"Cannot read the current NVIDIA mode.";
	auto text = L"Current: " + Label(actual);
	if (!config.enabled) text += L"  (correction off)";
	else if (!powered) text += L"  (paused)";
	else if (actual != config.index) text += L"  (differs from Mode)";
	return text;
}

inline UINT Supported(const Reading& r)
{
	UINT mask = 3;
	for (int i = 2; i < MODE_COUNT; ++i)
	{
		const auto m = Value(i);
		if ((r.bits_caps & (1u << m.bits)) && (r.mode_caps & (1u << m.type))) mask |= 1u << i;
	}
	return mask;
}

// Preserve the actual pre-test setting, including Disabled or manual patterns.
// A different value on readback belongs to another writer.
struct Session
{
	Mode original {}, last {};
	bool owned = false;

	template<class Device>
	bool Apply(Device& device, int index)
	{
		const auto current = device.Read();
		if (owned && !Same(current.mode, last))
		{
			owned = false;
			return false;
		}
		if (index < 0 || index >= MODE_COUNT || !(Supported(current) & (1u << index)))
			throw std::runtime_error("Unsupported mode");
		if (!owned) original = current.mode;
		const auto wanted = Value(index);
		if (!Same(current.mode, wanted)) device.Write(wanted);
		last = wanted;
		owned = true;
		if (!Same(device.Read().mode, wanted)) throw std::runtime_error("Readback failed");
		return true;
	}

	template<class Device>
	void Restore(Device& device)
	{
		if (!owned) return;
		const auto current = device.Read().mode;
		if (Same(current, last) && !Same(current, original))
		{
			device.Write(original);
			if (!Same(device.Read().mode, original)) throw std::runtime_error("Restore failed");
		}
		owned = false;
	}
};
}

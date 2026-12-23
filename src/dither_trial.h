#pragma once
#include "dithering.h"
#include <algorithm>

namespace dither
{
struct Button
{
	RECT bounds;
	UINT key;
	const wchar_t* label;
	bool selected, enabled;
};

struct Buttons
{
	Button items[12] {};
	int count = 0;
	UINT Hit(POINT point) const
	{
		for (int i = 0; i < count; ++i)
		{
			const auto& b = items[i];
			const auto& r = b.bounds;
			if (b.enabled && point.x >= r.left && point.x < r.right && point.y >= r.top && point.y < r.bottom)
				return b.key;
		}
		return 0;
	}
};

struct Trial
{
	int pair[2];
	UINT mask;
	bool blind, revealed = false;
	int side = 0, last_spatial;

	Trial(int first, int other, UINT supported, bool swap) :
		pair { first, other }, mask(supported), blind(other >= 0), last_spatial(3)
	{
		if (!Allowed(first) || (blind && (!Allowed(other) || first == other)))
			throw std::invalid_argument("Invalid comparison");
		if (blind && swap) std::swap(pair[0], pair[1]);
	}

	bool Allowed(int index) const
	{
		return index >= 0 && index < MODE_COUNT && (mask & (1u << index));
	}

	int Current() const { return pair[side]; }

	std::wstring Title() const
	{
		if (!blind) return Label(Current());
		std::wstring name = side == 0 ? L"A" : L"B";
		if (revealed) name += L"   " + Label(Current());
		return name;
	}

	Buttons Controls(int width, int height) const
	{
		Buttons buttons;
		const int pad = width / 60, gap = std::max(2, height / 40);
		const auto row = [&](int line, const char* keys, std::initializer_list<const wchar_t*> labels)
		{
			const int n = static_cast<int>(labels.size());
			const int y = height * (4 + 3 * line) / 10;
			int i = 0;
			for (auto label : labels)
			{
				const UINT key = keys[i];
				auto test = *this;
				const bool change = test.Choose(key);
				const bool selected = blind ? (key == UINT(side ? 'B' : 'A')) :
					(key == '0' && Current() == 0) || (key == 'X' && Current() == 1) ||
					(Current() >= 2 && key == UINT('1' + (Current() - 2) % 5));
				const RECT bounds { pad + i * (width - 2 * pad) / n + gap, y,
					pad + (i + 1) * (width - 2 * pad) / n - gap, height * (7 + 3 * line) / 10 - gap };
				buttons.items[buttons.count++] = { bounds, key, label, selected,
					change || selected || key == VK_RETURN || key == VK_ESCAPE };
				++i;
			}
		};
		if (blind)
		{
			row(0, "AB ", { L"A", L"B", L"Space  Toggle" });
			row(1, "\r\x1b", { revealed ? L"Enter  Use this mode" : L"Enter  Reveal names", L"Esc  Cancel" });
		}
		else
		{
			row(0, "12345", { L"1  Temporal", L"2  Dynamic", L"3  Static", L"4  Dynamic 2x2", L"5  Static 2x2" });
			row(1, "0XD T\r\x1b", { L"0  Auto", L"X  Disabled", L"D  Bits", L"Space  Next",
				L"T  Compare", L"Enter  Use", L"Esc  Cancel" });
		}
		return buttons;
	}

	bool Choose(UINT key)
	{
		const auto previous = Current();
		if (blind)
		{
			if (key == 'A' || key == '1') side = 0;
			if (key == 'B' || key == '2') side = 1;
			if (key == VK_SPACE || key == VK_LEFT || key == VK_RIGHT) side ^= 1;
			return Current() != previous;
		}
		const int base = previous < 2 ? DEFAULT_MODE : previous - (previous - 2) % 5;
		int next = previous;
		if (key == VK_LEFT || key == VK_RIGHT || key == VK_SPACE)
		{
			const int step = key == VK_LEFT ? MODE_COUNT - 1 : 1;
			do { next = (next + step) % MODE_COUNT; } while (!Allowed(next));
		}
		else if (key == '0') next = 0;
		else if (key == 'X') next = 1;
		else if (key >= '1' && key <= '5') next = base + key - '1';
		else if (key == 'T') next = previous == base ? base + (last_spatial - 2) % 5 : base;
		else if (key == 'D')
		{
			for (int step : { 5, 10 })
			{
				const int candidate = 2 + (std::max(previous, 2) - 2 + step) % 15;
				if (Allowed(candidate))
				{
					next = candidate;
					break;
				}
			}
		}
		if (!Allowed(next) || next == previous) return false;
		if (previous >= 2 && Value(previous).type != 4) last_spatial = previous;
		pair[0] = next;
		return true;
	}
};
}

// SDR test cards. Coordinates are physical pixels, including at fractional DPI.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <stdexcept>

namespace cards
{
int Run(const std::wstring& requested, bool check);
constexpr int COUNT = 4;
constexpr int LEVELS[] { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 16, 20, 24, 32 };

inline int GammaCode(int column, int row)
{
	return static_cast<int>(std::lround(255 * std::pow((row + 1) / 4., 10. / (18 + column))));
}

inline int RampCode(int x, int width, bool steps)
{
	if (steps) return (x * 16 / width) * 17;
	return (x * 255 + (width - 1) / 2) / (width - 1);
}

struct Canvas
{
	int w, h, unit;
	HDC dc = nullptr;
	HBITMAP bitmap = nullptr;
	HGDIOBJ original = nullptr;
	DWORD* pixels = nullptr;

	Canvas(int width, int height) : w(width), h(height), unit(std::min(w / 50, h / 29))
	{
		if (unit < 8) throw std::runtime_error("Display too small");
		BITMAPINFO info {};
		info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
		void* bits = nullptr;
		dc = CreateCompatibleDC(nullptr);
		if (dc) bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (!bitmap)
		{
			if (dc) DeleteDC(dc);
			throw std::runtime_error("Cannot allocate display pattern");
		}
		pixels = static_cast<DWORD*>(bits);
		original = SelectObject(dc, bitmap);
		SetBkMode(dc, TRANSPARENT);
	}
	Canvas(const Canvas&) = delete;
	Canvas& operator=(const Canvas&) = delete;
	~Canvas()
	{
		SelectObject(dc, original);
		DeleteObject(bitmap);
		DeleteDC(dc);
	}

	void Box(int x, int y, int right, int bottom, COLORREF color)
	{
		RECT rect { x, y, right, bottom };
		SetDCBrushColor(dc, color);
		FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
	}

	void Text(const std::wstring& text, int left, int right, int center, int size, COLORREF ink, bool bold = false)
	{
		const auto font = CreateFontW(-size, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
		const auto old = SelectObject(dc, font);
		SetTextColor(dc, ink);
		RECT rect { left, center - size, right, center + size };
		DrawTextW(dc, text.c_str(), -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
		SelectObject(dc, old);
		DeleteObject(font);
	}

	void Levels(bool white, bool labels, int top, int bottom)
	{
		const int row = (bottom - top) / 2;
		const int gap = unit / 2;
		for (int i = 0; i < 16; ++i)
		{
			const int x = (i % 8) * w / 8, right = (i % 8 + 1) * w / 8;
			const int y = top + row * (i / 8);
			const int value = white ? 255 - LEVELS[i] : LEVELS[i];
			Box(x + gap, y + gap, right - gap, y + row - 2 * unit, RGB(value, value, value));
			if (labels) Text(std::to_wstring(value), x, right, y + row - unit, unit,
				white ? RGB(110,110,110) : RGB(125,125,125));
		}
	}

	void Gamma(bool labels, int top, int bottom)
	{
		const int left = w / 14, width = w - 2 * left;
		const int row = (bottom - top - 2 * unit) / 3;
		for (int j = 0; j < 3; ++j)
		{
			const int y = top + j * row;
			const int lines = (row - unit / 2) / 4 * 4;
			if (labels) Text(std::to_wstring((j + 1) * 25) + L"%", 0, left, y + lines / 2,
				unit * 4 / 5, RGB(228,228,228));
			// Each four-line period has 1, 2 or 3 white lines. The middle
			// row alternates every line. No filtering, resampling or text here.
			GdiFlush();
			for (int k = 0; k < lines; ++k)
			{
				const bool on = j == 1 ? k % 2 == 0 : k % 4 <= j;
				std::fill_n(pixels + (y + k) * w + left, width, on ? 0xffffffu : 0u);
			}
			for (int i = 0; i < 9; ++i)
			{
				const int x = left + i * width / 9, right = left + (i + 1) * width / 9;
				const int level = GammaCode(i, j);
				Box(x + width / 90, y + lines / 5, right - width / 90, y + lines * 4 / 5, RGB(level, level, level));
				const int g = 18 + i;
				if (labels && j == 2)
					Text(std::to_wstring(g / 10) + L"." + std::to_wstring(g % 10), x, right, bottom - unit, unit,
						RGB(235,235,235), i == 4);
			}
		}
	}

	void Ramp(bool labels, int top, int bottom)
	{
		const int mid = (top + bottom) / 2;
		const int start = top + 2 * unit;
		const int width = w - 2 * unit;
		if (labels)
		{
			Text(L"Full range    /    256 shades", 0, w, top + unit, unit, RGB(206,206,206));
			Text(L"Reference    /    16 steps", 0, w, mid + unit, unit, RGB(206,206,206));
		}
		GdiFlush();
		for (int i = 0; i < 2; ++i)
		{
			const int first = i ? mid + 2 * unit : start;
			const int end = i ? bottom - 2 * unit : mid;
			auto* line = pixels + first * w + unit;
			for (int x = 0; x < width; ++x) line[x] = RampCode(x, width, i != 0) * 0x010101u;
			for (int y = first + 1; y < end; ++y) std::copy_n(line, width, pixels + y * w + unit);
		}
		if (labels)
			for (int i = 0; i < 16; ++i)
				Text(std::to_wstring(i * 17), unit + i * width / 16, unit + (i + 1) * width / 16,
					bottom - unit, unit * 4 / 5, RGB(201,201,201));
	}

	static constexpr UINT actions[] { VK_SPACE, 'M', VK_TAB, 'H', VK_ESCAPE };

	UINT Hit(int x, int y) const
	{
		if (x < 0 || x >= w || y < 0 || y >= h) return 0;
		if (y < 2 * unit) return '1' + ((x + 1) * COUNT - 1) / w;
		if (y >= h - 2 * unit) return actions[((x + 1) * 5 - 1) / w];
		return 0;
	}

	void Draw(int page, bool labels, const std::wstring& display, bool all)
	{
		constexpr const wchar_t* titles[] { L"1    Black levels", L"2    White levels", L"3    Gamma", L"4    Grayscale ramp" };
		constexpr const wchar_t* hints[] {
			L"Look for the darkest patch you can separate from the black background (0).",
			L"Look for the brightest patch you can separate from the white background (255).",
			L"Step back until the lines blend. Find the gray patch that disappears in each row.",
			L"Look for sudden jumps or color tints in the upper ramp. The lower steps are intentional."
		};
		const bool white = page == 1;
		const auto ink = white ? RGB(49,54,60) : RGB(168,175,184);
		const auto accent = white ? RGB(0,93,135) : RGB(97,198,242);
		const auto bg = white ? RGB(255,255,255) : page == 2 ? RGB(75,75,75) : RGB(0,0,0);
		Box(0, 0, w, h, bg);
		const int top = 5 * unit, bottom = h - 4 * unit;
		if (labels)
		{
			const auto bar = white ? RGB(238,241,244) : RGB(26,29,34);
			Box(0, 0, w, 2 * unit, bar);
			for (int i = 0; i < COUNT; ++i)
			{
				const int x = i * w / COUNT, right = (i + 1) * w / COUNT;
				Text(titles[i], x, right, unit, unit * 9 / 10, i == page ? accent : ink, true);
				if (i == page) Box(x, 2 * unit - std::max(2,unit / 12), right, 2 * unit, accent);
			}
			Text(hints[page], 0, w, 7 * unit / 2, unit, page == 2 ? RGB(248,248,248) : ink);
			Box(0, h - 7 * unit / 2, w, h, bar);
			Text(display, unit, w - unit, h - 5 * unit / 2, unit * 4 / 5, accent, true);
			const wchar_t* controls[] { L"Space  Next", all ? L"M  One screen" : L"M  All screens",
				L"Tab  Move", L"H  Hide labels", L"Esc  Exit" };
			for (int i = 0; i < 5; ++i)
			{
				const int left = w * i / 5, right = w * (i + 1) / 5;
				Box(left + 2, h - 2 * unit, right - 2, h, RGB(54, 60, 69));
				Text(controls[i], left, right, h - unit, std::min(unit * 4 / 5, w / 42), ink);
			}
		}
		if (page <= 1) Levels(white, labels, top, bottom);
		else if (page == 2) Gamma(labels, top, bottom);
		else Ramp(labels, top, bottom);
		GdiFlush();
	}
};
}

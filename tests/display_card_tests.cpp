#include "display_cards.h"
#include "gradient_preview.h"
#include <fstream>
#include <filesystem>
#include <iostream>

static void Check(bool ok)
{
	if (!ok) throw std::runtime_error("Incorrect display pattern");
}

static void Save(const cards::Canvas& card, const std::filesystem::path& path)
{
	const DWORD size = card.w * card.h * 4;
	BITMAPFILEHEADER file { 0x4d42, 54 + size, 0, 0, 54 };
	BITMAPINFOHEADER info { 40, card.w, -card.h, 1, 32, BI_RGB };
	std::ofstream out(path, std::ios::binary);
	out.write(reinterpret_cast<const char*>(&file), sizeof(file));
	out.write(reinterpret_cast<const char*>(&info), sizeof(info));
	out.write(reinterpret_cast<const char*>(card.pixels), size);
	Check(out.good());
}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		for (int width : { 640, 1365, 1920, 3840 })
		{
			const int height = std::max(480, width * 9 / 16);
			std::vector<DirectX::PackedVector::XMHALF4> line(width);
			for (bool hdr : { false, true })
				for (int row = 0; row < 3; ++row)
				{
					dither::FillGradient(line.data(), width, row, hdr);
					int levels = 1;
					for (int i = 1; i < width; ++i)
					{
						Check(line[i].x == line[i].y && line[i].x == line[i].z);
						Check(line[i].x >= line[i - 1].x);
						if (line[i].x != line[i - 1].x) ++levels;
					}
					Check(levels > 256);
				}
			cards::Canvas c(width, height);
			const int u = c.unit, top = 5 * u, bottom = height - 4 * u;
			for (int i = 0; i < 5; ++i)
				Check(c.Hit(width * i / 5, height - u) == cards::Canvas::actions[i]);
			Check(!c.Hit(width / 2, height / 2));
			Check(c.Hit(width - 1, 0) == '4');
			const auto check = [&](int x, int y, int code)
			{
				Check((c.pixels[y * width + x] & 0xffffffu) == code * 0x010101u);
			};
			for (int page = 0; page < 4; ++page)
			{
				c.Draw(page, true, L"U28E590 DP    /    SDR    /    1920 × 1080", false);
				if (width == 1920 && argc == 2)
					Save(c, std::filesystem::path(argv[1]) / ("pattern" + std::to_string(page) + ".bmp"));
				if (page <= 1)
				{
					check(0, top, page ? 255 : 0);
					for (int i = 0; i < 16; ++i)
					{
						const int level = cards::LEVELS[i];
						check((2 * (i % 8) + 1) * width / 16, top + (bottom - top) / 2 * (i / 8) + u,
							page ? 255 - level : level);
					}
				}
				else if (page == 2)
				{
					const int row = (bottom - top - 2 * u) / 3;
					for (int j = 0; j < 3; ++j)
					{
						const int y = top + row * j;
						for (int k = 0; k < 4; ++k)
							check(width / 14, y + k, (j == 1 ? k % 2 == 0 : k <= j) ? 255 : 0);
						const int expected[] { 136, 186, 224 };
						check(width / 2, y + row / 2, expected[j]);
					}
				}
				else
				{
					const int w = width - 2 * u;
					for (int x = 0; x < w; ++x)
					{
						check(u + x, top + 3 * u, static_cast<int>(std::round(255. * x / (w - 1))));
						check(u + x, (top + bottom) / 2 + 3 * u, (16 * x / w) * 17);
					}
				}
				c.Draw(page, false, L"", true);
				check(0, 0, page == 1 ? 255 : page == 2 ? 75 : 0);
			}
		}
		return 0;
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

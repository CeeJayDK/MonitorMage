#include "srgb_clamp.h"
#include <iostream>

namespace
{
void Check(bool condition, const char* message)
{
	if (!condition) throw std::runtime_error(message);
}
void Near(const gamut::Vector& a, const gamut::Vector& b, double tolerance = 0.0000001)
{
	for (size_t c = 0; c < 3; ++c) Check(std::abs(a[c] - b[c]) < tolerance, "Clamped colors differ from sRGB reference");
}
std::vector<unsigned char> Edid(const gamut::Primaries& panel)
{
	std::vector<unsigned char> bytes(128);
	std::fill(bytes.begin() + 1, bytes.begin() + 7, static_cast<unsigned char>(255));
	const double values[] { panel.red.x, panel.red.y, panel.green.x, panel.green.y, panel.blue.x, panel.blue.y,
	                        panel.white.x, panel.white.y };
	for (size_t i = 0; i < 8; ++i)
	{
		const auto fixed = static_cast<unsigned>(std::lround(values[i] * 1024.0));
		bytes[27 + i] = static_cast<unsigned char>(fixed >> 2);
		bytes[25 + i / 4] |= static_cast<unsigned char>((fixed & 3) << (6 - 2 * (i % 4)));
	}
	unsigned sum = 0;
	for (auto value : bytes) sum += value;
	bytes[127] = static_cast<unsigned char>(0 - sum);
	return bytes;
}
}
int main()
{
	try
	{
		const auto wire = gamut::RgbToXyz(gamut::SRGB);
		for (const auto& panel : { gamut::SRGB, gamut::DISPLAY_P3, clamp::ADOBE_RGB })
		{
			const auto adjustment = clamp::SdrMatrix(panel);
			const auto to_codes = gamut::Multiply(gamut::Inverse(wire), gamut::Multiply(adjustment, wire));
			for (int r = 0; r <= 4; ++r)
				for (int g = 0; g <= 4; ++g)
					for (int b = 0; b <= 4; ++b)
					{
						const gamut::Vector input { r / 4.0, g / 4.0, b / 4.0 };
						const auto codes = gamut::Multiply(to_codes, input);
						Near(gamut::Multiply(gamut::RgbToXyz(panel), codes), gamut::Multiply(wire, input));
						for (auto value : codes) Check(value >= -0.000001 && value <= 1.000001, "Clamping clipped an sRGB color");
					}
			for (double value : { 0.0, 0.01, 0.5, 1.0 })
				Near(gamut::Multiply(to_codes, gamut::Vector { value, value, value }), { value, value, value });
			const auto decoded = clamp::EdidPrimaries(Edid(panel));
			Check(std::abs(decoded.red.x - panel.red.x) < 0.001, "EDID red primary decoded incorrectly");
			Check(std::abs(decoded.green.y - panel.green.y) < 0.001, "EDID green primary decoded incorrectly");
		}
		for (auto broken : { std::vector<unsigned char> {}, std::vector<unsigned char>(128), Edid(gamut::SRGB) })
		{
			if (!broken.empty()) broken[40] ^= 1;
			bool rejected = false;
			try { clamp::EdidPrimaries(broken); } catch (const std::invalid_argument&) { rejected = true; }
			Check(rejected, "Damaged display data was accepted");
		}
		// Build a matrix ICC profile with explicit D65 -> D50 adaptation.
		const gamut::Matrix chad { gamut::Vector { 1.0478112, 0.0228866, -0.0501270 },
		                          gamut::Vector { 0.0295424, 0.9904844, -0.0170491 },
		                          gamut::Vector { -0.0092345, 0.0150436, 0.7521316 } };
		const auto p3 = gamut::RgbToXyz(gamut::DISPLAY_P3);
		mhc::Bytes profile(316);
		mhc::Write32(profile, 0, 316); mhc::Write32(profile, 8, 0x04000000);
		mhc::Write32(profile, 12, 0x6d6e7472); mhc::Write32(profile, 16, 0x52474220);
		mhc::Write32(profile, 20, 0x58595a20); mhc::Write32(profile, 36, 0x61637370);
		mhc::Write32(profile, 128, 5);
		const unsigned signatures[] { 0x7258595a, 0x6758595a, 0x6258595a, 0x77747074, 0x63686164 };
		for (size_t i = 0; i < 5; ++i)
		{
			const size_t offset = 192 + i * 20;
			mhc::Write32(profile, 132 + i * 12, signatures[i]);
			mhc::Write32(profile, 136 + i * 12, static_cast<unsigned>(offset));
			mhc::Write32(profile, 140 + i * 12, i == 4 ? 44 : 20);
			mhc::Write32(profile, offset, i == 4 ? 0x73663332 : 0x58595a20);
			if (i < 4)
			{
				gamut::Vector xyz = gamut::ToXyz(gamut::SRGB.white);
				if (i < 3) xyz = { p3[0][i], p3[1][i], p3[2][i] };
				xyz = gamut::Multiply(chad, xyz);
				for (size_t c = 0; c < 3; ++c) mhc::WriteFixed(profile, offset + 8 + c * 4, xyz[c]);
			}
			else
				for (size_t r = 0; r < 3; ++r)
					for (size_t c = 0; c < 3; ++c) mhc::WriteFixed(profile, offset + 8 + (r * 3 + c) * 4, chad[r][c]);
		}
		const auto imported = clamp::IccPrimaries(profile);
		Check(std::abs(imported.red.x - gamut::DISPLAY_P3.red.x) < 0.0001, "ICC adaptation changed the red primary");
		Check(std::abs(imported.green.y - gamut::DISPLAY_P3.green.y) < 0.0001, "ICC adaptation changed the green primary");
		Check(imported.white.x == gamut::SRGB.white.x, "Gamut import changed white balance");
		profile.resize(200);
		bool rejected = false;
		try { clamp::IccPrimaries(profile); } catch (const std::invalid_argument&) { rejected = true; }
		Check(rejected, "Truncated ICC profile accepted");
		std::cout << "sRGB reference, neutral, EDID and ICC checks passed\n";
		return 0;
	}
	catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

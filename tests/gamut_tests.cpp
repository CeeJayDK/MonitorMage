#include "gamut_math.h"
#include "mhc_profile.h"
#include "hdr_to_sdr.h"
#include <iostream>
#include <limits>

namespace
{
void Check(bool condition, const char* text)
{
	if (!condition)
		throw std::runtime_error(text);
}

void Near(const gamut::Vector& actual, const gamut::Vector& expected, double tolerance = 1e-10)
{
	for (size_t i = 0; i < 3; ++i)
		Check(std::abs(actual[i] - expected[i]) < tolerance, "Gamut matrix result differs from expected color");
}
}

int main()
{
	try
	{
		const auto srgb = gamut::RgbToXyz(gamut::SRGB);
		for (const auto target : { hdr_to_sdr::Target::Srgb, hdr_to_sdr::Target::DisplayP3, hdr_to_sdr::Target::AdobeRgb })
		{
			const auto wire = gamut::Inverse(gamut::RgbToXyz(gamut::BT2020));
			const auto panel = target == hdr_to_sdr::Target::Srgb ? gamut::SRGB :
			                   target == hdr_to_sdr::Target::DisplayP3 ? gamut::DISPLAY_P3 : clamp::ADOBE_RGB;
			const auto compensation = hdr_to_sdr::PanelMatrix(target);
			const auto combined = gamut::Multiply(wire, gamut::Multiply(compensation, gamut::RgbToXyz(panel)));
			for (size_t c = 0; c < 3; ++c)
				Near(combined[c], gamut::IDENTITY[c]);
		}
		for (auto encoding : { hdr_to_sdr::Encoding::Srgb, hdr_to_sdr::Encoding::Gamma22, hdr_to_sdr::Encoding::Gamma24, hdr_to_sdr::Encoding::AdobeRgb })
		{
			const auto channels = hdr_to_sdr::Curves(203, encoding);
			Check(channels[0] == channels[1] && channels[0] == channels[2], "Neutral axis tinted");
			const auto& curve = channels[0];
			Check(curve.size() == 4096 && curve.front() == 0 && curve.back() <= 1 &&
			      std::is_sorted(curve.begin(), curve.end()), "Invalid tone curve");
			long previous = -1;
			for (double nits : { 0., 1., 5., 20., 80., 160., 203., 300., 500., 700., 1000., 2000. })
			{
				const double at = color::NitsToPq(nits) * (curve.size() - 1);
				const auto index = static_cast<size_t>(at);
				const double value = curve[index] + (curve[index + 1] - curve[index]) * (at - index);
				const long quantized = std::lround(value * 255);
				Check(quantized > previous, "Two test patches merged in SDR");
				previous = quantized;
			}
		}
		const auto desaturate = gamut::DesaturationXyz(gamut::SRGB.white, 0.9);
		const auto white = gamut::ToXyz(gamut::SRGB.white);
		Near(gamut::Multiply(desaturate, white), white);
		const auto red_xyz = gamut::Multiply(srgb, gamut::Vector { 1.0, 0.0, 0.0 });
		const auto muted_red = gamut::Multiply(desaturate, red_xyz);
		Near(muted_red, { 0.1 * red_xyz[0] + 0.9 * white[0] * red_xyz[1],
			red_xyz[1], 0.1 * red_xyz[2] + 0.9 * white[2] * red_xyz[1] });
		Near(gamut::Multiply(gamut::Inverse(desaturate), muted_red), red_xyz);
		Near(srgb[0], { .4123907993, .3575843394, .1804807884 });
		for (const auto& space : { gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020 })
		{
			const auto matrix = gamut::RgbToXyz(space);
			Near(gamut::Multiply(matrix, gamut::Vector { 1.0, 1.0, 1.0 }), gamut::ToXyz(space.white));
			for (const auto& rgb : { gamut::Vector { .2, .5, .8 }, gamut::Vector { 1.0, 0.0, .3 } })
				Near(gamut::Multiply(gamut::Inverse(matrix), gamut::Multiply(matrix, rgb)), rgb);
		}
		for (double strength : { 0.0, .25, .5, 1.0 })
		{
			const auto xyz = gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, strength);
			const double safe_strength = strength * gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
			const auto wire = gamut::ExpansionToWire(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020, safe_strength);
			for (double level : { 0.0, .001, .1, .5, 1.0, 4.0 })
			{
				const gamut::Vector neutral { level, level, level };
				Near(gamut::Multiply(xyz, gamut::Multiply(srgb, neutral)), gamut::Multiply(srgb, neutral));
				Near(gamut::Multiply(wire, neutral), neutral);
			}
			for (int r = 0; r <= 10; ++r)
				for (int g = 0; g <= 10; ++g)
					for (int b = 0; b <= 10; ++b)
					{
						const gamut::Vector input { r / 10.0, g / 10.0, b / 10.0 };
						const auto encoded = gamut::Multiply(wire, input);
						for (double value : encoded)
							Check(value >= -1e-10 && value <= 1.0 + 1e-10, "Expansion exceeds BT.2020 signal gamut");
					}
		}
		const auto full = gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, 1.0);
		const double limit = gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
		Check(limit > .9 && limit < 1.0, "P3 red corner needs a conservative wire limit");
		const auto none = gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, 0.0);
		const auto p3 = gamut::RgbToXyz(gamut::DISPLAY_P3);
		for (size_t primary = 0; primary < 3; ++primary)
		{
			gamut::Vector input {};
			input[primary] = 1.0;
			Near(gamut::Multiply(full, gamut::Multiply(srgb, input)), gamut::Multiply(p3, input));
			Near(gamut::Multiply(none, input), input);
		}
		for (double strength : { -1.0, 1.1, std::numeric_limits<double>::quiet_NaN() })
		{
			bool rejected = false;
			try { gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, strength); }
			catch (const std::invalid_argument&) { rejected = true; }
			Check(rejected, "Invalid strength accepted");
		}
		// Profile serialization preserves every original tag and uses Microsoft's
		// published MHC2 offsets, with an identity LUT and explicit XYZ matrix.
		mhc::Bytes baseline(260, 0);
		mhc::Write32(baseline, 0, static_cast<std::uint32_t>(baseline.size()));
		mhc::Write32(baseline, 8, 0x04000000);
		mhc::Write32(baseline, 12, 0x6d6e7472);
		mhc::Write32(baseline, 16, 0x52474220);
		mhc::Write32(baseline, 20, 0x58595a20);
		mhc::Write32(baseline, 36, 0x61637370);
		mhc::Write32(baseline, 128, 4);
		const std::array<std::uint32_t, 4> signatures { 0x7258595a, 0x6758595a, 0x6258595a, 0x77747074 };
		for (size_t i = 0; i < signatures.size(); ++i)
		{
			mhc::Write32(baseline, 132 + i * 12, signatures[i]);
			mhc::Write32(baseline, 136 + i * 12, static_cast<std::uint32_t>(180 + i * 20));
			mhc::Write32(baseline, 140 + i * 12, 20);
			mhc::Write32(baseline, 180 + i * 20, 0x58595a20);
			mhc::WriteFixed(baseline, 192 + i * 20, .5);
		}
		const auto profile = mhc::Build(baseline, gamut::IDENTITY, .01, 1000.0, 200.0);
		const std::wstring name = L"MonitorMage - U28E590 DP [Virtual HDR] - HDR to SDR";
		for (const auto version : { 2, 4 })
		{
			auto source = baseline;
			source[8] = static_cast<std::uint8_t>(version);
			const auto tagged = mhc::ReadTags(mhc::Build(source, gamut::IDENTITY, .01, 1000., 200., nullptr, name));
			const auto desc = std::find_if(tagged.begin(), tagged.end(), [](const auto& t) { return t.signature == 0x64657363; });
			Check(desc != tagged.end(), "Missing profile description");
			Check(mhc::Read32(desc->data, 0) == (version == 2 ? 0x64657363u : 0x6d6c7563u), "Wrong ICC name type");
			for (size_t i = 0; i < name.size(); ++i)
				Check(desc->data.at(version == 2 ? 12 + i : 29 + i * 2) == name[i], "Wrong display label");
		}
		const auto original_tags = mhc::ReadTags(baseline), modified_tags = mhc::ReadTags(profile);
		for (const auto& original : original_tags)
		{
			const auto found = std::find_if(modified_tags.begin(), modified_tags.end(),
				[&](const mhc::Tag& tag) { return tag.signature == original.signature; });
			Check(found != modified_tags.end() && found->data == original.data, "Original ICC tag was changed");
		}
		const auto& tag = modified_tags.back();
		Check(tag.signature == mhc::MHC2 && tag.data.size() == 84 && mhc::Read32(tag.data, 8) == 0 &&
		      mhc::Read32(tag.data, 20) == 36, "MHC2 structure does not match the published format");
		Check(mhc::Read32(tag.data, 36) == 65536 && mhc::Read32(tag.data, 40) == 0 &&
		      mhc::Read32(tag.data, 52) == 0 && mhc::Read32(tag.data, 56) == 65536 &&
		      mhc::Read32(tag.data, 76) == 65536, "MHC2 matrix layout is incorrect");
		bool calibration_preserved = false;
		try { mhc::Build(profile, gamut::IDENTITY, .01, 1000.0, 200.0); }
		catch (const std::invalid_argument&) { calibration_preserved = true; }
		Check(calibration_preserved, "An existing MHC2 calibration was overwritten");
		const std::array<std::vector<double>, 3> curves { std::vector<double> { 0.0, 1.0 },
			std::vector<double> { 0.0, .9 }, std::vector<double> { .1, 1.0 } };
		const auto curved_tags = mhc::ReadTags(mhc::Build(baseline, gamut::IDENTITY, .01, 1000.0, 200.0, &curves));
		const auto& curved = curved_tags.back().data;
		Check(mhc::Read32(curved, 8) == 2, "MHC2 LUT count missing");
		for (size_t channel = 0; channel < 3; ++channel)
		{
			const size_t offset = mhc::Read32(curved, 24 + channel * 4);
			Check(offset == 84 + channel * 16 && mhc::Read32(curved, offset) == 0x73663332 &&
			      mhc::Read32(curved, offset + 4) == 0, "MHC2 LUT offset or signature is incorrect");
			for (size_t sample = 0; sample < 2; ++sample)
				Check(mhc::Read32(curved, offset + 8 + sample * 4) ==
				      static_cast<std::uint32_t>(std::lround(curves[channel][sample] * 65536.0)),
				      "MHC2 curve sample was not preserved");
		}
		std::cout << "Gamut matrices: standard primaries, neutral preservation, endpoint mapping and HDR signal bounds passed\n";
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}

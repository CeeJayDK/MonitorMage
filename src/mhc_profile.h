#pragma once
#include "gamut_math.h"
#include <cstdint>
#include <string>
#include <vector>

// Small, independent implementation of Microsoft's published MHC2 tag format.
// This only creates profile bytes. It cannot install or activate a profile.
namespace mhc
{
using Bytes = std::vector<std::uint8_t>;
inline constexpr std::uint32_t DESC = 0x64657363;
inline constexpr std::uint32_t MHC2 = 0x4d484332, LUMINANCE = 0x6c756d69;

inline std::uint32_t Read32(const Bytes& data, size_t at)
{
	if (at > data.size() || data.size() - at < 4)
		throw std::invalid_argument("Truncated ICC profile");
	return (static_cast<std::uint32_t>(data[at]) << 24) |
	       (static_cast<std::uint32_t>(data[at + 1]) << 16) |
	       (static_cast<std::uint32_t>(data[at + 2]) << 8) | data[at + 3];
}

inline void Write32(Bytes& data, size_t at, std::uint32_t value)
{
	if (at > data.size() || data.size() - at < 4)
		throw std::invalid_argument("ICC write exceeds buffer");
	for (size_t i = 0; i < 4; ++i)
		data[at + i] = static_cast<std::uint8_t>(value >> ((3 - i) * 8));
}

inline void WriteFixed(Bytes& data, size_t at, double value)
{
	if (!std::isfinite(value) || value < -32768.0 || value > 32767.0)
		throw std::invalid_argument("MHC2 value exceeds signed 16.16 range");
	Write32(data, at, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(value * 65536.0))));
}

struct Tag
{
	std::uint32_t signature;
	Bytes data;
};

inline std::vector<Tag> ReadTags(const Bytes& profile)
{
	if (profile.size() < 132 || profile.size() > 16 * 1024 * 1024 || Read32(profile, 0) != profile.size() ||
	    (profile[8] != 2 && profile[8] != 4) ||
	    Read32(profile, 36) != 0x61637370 || Read32(profile, 12) != 0x6d6e7472 ||
	    Read32(profile, 16) != 0x52474220 || Read32(profile, 20) != 0x58595a20)
		throw std::invalid_argument("An RGB/XYZ display ICC profile is required");
	const size_t count = Read32(profile, 128);
	if (count > (profile.size() - 132) / 12)
		throw std::invalid_argument("Invalid ICC tag table");
	std::vector<Tag> tags;
	for (size_t i = 0; i < count; ++i)
	{
		const size_t entry = 132 + i * 12;
		const auto signature = Read32(profile, entry);
		const size_t offset = Read32(profile, entry + 4), length = Read32(profile, entry + 8);
		if (offset < 132 + count * 12 || offset > profile.size() || length > profile.size() - offset)
			throw std::invalid_argument("Invalid ICC tag bounds");
		for (const auto& tag : tags)
			if (tag.signature == signature)
				throw std::invalid_argument("Duplicate ICC tag");
		tags.push_back({ signature, Bytes(profile.begin() + offset, profile.begin() + offset + length) });
	}
	return tags;
}

// ICC v2 uses textDescriptionType, v4 uses multiLocalizedUnicodeType.
inline Bytes ProfileDescription(const std::wstring& name, bool modern)
{
	if (modern)
	{
		Bytes text(28 + name.size() * 2, 0);
		Write32(text, 0, 0x6d6c7563); // mluc
		Write32(text, 8, 1);
		Write32(text, 12, 12);
		Write32(text, 16, 0x656e5553); // en-US
		Write32(text, 20, static_cast<std::uint32_t>(2 * name.size()));
		Write32(text, 24, 28);
		for (size_t i = 0; i < name.size(); ++i)
		{
			text[28 + 2 * i] = static_cast<std::uint8_t>(name[i] >> 8);
			text[29 + 2 * i] = static_cast<std::uint8_t>(name[i]);
		}
		return text;
	}
	// Include the ASCII terminator and empty Unicode and ScriptCode fields.
	Bytes text(12 + name.size() + 1 + 8 + 70, 0);
	Write32(text, 0, 0x64657363);
	Write32(text, 8, static_cast<std::uint32_t>(name.size() + 1));
	for (size_t i = 0; i < name.size(); ++i)
		text[12 + i] = name[i] >= 32 && name[i] < 127 ? static_cast<std::uint8_t>(name[i]) : '?';
	return text;
}

inline Bytes Build(const Bytes& baseline, const gamut::Matrix& matrix,
	               double min_nits, double peak_nits, double full_frame_nits,
	               const std::array<std::vector<double>, 3>* curves = nullptr,
	               const std::wstring& description = {})
{
	if (!std::isfinite(min_nits) || !std::isfinite(peak_nits) || !std::isfinite(full_frame_nits) ||
	    min_nits < 0.0 || peak_nits <= min_nits || full_frame_nits <= min_nits || full_frame_nits > peak_nits)
		throw std::invalid_argument("Invalid display luminance metadata");
	auto tags = ReadTags(baseline);
	bool has_luminance = false;
	for (const auto& tag : tags)
	{
		if (tag.signature == MHC2)
			throw std::invalid_argument("This prototype does not replace an existing MHC2 calibration");
		has_luminance = has_luminance || tag.signature == LUMINANCE;
	}
	for (auto required : { 0x7258595au, 0x6758595au, 0x6258595au, 0x77747074u })
		if (std::none_of(tags.begin(), tags.end(), [&](const Tag& tag) { return tag.signature == required; }))
			throw std::invalid_argument("The baseline ICC profile lacks display primaries or white point");
	if (!has_luminance)
	{
		Bytes luminance(20, 0);
		Write32(luminance, 0, 0x58595a20);
		WriteFixed(luminance, 12, full_frame_nits);
		tags.push_back({ LUMINANCE, std::move(luminance) });
	}
	size_t entries = 0;
	if (curves)
	{
		entries = (*curves)[0].size();
		if (entries < 2 || entries > 4096)
			throw std::invalid_argument("MHC2 curves need 2 to 4096 entries");
		for (const auto& channel : *curves)
		{
			if (channel.size() != entries)
				throw std::invalid_argument("MHC2 channel sizes differ");
			for (double value : channel)
				if (!std::isfinite(value) || value < 0.0 || value > 1.0)
					throw std::invalid_argument("MHC2 curve values must be normalized");
		}
	}
	const size_t curve_bytes = entries ? 8 + entries * 4 : 0;
	Bytes transform(84 + curve_bytes * 3, 0);
	Write32(transform, 0, MHC2);
	Write32(transform, 8, static_cast<std::uint32_t>(entries));
	WriteFixed(transform, 12, min_nits);
	WriteFixed(transform, 16, peak_nits);
	Write32(transform, 20, 36);
	// A missing curve means identity. Keep the 3x4 matrix's ignored fourth
	// column zero and preserve the original ICC tags.
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			WriteFixed(transform, 36 + (row * 4 + column) * 4, matrix[row][column]);
	if (curves)
		for (size_t channel = 0; channel < 3; ++channel)
		{
			const size_t offset = 84 + channel * curve_bytes;
			Write32(transform, 24 + channel * 4, static_cast<std::uint32_t>(offset));
			Write32(transform, offset, 0x73663332); // sf32, followed by reserved zero.
			for (size_t sample = 0; sample < entries; ++sample)
				WriteFixed(transform, offset + 8 + sample * 4, (*curves)[channel][sample]);
		}
	if (!description.empty())
	{
		auto at = std::find_if(tags.begin(), tags.end(), [](const Tag& tag) { return tag.signature == DESC; });
		auto text = ProfileDescription(description, baseline[8] == 4);
		if (at == tags.end()) tags.push_back({ DESC, std::move(text) });
		else at->data = std::move(text);
	}
	tags.push_back({ MHC2, std::move(transform) });
	Bytes profile(baseline.begin(), baseline.begin() + 128);
	// The optional ICC v4 profile ID no longer describes the modified bytes.
	std::fill(profile.begin() + 84, profile.begin() + 100, std::uint8_t { 0 });
	profile.resize(132 + tags.size() * 12, 0);
	Write32(profile, 128, static_cast<std::uint32_t>(tags.size()));
	for (size_t i = 0; i < tags.size(); ++i)
	{
		while (profile.size() % 4)
			profile.push_back(0);
		const size_t entry = 132 + i * 12;
		Write32(profile, entry, tags[i].signature);
		Write32(profile, entry + 4, static_cast<std::uint32_t>(profile.size()));
		Write32(profile, entry + 8, static_cast<std::uint32_t>(tags[i].data.size()));
		profile.insert(profile.end(), tags[i].data.begin(), tags[i].data.end());
	}
	Write32(profile, 0, static_cast<std::uint32_t>(profile.size()));
	return profile;
}
}

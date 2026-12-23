#pragma once
#include "virtual_hdr.h"
#include <windows.h>
#include <bcrypt.h>
#include <string>

namespace virtual_hdr
{
inline constexpr auto BACKUP = L"MonitorMageVirtualHDR";
inline std::wstring Hash(const void* data, size_t length)
{
	BCRYPT_ALG_HANDLE alg {};
	if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
		throw std::runtime_error("Cannot check the display signature.");
	unsigned char digest[32] {};
	const auto status = BCryptHash(alg, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)),
	                               static_cast<ULONG>(length), digest, sizeof(digest));
	BCryptCloseAlgorithmProvider(alg, 0);
	if (status < 0) throw std::runtime_error("Cannot read the display signature.");
	constexpr auto digits = L"0123456789abcdef";
	std::wstring result;
	for (auto b : digest)
	{
		result += digits[b >> 4];
		result += digits[b & 15];
	}
	return result;
}

struct Key
{
	HKEY value = nullptr;
	~Key() { if (value) RegCloseKey(value); }
};
inline void Check(LSTATUS status)
{
	if (status != ERROR_SUCCESS)
		throw std::runtime_error("Windows could not access the monitor settings (error " + std::to_string(status) + ").");
}

inline bool Read(HKEY key, const wchar_t* name, BYTE* bytes, DWORD size)
{
	DWORD count = size;
	const auto result = RegGetValueW(key, nullptr, name, RRF_RT_REG_BINARY, nullptr, bytes, &count);
	if (result == ERROR_FILE_NOT_FOUND) return false;
	Check(result);
	if (count != size) throw std::runtime_error("Unexpected monitor settings. No changes made.");
	return true;
}

inline bool CheckBase(HKEY device, const Edid& data)
{
	Edid base {};
	DWORD size = sizeof(base);
	Check(RegGetValueW(device, nullptr, L"EDID", RRF_RT_REG_BINARY, nullptr, base.data(), &size));
	return size >= 128 && std::equal(base.begin(), base.begin() + 128, data.begin());
}

inline bool Existing(HKEY key, Edid& current)
{
	DWORD children = 0, values = 0;
	Check(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &children, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr));
	return !children && values == 2 && Read(key, L"0", current.data(), 128) && Read(key, L"1", current.data() + 128, 128);
}

// The one pre-companion test has no ownership record. Match its full SHA-256,
// never just the model number or the presence of HDR metadata.
inline bool IsTrial(const Edid& data)
{
	return Hash(data.data(), data.size()) == L"de51367a5485f6e4a889821019559a21783325e2609140601be11cacc932d244";
}

// HDR metadata alone is also present in custom timings for native HDR TVs.
// Only label an override we can verify against Setup or the original trial.
inline bool Recognized(HKEY device)
{
	Key overrides;
	if (RegOpenKeyExW(device, L"EDID_OVERRIDE", 0, KEY_QUERY_VALUE, &overrides.value) != ERROR_SUCCESS)
		return false;
	try
	{
		Edid current {}, original {};
		if (!Existing(overrides.value, current) || !CheckBase(device, current)) return false;
		if (Read(device, BACKUP, original.data(), 256)) return Prepare(original) == current;
		return IsTrial(current);
	}
	catch (const std::runtime_error&)
	{
		return false;
	}
}
}

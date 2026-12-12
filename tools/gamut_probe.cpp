// Read-only feasibility report. This executable has no profile installation,
// profile association, driver-write, gamma-ramp-write or display-mode code.
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <icm.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#include <cstdint>
#include "gamut_math.h"
#include "mhc_profile.h"
#include "hdr_to_sdr.h"

namespace
{
using Microsoft::WRL::ComPtr;

void Check(HRESULT result)
{
	if (FAILED(result))
		throw std::runtime_error("Display query failed: " + std::to_string(result));
}

std::uint32_t Read32(const std::vector<unsigned char>& data, size_t offset)
{
	if (offset > data.size() || data.size() - offset < 4)
		throw std::runtime_error("Truncated ICC data");
	return (static_cast<std::uint32_t>(data[offset]) << 24) |
	       (static_cast<std::uint32_t>(data[offset + 1]) << 16) |
	       (static_cast<std::uint32_t>(data[offset + 2]) << 8) | data[offset + 3];
}

void InspectProfile(const std::wstring& name, HMODULE module)
{
	std::filesystem::path path(name);
	if (!path.is_absolute())
	{
		wchar_t directory[32768] {};
		DWORD count = static_cast<DWORD>(std::size(directory));
		using GetDirectory = BOOL(WINAPI*)(PCWSTR, PWSTR, PDWORD);
		const auto get_directory = reinterpret_cast<GetDirectory>(GetProcAddress(module, "GetColorDirectoryW"));
		if (!get_directory || !get_directory(nullptr, directory, &count))
			return;
		path = std::filesystem::path(directory) / path;
	}
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file)
	{
		std::wcout << L"  Profile could not be read\n";
		return;
	}
	const auto length = file.tellg();
	if (length < 132 || length > 16 * 1024 * 1024)
		throw std::runtime_error("Invalid ICC profile size");
	std::vector<unsigned char> bytes(static_cast<size_t>(length));
	file.seekg(0);
	file.read(reinterpret_cast<char*>(bytes.data()), length);
	if (!file)
		throw std::runtime_error("ICC profile read failed");
	const auto tags = Read32(bytes, 128);
	if (tags > (bytes.size() - 132) / 12)
		throw std::runtime_error("Invalid ICC tag table");
	bool found = false;
	for (size_t i = 0; i < tags; ++i)
	{
		const size_t at = 132 + i * 12;
		if (Read32(bytes, at) != 0x4d484332)
			continue;
		found = true;
		const size_t offset = Read32(bytes, at + 4), size = Read32(bytes, at + 8);
		if (offset > bytes.size() || size > bytes.size() - offset || size < 36)
			throw std::runtime_error("Invalid MHC2 tag bounds");
		std::wcout << L"  MHC2 present: LUT entries=" << Read32(bytes, offset + 8) << L"\n";
		const size_t matrix_offset = Read32(bytes, offset + 20);
		if (matrix_offset == 0)
			std::wcout << L"  MHC2 matrix: identity (implicit)\n";
		else
		{
			if (matrix_offset > size || size - matrix_offset < 48)
				throw std::runtime_error("Invalid MHC2 matrix bounds");
			std::wcout << L"  MHC2 XYZ matrix (column 4 ignored):\n";
			for (size_t row = 0; row < 3; ++row)
			{
				for (size_t column = 0; column < 4; ++column)
				{
					const auto raw = Read32(bytes, offset + matrix_offset + (row * 4 + column) * 4);
					const double value = static_cast<std::int32_t>(raw) / 65536.0;
					std::wcout << L" " << value;
				}
				std::wcout << L"\n";
			}
		}
	}
	if (!found)
		std::wcout << L"  MHC2 absent\n";
}

void ProfilesForOutput(const wchar_t* name)
{
	UINT path_count = 0, mode_count = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
		return;
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
	if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
		return;
	struct Module
	{
		HMODULE handle = LoadLibraryExW(L"mscms.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		~Module() { if (handle) FreeLibrary(handle); }
	} module;
	using Query = HRESULT(WINAPI*)(WCS_PROFILE_MANAGEMENT_SCOPE, LUID, UINT32,
	                               COLORPROFILETYPE, COLORPROFILESUBTYPE, LPWSTR*);
	const auto query = module.handle ? reinterpret_cast<Query>(GetProcAddress(module.handle, "ColorProfileGetDisplayDefault")) : nullptr;
	if (!query)
		return;
	for (UINT i = 0; i < path_count; ++i)
	{
		DISPLAYCONFIG_SOURCE_DEVICE_NAME source {};
		source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
		source.header.size = sizeof(source);
		source.header.adapterId = paths[i].sourceInfo.adapterId;
		source.header.id = paths[i].sourceInfo.id;
		if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, name))
			continue;
		for (auto subtype : { CPST_STANDARD_DISPLAY_COLOR_MODE, CPST_EXTENDED_DISPLAY_COLOR_MODE })
		{
			LPWSTR profile = nullptr;
			const auto status = query(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, source.header.adapterId,
			                          source.header.id, CPT_ICC, subtype, &profile);
			if (SUCCEEDED(status) && profile)
			{
				const std::wstring filename(profile);
				LocalFree(profile);
				std::wcout << (subtype == CPST_STANDARD_DISPLAY_COLOR_MODE ? L"Standard" : L"Advanced Color")
				           << L" profile: " << filename << L"\n";
				InspectProfile(filename, module.handle);
			}
			else
			{
				if (profile) LocalFree(profile);
				std::wcout << L"Profile association query: 0x" << std::hex << status << std::dec << L"\n";
			}
		}
		break;
	}
}
}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		const bool tone_map = argc == 9 && std::wstring(argv[1]) == L"--prepare-hdr-to-sdr";
		if (tone_map || ((argc == 4 || argc == 5) && std::wstring(argv[1]) == L"--prepare-profiles"))
		{
			const std::filesystem::path baseline_path(argv[2]), folder(argv[3]);
			std::ifstream input(baseline_path, std::ios::binary | std::ios::ate);
			if (!input || input.tellg() < 132 || input.tellg() > 16 * 1024 * 1024)
				throw std::runtime_error("The baseline profile could not be read");
			mhc::Bytes baseline(static_cast<size_t>(input.tellg()));
			input.seekg(0);
			input.read(reinterpret_cast<char*>(baseline.data()), static_cast<std::streamsize>(baseline.size()));
			if (!input)
				throw std::runtime_error("Baseline profile read failed");
			std::filesystem::create_directories(folder);
			std::array<std::vector<double>, 3> curves;
			double minimum = .01, peak = 1499, full_frame = 799;
			auto panel = gamut::SRGB;
			if (tone_map)
			{
				const auto number = [](const std::wstring& text)
				{
					size_t end = 0;
					const double value = std::stod(text, &end);
					if (end != text.size() || !std::isfinite(value))
						throw std::invalid_argument("Expected a finite luminance value");
					return value;
				};
				const double white = number(argv[4]);
				minimum = number(argv[5]);
				peak = number(argv[6]);
				full_frame = number(argv[7]);
				if (std::wstring(argv[8]) == L"p3")
					panel = gamut::DISPLAY_P3;
				else if (std::wstring(argv[8]) != L"srgb")
					throw std::invalid_argument("Expected srgb or p3 for the panel");
				curves = hdr_to_sdr::Curves(white, hdr_to_sdr::Encoding::Srgb);
				for (double nits : { 0., 1., 5., 20., 80., 160., 203., 300., 500., 700., 1000., 2000. })
					std::wcout << nits << L" nits -> SDR "
					           << std::lround(255 * hdr_to_sdr::MapPq(color::NitsToPq(nits), white,
					                                                    hdr_to_sdr::Encoding::Srgb)) << L"/255\n";
			}
			if (argc == 5)
			{
				std::ifstream ramp_file(std::filesystem::path(argv[4]), std::ios::binary);
				std::array<unsigned char, 1536> ramp {};
				ramp_file.read(reinterpret_cast<char*>(ramp.data()), static_cast<std::streamsize>(ramp.size()));
				if (!ramp_file || ramp_file.peek() != std::char_traits<char>::eof())
					throw std::runtime_error("A captured Windows gamma ramp must contain exactly 1536 bytes");
				for (size_t channel = 0; channel < 3; ++channel)
					for (size_t sample = 0; sample < 256; ++sample)
					{
						const size_t at = (channel * 256 + sample) * 2;
						curves[channel].push_back((ramp[at] + static_cast<unsigned>(ramp[at + 1]) * 256) / 65535.0);
					}
			}
			const double limit = gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
			// The current LG report supplies these metadata values. They are
			// retained for a controlled experiment, not claimed as measurements.
			const std::array<std::wstring, 4> names {
				L"MonitorMage-Gamut-Identity", L"MonitorMage-Gamut-P3-50",
				L"MonitorMage-Gamut-Desaturate-90", L"MonitorMage-Gamut-P3-100" };
			for (int stage = 0; stage < (tone_map ? 2 : 4); ++stage)
			{
				const double strength = stage == 3 ? limit : stage * 0.5 * limit;
				const auto matrix = tone_map ? (stage ? hdr_to_sdr::PanelCompensation(panel) : gamut::IDENTITY)
				    : stage == 2
					? gamut::DesaturationXyz(gamut::SRGB.white, 0.9)
					: gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, strength);
				// For the SDR experiment, compare curves alone with curves plus
				// primary compensation. Both profiles have identical metadata.
				const auto bytes = mhc::Build(baseline, matrix, minimum, peak, full_frame,
				                              tone_map || argc == 5 ? &curves : nullptr);
				const std::wstring suffix = argc == 5 ? L"-WithGamma.icc" : L".icc";
				const auto file = folder / (tone_map ? (stage ? L"SDR-Panel.icc" : L"SDR-Curves.icc") : names[stage] + suffix);
				if (std::filesystem::exists(file))
					throw std::runtime_error("An output profile already exists; choose a new folder");
				std::ofstream output(file, std::ios::binary);
				output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
				output.close();
				if (!output)
					throw std::runtime_error("The prepared profile could not be written");
				PROFILE description {};
				description.dwType = PROFILE_FILENAME;
				description.pProfileData = const_cast<wchar_t*>(file.c_str());
				description.cbDataSize = static_cast<DWORD>((file.wstring().size() + 1) * sizeof(wchar_t));
				struct Profile
				{
					HPROFILE handle;
					~Profile() { if (handle) CloseColorProfile(handle); }
				} profile { OpenColorProfileW(&description, PROFILE_READ, FILE_SHARE_READ, OPEN_EXISTING) };
				if (!profile.handle)
					throw std::runtime_error("Windows could not open the prepared ICC profile");
				std::wcout << L"Prepared, not installed: " << file.wstring() << L"\n";
			}
			return 0;
		}
		if (argc != 1)
			throw std::invalid_argument("Usage: MonitorMageGamutProbe [--prepare-profiles baseline.icc output-folder [ramp.bin]] "
				"or --prepare-hdr-to-sdr baseline.icc folder white min peak full-frame srgb|p3");
		std::wcout << std::fixed << std::setprecision(6);
		std::wcout << L"MonitorMage gamut feasibility - read-only\n\n";
		ComPtr<IDXGIFactory1> factory;
		Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
		for (UINT a = 0;; ++a)
		{
			ComPtr<IDXGIAdapter1> adapter;
			const auto adapter_result = factory->EnumAdapters1(a, &adapter);
			if (adapter_result == DXGI_ERROR_NOT_FOUND) break;
			Check(adapter_result);
			for (UINT o = 0;; ++o)
			{
				ComPtr<IDXGIOutput> output;
				const auto output_result = adapter->EnumOutputs(o, &output);
				if (output_result == DXGI_ERROR_NOT_FOUND) break;
				Check(output_result);
				ComPtr<IDXGIOutput6> modern;
				if (FAILED(output.As(&modern))) continue;
				DXGI_OUTPUT_DESC1 desc {};
				Check(modern->GetDesc1(&desc));
				if (!desc.AttachedToDesktop) continue;
				std::wcout << L"Output " << desc.DeviceName << L"\nColor space enum=" << desc.ColorSpace
				           << L", bits/channel=" << desc.BitsPerColor << L"\n";
				std::wcout << L"Driver-reported primaries (not measurements):\n"
				           << L"  Red " << desc.RedPrimary[0] << L", " << desc.RedPrimary[1]
				           << L"\n  Green " << desc.GreenPrimary[0] << L", " << desc.GreenPrimary[1]
				           << L"\n  Blue " << desc.BluePrimary[0] << L", " << desc.BluePrimary[1]
				           << L"\n  White " << desc.WhitePoint[0] << L", " << desc.WhitePoint[1] << L"\n";
				std::wcout << L"Reported luminance: min=" << desc.MinLuminance << L", peak=" << desc.MaxLuminance
				           << L", full-frame=" << desc.MaxFullFrameLuminance << L" nits\n";
				ProfilesForOutput(desc.DeviceName);
			}
		}
		const double limit = gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
		std::wcout << L"\nMaximum matrix strength before BT.2020 signal clipping: " << limit << L"\n";
		std::wcout << L"Proposed first test: 50% of the safe sRGB-to-P3 range, MHC2 XYZ matrix:\n";
		for (const auto& row : gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, limit * .5))
			std::wcout << row[0] << L" " << row[1] << L" " << row[2] << L"\n";
		std::wcout << L"\nNo display colors, ramps, profiles or associations changed.\n"
		           << L"This report does not prove MHC2 hardware activation or physical gamut coverage.\n";
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}

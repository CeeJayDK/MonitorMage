#include "mhc_backend.h"
#include "gamut_math.h"
#include "live_lut.h"
#include <icm.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <stdexcept>
#include <set>

namespace mhc
{
namespace
{
COLORPROFILESUBTYPE ProfileType(const Recovery& state)
{
	return state.sdr ? CPST_STANDARD_DISPLAY_COLOR_MODE : CPST_EXTENDED_DISPLAY_COLOR_MODE;
}

void Check(HRESULT result)
{
	if (FAILED(result))
		throw std::runtime_error("Windows could not apply the color correction");
}

// Resolve optional exports only when this experimental effect is used.
struct Api
{
	struct Module
	{
		HMODULE handle = nullptr;
		~Module() { if (handle) FreeLibrary(handle); }
	} module;
	template<class T> T Load(const char* name)
	{
		const auto function = module.handle ? GetProcAddress(module.handle, name) : nullptr;
		if (!function)
			throw std::runtime_error("This color correction is not available on this Windows installation");
		return reinterpret_cast<T>(function);
	}
	using Scope = HRESULT(WINAPI*)(LUID, UINT32, WCS_PROFILE_MANAGEMENT_SCOPE*);
	using Default = HRESULT(WINAPI*)(WCS_PROFILE_MANAGEMENT_SCOPE, LUID, UINT32, COLORPROFILETYPE, COLORPROFILESUBTYPE, LPWSTR*);
	using Associate = HRESULT(WINAPI*)(WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR, LUID, UINT32, BOOL, BOOL);
	using Remove = HRESULT(WINAPI*)(WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR, LUID, UINT32, BOOL);
	using Select = HRESULT(WINAPI*)(WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR, COLORPROFILETYPE, COLORPROFILESUBTYPE, LUID, UINT32);
	Scope scope = nullptr;
	Default query = nullptr;
	Associate associate = nullptr;
	Remove remove = nullptr;
	Select select = nullptr;
	decltype(&WcsSetUsePerUserProfiles) use_user = nullptr;
	decltype(&InstallColorProfileW) install = nullptr;
	decltype(&UninstallColorProfileW) uninstall = nullptr;
	decltype(&GetColorDirectoryW) directory = nullptr;
	explicit Api(bool native = true)
	{
		if (!native) return;
		module.handle = LoadLibraryExW(L"mscms.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		scope = Load<Scope>("ColorProfileGetDisplayUserScope");
		query = Load<Default>("ColorProfileGetDisplayDefault");
		associate = Load<Associate>("ColorProfileAddDisplayAssociation");
		remove = Load<Remove>("ColorProfileRemoveDisplayAssociation");
		select = Load<Select>("ColorProfileSetDisplayDefaultAssociation");
		use_user = Load<decltype(use_user)>("WcsSetUsePerUserProfiles");
		install = Load<decltype(install)>("InstallColorProfileW");
		uninstall = Load<decltype(uninstall)>("UninstallColorProfileW");
		directory = Load<decltype(directory)>("GetColorDirectoryW");
	}
};

std::wstring DefaultProfile(Api& api, const Recovery& state, DWORD scope, COLORPROFILESUBTYPE type)
{
	LPWSTR name = nullptr;
	const auto status = api.query(static_cast<WCS_PROFILE_MANAGEMENT_SCOPE>(scope), state.adapter, state.source, CPT_ICC, type, &name);
	const std::wstring result = name ? name : L"";
	if (name) LocalFree(name);
	if (status != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) Check(status);
	return result;
}

bool Owned(const Recovery& state, const std::wstring& name)
{
	return std::any_of(std::begin(state.names), std::end(state.names),
		[&](const auto& candidate) { return name == candidate; });
}

bool SourceStillMatches(const Recovery& state)
{
	UINT32 path_count = 0, mode_count = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count)) return false;
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
	if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr)) return false;
	unsigned found = 0;
	for (UINT32 i = 0; i < path_count; ++i)
	{
		const auto& path = paths[i];
		if (path.sourceInfo.adapterId.LowPart != state.adapter.LowPart ||
			path.sourceInfo.adapterId.HighPart != state.adapter.HighPart || path.sourceInfo.id != state.source) continue;
		DISPLAYCONFIG_TARGET_DEVICE_NAME target {};
		target.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id };
		if (DisplayConfigGetDeviceInfo(&target.header) || _wcsicmp(target.monitorDevicePath, state.monitor) != 0) return false;
		++found;
	}
	return found == 1;
}

void SelectProfile(Api& api, const Recovery& state, const wchar_t* name)
{
	Check(api.associate(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, name, state.adapter, state.source, TRUE, !state.sdr));
	Check(api.select(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, name, CPT_ICC, ProfileType(state), state.adapter, state.source));
	if (DefaultProfile(api, state, 1, ProfileType(state)) != name)
		throw std::runtime_error("Windows did not confirm the color correction");
}

void Install(Api& api, const Recovery& state, const Prepared& data, int slot,
	const gamut::Matrix& matrix, const live::Ramp& ramp)
{
	std::array<std::vector<double>, 3> curves;
	for (size_t c = 0; c < 3; ++c)
		for (auto value : ramp[c]) curves[c].push_back(value / 65535.0);
	const auto bytes = Build(data.baseline, matrix, data.minimum, data.peak, data.full_frame, &curves);
	const auto file = std::filesystem::path(state.folder) / state.names[slot];
	std::ofstream output(file, std::ios::binary | std::ios::trunc);
	output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	output.close();
	if (!output || !api.install(nullptr, file.c_str()))
		throw std::runtime_error("Windows could not install the temporary gamut profile");
	std::error_code ignored;
	std::filesystem::remove(file, ignored);
}
}

Prepared Prepare(const std::wstring& display, Recovery& state, const clamp::Config* clamp)
{
	state.current_slot = -1;
	state.sdr = clamp != nullptr;
	Api api;
	UINT32 path_count = 0, mode_count = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count))
		throw std::runtime_error("The display configuration is changing; try again");
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
	if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr))
		throw std::runtime_error("The display configuration is changing; try again");
	unsigned found = 0;
	for (UINT32 i = 0; i < path_count; ++i)
	{
		const auto& path = paths[i];
		DISPLAYCONFIG_SOURCE_DEVICE_NAME source {};
		source.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), path.sourceInfo.adapterId, path.sourceInfo.id };
		if (DisplayConfigGetDeviceInfo(&source.header) || display != source.viewGdiDeviceName) continue;
		++found;
		state.adapter = path.sourceInfo.adapterId;
		state.source = path.sourceInfo.id;
		DISPLAYCONFIG_TARGET_DEVICE_NAME target {};
		target.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id };
		if (DisplayConfigGetDeviceInfo(&target.header)) throw std::runtime_error("Cannot identify the HDR display");
		if (state.sdr)
		{
			struct AdvancedColor
			{
				DISPLAYCONFIG_DEVICE_INFO_HEADER header;
				UINT32 flags = 0, encoding = 0, bits = 0, mode = 0;
			} info;
			info.header = { static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15), sizeof(info), path.targetInfo.adapterId, path.targetInfo.id };
			if (DisplayConfigGetDeviceInfo(&info.header) == ERROR_SUCCESS && info.mode != 0)
				throw std::runtime_error("sRGB clamping is paused while Windows manages this display's colors.");
		}
		wcscpy_s(state.monitor, target.monitorDevicePath);
	}
	if (found != 1) throw std::runtime_error("This color correction needs a single display or Extend mode.");
	std::wstring monitor(state.monitor);
	const auto first = monitor.find(L'#'), second = monitor.find(L'#', first + 1), third = monitor.find(L'#', second + 1);
	if (first == std::wstring::npos || second == std::wstring::npos || third == std::wstring::npos)
		throw std::runtime_error("Cannot identify the display's color settings");
	const auto key = L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\" + monitor.substr(first + 1, second - first - 1) +
		L"\\" + monitor.substr(second + 1, third - second - 1);
	DWORD size = sizeof(state.driver);
	if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"Driver", RRF_RT_REG_SZ, nullptr, state.driver, &size))
		throw std::runtime_error("Cannot read the display's color settings");
	WCS_PROFILE_MANAGEMENT_SCOPE scope {};
	Check(api.scope(state.adapter, state.source, &scope));
	state.original_scope = scope;
	if (!state.sdr && !DefaultProfile(api, state, scope, ProfileType(state)).empty())
		throw std::runtime_error("Gamut expansion is paused to preserve your existing HDR calibration profile");
	wcscpy_s(state.previous_user, DefaultProfile(api, state, 1, ProfileType(state)).c_str());
	if (!state.sdr && state.previous_user[0])
		throw std::runtime_error("Gamut expansion is paused to preserve your existing HDR calibration profile");
	auto baseline_name = DefaultProfile(api, state, scope, CPST_STANDARD_DISPLAY_COLOR_MODE);
	if (state.sdr) baseline_name = L"sRGB Color Space Profile.icm";
	if (baseline_name.empty()) throw std::runtime_error("Experimental gamut expansion needs a display color profile");
	wchar_t directory[MAX_PATH] {};
	size = sizeof(directory);
	if (!api.directory(nullptr, directory, &size)) throw std::runtime_error("Cannot locate Windows color profiles");
	if (state.sdr)
	{
		const auto existing = DefaultProfile(api, state, scope, CPST_STANDARD_DISPLAY_COLOR_MODE);
		if (!existing.empty())
		{
			std::ifstream original(std::filesystem::path(directory) / std::filesystem::path(existing).filename(), std::ios::binary | std::ios::ate);
			if (!original || original.tellg() < 132 || original.tellg() > 16 * 1024 * 1024)
				throw std::runtime_error("Your current display profile could not be checked. Its settings have been kept.");
			Bytes bytes(static_cast<size_t>(original.tellg()));
			original.seekg(0);
			original.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			if (!original) throw std::runtime_error("Your current display profile could not be checked.");
			for (const auto& tag : ReadTags(bytes))
				if (tag.signature == MHC2)
					throw std::runtime_error("Another hardware color profile is active. Disable its correction before using the sRGB clamp.");
		}
	}
	const auto baseline_file = std::filesystem::path(directory) / std::filesystem::path(baseline_name).filename();
	Prepared data;
	std::ifstream input(baseline_file, std::ios::binary | std::ios::ate);
	if (!input || input.tellg() < 132 || input.tellg() > 16 * 1024 * 1024)
		throw std::runtime_error("The display color profile could not be read");
	data.baseline.resize(static_cast<size_t>(input.tellg()));
	input.seekg(0);
	input.read(reinterpret_cast<char*>(data.baseline.data()), static_cast<std::streamsize>(data.baseline.size()));
	if (!input) throw std::runtime_error("The display color profile could not be read");
	if (clamp)
	{
		gamut::Primaries panel = gamut::SRGB;
		if (clamp->Mode == 0)
		{
			DWORD bytes = 0;
			const auto parameters = key + L"\\Device Parameters";
			if (RegGetValueW(HKEY_LOCAL_MACHINE, parameters.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, nullptr, &bytes) || bytes > 32768)
				throw std::runtime_error("Cannot read the display's gamut. Choose it manually or use an ICC profile.");
			std::vector<unsigned char> edid(bytes);
			if (RegGetValueW(HKEY_LOCAL_MACHINE, parameters.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, edid.data(), &bytes))
				throw std::runtime_error("Cannot read the display's gamut.");
			// Respect a base-block EDID override, for example from monitor software.
			std::array<unsigned char, 128> override_block {};
			DWORD override_bytes = static_cast<DWORD>(override_block.size());
			const auto overrides = parameters + L"\\EDID_OVERRIDE";
			if (RegGetValueW(HKEY_LOCAL_MACHINE, overrides.c_str(), L"0", RRF_RT_REG_BINARY, nullptr,
			                 override_block.data(), &override_bytes) == ERROR_SUCCESS && override_bytes == 128)
				edid.assign(override_block.begin(), override_block.end());
			panel = clamp::EdidPrimaries(edid);
		}
		else if (clamp->Mode == 1) panel = gamut::DISPLAY_P3;
		else if (clamp->Mode == 2) panel = clamp::ADOBE_RGB;
		else if (clamp->Mode == 4) panel = clamp->Imported;
		data.clamp_matrix = clamp::SdrMatrix(panel);
		data.minimum = 0.0;
		data.peak = data.full_frame = 300.0; // SDR metadata only; no brightness adjustment.
	}
	Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
	Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
	for (UINT a = 0;; ++a)
	{
		Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
		if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;
		if (!adapter) break;
		for (UINT o = 0;; ++o)
		{
			Microsoft::WRL::ComPtr<IDXGIOutput> output;
			if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;
			if (!output) break;
			Microsoft::WRL::ComPtr<IDXGIOutput6> modern;
			if (FAILED(output.As(&modern))) continue;
			DXGI_OUTPUT_DESC1 desc {};
			Check(modern->GetDesc1(&desc));
			if (display != desc.DeviceName) continue;
			if (state.sdr && desc.ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
				throw std::runtime_error("Use ordinary SDR output for the sRGB clamp. This color mode is not yet supported.");
			if (!state.sdr && desc.ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
				throw std::runtime_error("Gamut expansion is available when Windows HDR is on");
			if (!state.sdr)
			{
				data.minimum = desc.MinLuminance;
				data.peak = desc.MaxLuminance;
				data.full_frame = desc.MaxFullFrameLuminance;
			}
		}
	}
	// Validate the baseline and display metadata before any system mutation.
	Build(data.baseline, gamut::IDENTITY, data.minimum, data.peak, data.full_frame);
	wchar_t temp[MAX_PATH] {};
	const auto length = GetTempPathW(MAX_PATH, temp);
	if (!length || length >= MAX_PATH) throw std::runtime_error("Cannot locate the temporary folder");
	const auto token = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
	const auto folder = std::filesystem::path(temp) / (L"MonitorMage-gamut-" + token);
	if (!std::filesystem::create_directory(folder)) throw std::runtime_error("Cannot create a temporary color profile folder");
	wcscpy_s(state.folder, folder.c_str());
	for (int i = 0; i < 3; ++i)
		wcscpy_s(state.names[i], (L"MonitorMage-gamut-" + token + L"-" + std::to_wstring(i) + L".icc").c_str());
	InterlockedExchange(&state.prepared, 1);
	return data;
}

static void ApplyWithApi(Api& api, Recovery& state, const Prepared& data, int strength, const live::Ramp& ramp)
{
	if (strength < 0 || strength > 100) throw std::invalid_argument("Invalid gamut strength");
	const auto current = DefaultProfile(api, state, 1, ProfileType(state));
	WCS_PROFILE_MANAGEMENT_SCOPE active_scope {};
	Check(api.scope(state.adapter, state.source, &active_scope));
	if (state.activated && active_scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER)
		throw std::runtime_error("Another app changed the display color settings; its settings have been kept");
	if (!current.empty() && !Owned(state, current) && current != state.previous_user)
		throw std::runtime_error("Another app changed the display color profile; its settings have been kept");
	// The third slot is reserved for a neutral matrix during recovery.
	const int slot = current == state.names[0] ? 1 : 0;
	api.remove(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, state.names[slot], state.adapter, state.source, !state.sdr);
	api.uninstall(nullptr, state.names[slot], TRUE);
	if (current.empty() || !Owned(state, current)) Install(api, state, data, 2, gamut::IDENTITY, ramp);
	const double maximum = gamut::MaximumWireStrength(gamut::SRGB, gamut::DISPLAY_P3, gamut::BT2020);
	Install(api, state, data, slot, state.sdr ? data.clamp_matrix :
		gamut::ExpansionXyz(gamut::SRGB, gamut::DISPLAY_P3, strength / 100.0 * maximum), ramp);
	InterlockedExchange(&state.current_slot, slot);
	// Enabling the per-user list can initialize it from the system-wide list,
	// replacing a profile selected before this call. Enable it first.
	if (active_scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER && !api.use_user(state.driver, CLASS_MONITOR, TRUE))
		throw std::runtime_error("Cannot activate the gamut color profile");
	SelectProfile(api, state, state.names[slot]);
	Check(api.scope(state.adapter, state.source, &active_scope));
	if (active_scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER)
		throw std::runtime_error("Windows did not confirm the color correction");
	InterlockedExchange(&state.activated, 1);
}

static bool ReapplyWithApi(Api& api, Recovery& state, bool force = false)
{
	const LONG slot = InterlockedCompareExchange(&state.current_slot, 0, 0);
	if (!state.prepared || slot < 0 || slot > 1)
		throw std::runtime_error("Gamut expansion has no active profile to recover");
	const auto current = DefaultProfile(api, state, 1, ProfileType(state));
	WCS_PROFILE_MANAGEMENT_SCOPE scope {};
	Check(api.scope(state.adapter, state.source, &scope));
	if ((!current.empty() && !Owned(state, current)) ||
		(scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER &&
		 !DefaultProfile(api, state, scope, ProfileType(state)).empty()))
		throw live::Error(live::Failure::ExternalChange, "Another app changed the display color profile; its settings have been kept");
	if (!force && scope == WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER && current == state.names[slot]) return false;
	if (scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER && !api.use_user(state.driver, CLASS_MONITOR, TRUE))
		throw std::runtime_error("Cannot reactivate the gamut color profile");
	SelectProfile(api, state, state.names[slot]);
	Check(api.scope(state.adapter, state.source, &scope));
	if (scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER)
		throw std::runtime_error("Windows did not confirm the color correction");
	return true;
}

bool Reapply(Recovery& state, bool force)
{
	if (!SourceStillMatches(state))
		throw live::Error(live::Failure::Temporary, "The display configuration changed; gamut expansion has paused");
	Api api;
	return ReapplyWithApi(api, state, force);
}

static bool RestoreWithApi(Api& api, Recovery& state)
{
	if (!state.prepared) return true;
	ULONGLONG tick = GetTickCount64();
	const auto current = DefaultProfile(api, state, 1, ProfileType(state));
	WCS_PROFILE_MANAGEMENT_SCOPE active_scope {};
	Check(api.scope(state.adapter, state.source, &active_scope));
	state.timing.setup_ms += GetTickCount64() - tick;
	const bool external = (!current.empty() && !Owned(state, current) && current != state.previous_user) ||
		(state.activated && active_scope != WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER);
	if (!external)
	{
		if (Owned(state, current))
		{
			tick = GetTickCount64();
			SelectProfile(api, state, state.names[2]);
			state.timing.neutral_ms += GetTickCount64() - tick;
			tick = GetTickCount64();
			Sleep(100); // One bounded handoff; never idle polling.
			state.timing.hold_ms += GetTickCount64() - tick;
		}
		tick = GetTickCount64();
		if (state.original_scope != 1 && !api.use_user(state.driver, CLASS_MONITOR, FALSE))
			throw std::runtime_error("Cannot restore the previous display color settings");
		state.timing.preference_ms += GetTickCount64() - tick;
		tick = GetTickCount64();
		if (state.previous_user[0]) SelectProfile(api, state, state.previous_user);
		state.timing.original_ms += GetTickCount64() - tick;
	}
	for (const auto& name : state.names)
	{
		tick = GetTickCount64();
		const auto removed = api.remove(WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, name, state.adapter, state.source, !state.sdr);
		if (FAILED(removed) && DefaultProfile(api, state, 1, ProfileType(state)) == name) Check(removed);
		state.timing.remove_ms += GetTickCount64() - tick;
		tick = GetTickCount64();
		api.uninstall(nullptr, name, TRUE);
		state.timing.uninstall_ms += GetTickCount64() - tick;
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::path(state.folder) / name, ignored);
	}
	std::error_code ignored;
	std::filesystem::remove(std::filesystem::path(state.folder), ignored);
	tick = GetTickCount64();
	if (!external && DefaultProfile(api, state, 1, ProfileType(state)) != state.previous_user)
		throw std::runtime_error("Previous display color settings were not confirmed");
	if (!external)
	{
		Check(api.scope(state.adapter, state.source, &active_scope));
		if (static_cast<DWORD>(active_scope) != state.original_scope)
			throw std::runtime_error("Previous display color settings were not confirmed");
	}
	state.timing.verify_ms += GetTickCount64() - tick;
	InterlockedExchange(&state.prepared, 0);
	return !external;
}

void Apply(Recovery& state, const Prepared& data, int strength, const live::Ramp& ramp)
{
	if (!SourceStillMatches(state)) throw std::runtime_error("The display configuration changed; gamut expansion has paused");
	Api api;
	ApplyWithApi(api, state, data, strength, ramp);
}

bool Restore(Recovery& state)
{
	if (!state.prepared) return true;
	Api api;
	if (!SourceStillMatches(state))
	{
		// A source id can be reused after hotplug. Never select a matrix or
		// restore an HDR ramp on whichever screen happens to have that id now.
		// The per-monitor driver key and our unique installed files remain ours.
		if (!api.use_user(state.driver, CLASS_MONITOR, state.original_scope == 1))
			throw std::runtime_error("Cannot restore the previous display color settings");
		for (const auto& name : state.names)
		{
			api.uninstall(nullptr, name, TRUE);
			std::error_code ignored;
			std::filesystem::remove(std::filesystem::path(state.folder) / name, ignored);
		}
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::path(state.folder), ignored);
		InterlockedExchange(&state.prepared, 0);
		return true;
	}
	return RestoreWithApi(api, state);
}

// Exercise the actual profile handoff and restoration code without touching
// Windows color settings. Failures can occur between any two system calls.
int SelfTest()
{
	struct Fake
	{
		std::wstring current;
		std::set<std::wstring> installed;
		bool user_scope = false, fail_select = false, sdr = false;
		unsigned writes = 0, selections = 0;
	};
	static thread_local Fake* fake = nullptr;
	Fake context;
	fake = &context;
	Api api(false);
	api.scope = [](LUID, UINT32, WCS_PROFILE_MANAGEMENT_SCOPE* scope) -> HRESULT
	{
		*scope = fake->user_scope ? WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER : WCS_PROFILE_MANAGEMENT_SCOPE_SYSTEM_WIDE;
		return S_OK;
	};
	api.query = [](WCS_PROFILE_MANAGEMENT_SCOPE, LUID, UINT32, COLORPROFILETYPE, COLORPROFILESUBTYPE type, LPWSTR* result) -> HRESULT
	{
		*result = nullptr;
		if (type != (fake->sdr ? CPST_STANDARD_DISPLAY_COLOR_MODE : CPST_EXTENDED_DISPLAY_COLOR_MODE)) return E_INVALIDARG;
		if (fake->current.empty()) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
		const size_t size = (fake->current.size() + 1) * sizeof(wchar_t);
		*result = static_cast<LPWSTR>(LocalAlloc(LMEM_FIXED, size));
		if (!*result) return E_OUTOFMEMORY;
		memcpy(*result, fake->current.c_str(), size);
		return S_OK;
	};
	api.associate = [](WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR, LUID, UINT32, BOOL, BOOL advanced) -> HRESULT
	{
		return (advanced != FALSE) == !fake->sdr ? S_OK : E_INVALIDARG;
	};
	api.select = [](WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR name, COLORPROFILETYPE, COLORPROFILESUBTYPE type, LUID, UINT32) -> HRESULT
	{
		if (type != (fake->sdr ? CPST_STANDARD_DISPLAY_COLOR_MODE : CPST_EXTENDED_DISPLAY_COLOR_MODE)) return E_INVALIDARG;
		if (fake->fail_select) return E_FAIL;
		if (!fake->installed.count(name) && std::wstring(name) != L"Previous.icc") return E_FAIL;
		++fake->selections;
		fake->current = name;
		return S_OK;
	};
	api.remove = [](WCS_PROFILE_MANAGEMENT_SCOPE, PCWSTR name, LUID, UINT32, BOOL advanced) -> HRESULT
	{
		if ((advanced != FALSE) != !fake->sdr) return E_INVALIDARG;
		if (fake->current == name) fake->current.clear();
		return S_OK;
	};
	api.install = [](PCWSTR, PCWSTR file) -> BOOL
	{
		if (!std::filesystem::exists(file)) return FALSE;
		fake->installed.insert(std::filesystem::path(file).filename().wstring());
		++fake->writes;
		return TRUE;
	};
	api.uninstall = [](PCWSTR, PCWSTR name, BOOL) -> BOOL { fake->installed.erase(name); return TRUE; };
	api.use_user = [](PCWSTR, DWORD, BOOL enabled) -> BOOL
	{
		// Windows initializes a newly enabled user list from the system list.
		// Model that side effect so selecting before enabling cannot pass.
		if (enabled && !fake->user_scope) fake->current.clear();
		fake->user_scope = enabled != FALSE;
		return TRUE;
	};
	try
	{
		Prepared data;
		data.minimum = 0.01; data.peak = 1000.0; data.full_frame = 400.0;
		data.baseline.resize(260);
		Write32(data.baseline, 0, 260); Write32(data.baseline, 8, 0x04000000);
		Write32(data.baseline, 12, 0x6d6e7472); Write32(data.baseline, 16, 0x52474220);
		Write32(data.baseline, 20, 0x58595a20); Write32(data.baseline, 36, 0x61637370);
		Write32(data.baseline, 128, 4);
		const std::array<std::uint32_t, 4> tags { 0x7258595a, 0x6758595a, 0x6258595a, 0x77747074 };
		for (size_t i = 0; i < tags.size(); ++i)
		{
			Write32(data.baseline, 132 + i * 12, tags[i]);
			Write32(data.baseline, 136 + i * 12, static_cast<std::uint32_t>(180 + i * 20));
			Write32(data.baseline, 140 + i * 12, 20);
		}
		live::Ramp ramp {};
		for (auto& channel : ramp) for (size_t i = 0; i < 256; ++i) channel[i] = static_cast<WORD>(i * 257);
		for (int test = 0; test < 8; ++test)
		{
			const int scenario = test % 4;
			const bool sdr = test >= 4;
			// The same restore/failure cases must also work for standard SDR profiles.
			context = {};
			context.sdr = sdr;
			Recovery state;
			state.sdr = sdr;
			wchar_t temp[MAX_PATH] {};
			GetTempPathW(MAX_PATH, temp);
			const auto folder = std::filesystem::path(temp) / (L"MonitorMage-mhc-test-" + std::to_wstring(GetCurrentProcessId()));
			std::filesystem::create_directory(folder);
			wcscpy_s(state.folder, folder.c_str());
			wcscpy_s(state.names[0], L"Test-A.icc"); wcscpy_s(state.names[1], L"Test-B.icc"); wcscpy_s(state.names[2], L"Test-Neutral.icc");
			state.prepared = 1;
			if (scenario == 3) { state.original_scope = 1; wcscpy_s(state.previous_user, L"Previous.icc"); }
			ApplyWithApi(api, state, data, 25, ramp);
			if (!context.user_scope || context.current != state.names[0]) return 1;
			ApplyWithApi(api, state, data, 100, ramp);
			if (context.current != state.names[1]) return 2;
			if (scenario == 0)
			{
				const auto writes = context.writes;
				const auto selections = context.selections;
				if (ReapplyWithApi(api, state) || context.selections != selections) return 12;
				if (!ReapplyWithApi(api, state, true) || context.selections != selections + 1 || context.writes != writes) return 13;
				context.current.clear();
				ReapplyWithApi(api, state);
				if (context.current != state.names[1] || context.writes != writes) return 9;
				context.current.clear();
				context.user_scope = false;
				ReapplyWithApi(api, state);
				if (!context.user_scope || context.current != state.names[1] || context.writes != writes) return 10;
				context.current = L"OtherApp.icc";
				bool preserved = false;
				try { ReapplyWithApi(api, state); }
				catch (const live::Error& error) { preserved = error.reason == live::Failure::ExternalChange; }
				if (!preserved || context.current != L"OtherApp.icc") return 11;
				context.current = state.names[1];
			}
			if (scenario == 1) context.current = L"OtherApp.icc";
			if (scenario == 2)
			{
				context.fail_select = true;
				bool failed = false;
				try { ApplyWithApi(api, state, data, 50, ramp); } catch (...) { failed = true; }
				context.fail_select = false;
				if (!failed) return 3;
			}
			const bool restored = RestoreWithApi(api, state);
			if (restored != (scenario != 1) || !context.installed.empty()) return 4;
			if (scenario == 1 && context.current != L"OtherApp.icc") return 5;
			if (scenario == 3 && (context.current != L"Previous.icc" || !context.user_scope)) return 6;
			if (scenario != 1 && scenario != 3 && (context.user_scope || !context.current.empty())) return 7;
		}
		fake = nullptr;
		return 0;
	}
	catch (...) { fake = nullptr; return 8; }
}
}

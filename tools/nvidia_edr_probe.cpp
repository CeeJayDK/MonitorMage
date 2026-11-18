// Research only: NV_HDR_MODE_EDR (3). Not linked into MonitorMage.
// ABI and interface IDs: https://github.com/NVIDIA/nvapi and NVIDIA's public
// NV_HDR_COLOR_DATA_V1/V2 documentation. No SDK or driver binaries are bundled.
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sstream>

namespace
{
struct Handle
{
	HANDLE value = nullptr;
	~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct HdrData
{
	std::uint32_t version = 52 | (2 << 16);
	std::int32_t command = 0, mode = 0, metadata_type = 0;
	std::uint16_t metadata[12] {};
	std::int32_t format = 0, range = 0, bits = 0;
};
static_assert(sizeof(HdrData) == 52);

std::string SignalSummary(const wchar_t* display, const HdrData& hdr)
{
	DEVMODEW mode {};
	mode.dmSize = sizeof(mode);
	std::ostringstream text;
	text << "HDR mode=" << hdr.mode << " format=" << hdr.format
		<< " range=" << hdr.range << " bpc_enum=" << hdr.bits;
	if (EnumDisplaySettingsExW(display, ENUM_CURRENT_SETTINGS, &mode, 0))
		text << " desktop=" << mode.dmPelsWidth << 'x' << mode.dmPelsHeight
			<< " refresh=" << mode.dmDisplayFrequency << " Hz";
	else
		text << " desktop=unavailable";
	return text.str();
}

struct Api
{
	HMODULE module = nullptr;
	using Query = void*(__cdecl*)(std::uint32_t);
	using Simple = int(__cdecl*)();
	using GetId = int(__cdecl*)(const char*, std::uint32_t*);
	using Control = int(__cdecl*)(std::uint32_t, HdrData*);
	using Error = int(__cdecl*)(int, char*);
	using Version = int(__cdecl*)(std::uint32_t*, char*);
	Query query = nullptr;
	Simple unload = nullptr;
	GetId get_id = nullptr;
	Control control = nullptr;
	Error error = nullptr;
	Version version = nullptr;
	Api()
	{
		module = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		query = module ? reinterpret_cast<Query>(GetProcAddress(module, "nvapi_QueryInterface")) : nullptr;
		if (!query) throw std::runtime_error("NVIDIA NVAPI is unavailable");
		const auto initialize = reinterpret_cast<Simple>(query(0x0150e828));
		if (!initialize || initialize() != 0) throw std::runtime_error("NVIDIA NVAPI could not initialize");
		unload = reinterpret_cast<Simple>(query(0xd22bdd7e));
		get_id = reinterpret_cast<GetId>(query(0xae457190));
		control = reinterpret_cast<Control>(query(0x351da224));
		error = reinterpret_cast<Error>(query(0x6c2d048c));
		version = reinterpret_cast<Version>(query(0x2926aaad));
		if (!get_id || !control) throw std::runtime_error("HDR color control entry point is unavailable");
	}
	~Api() { if (unload) unload(); if (module) FreeLibrary(module); }
	std::string Status(int code) const
	{
		char message[64] {};
		if (error) error(code, message);
		return std::to_string(code) + " " + message;
	}
	int Read(std::uint32_t id, HdrData& data) const
	{
		data.command = 0;
		int status = control(id, &data);
		if (status == -9 && (data.version >> 16) == 2)
		{
			data = {};
			data.version = 40 | (1 << 16);
			status = control(id, &data);
		}
		return status;
	}
	int Write(std::uint32_t id, HdrData data) const
	{
		data.command = 1;
		return control(id, &data);
	}
};
std::string Encode(const HdrData& data)
{
	constexpr char HEX[] = "0123456789abcdef";
	std::string result;
	for (size_t i = 0; i < sizeof(data); ++i)
	{
		const auto byte = reinterpret_cast<const unsigned char*>(&data)[i];
		result += HEX[byte >> 4]; result += HEX[byte & 15];
	}
	return result;
}
HdrData Decode(const std::wstring& text)
{
	if (text.size() != 2 * sizeof(HdrData)) throw std::invalid_argument("Invalid recovery data");
	HdrData result;
	for (size_t i = 0; i < sizeof(result); ++i)
	{
		const auto digit = [](wchar_t c)
		{
			if (c >= L'0' && c <= L'9') return c - L'0';
			if (c >= L'a' && c <= L'f') return c - L'a' + 10;
			throw std::invalid_argument("Invalid recovery data");
		};
		reinterpret_cast<unsigned char*>(&result)[i] = static_cast<unsigned char>(digit(text[i * 2]) * 16 + digit(text[i * 2 + 1]));
	}
	if (result.version != (52 | (2 << 16)) && result.version != (40 | (1 << 16)))
		throw std::invalid_argument("Invalid recovery version");
	return result;
}
bool Same(HdrData a, HdrData b)
{
	a.command = b.command = 0;
	if (a.version != b.version) return false;
	const size_t bytes = a.version & 0xffff;
	return (bytes == 40 || bytes == 52) && std::memcmp(&a, &b, bytes) == 0;
}
int Restore(Api& api, std::uint32_t id, const HdrData& original, std::ostream& report)
{
	// An internal mode may not be reflected by GET. Explicitly send the
	// saved state even if its public readback already looks unchanged.
	int status = api.Write(id, original);
	report << "Restore SET: " << api.Status(status) << '\n';
	HdrData verified;
	status = api.Read(id, verified);
	report << "Restore GET: " << api.Status(status) << ", mode=" << verified.mode << '\n';
	if (status != 0 || !Same(verified, original)) return 3;
	report << "Restoration verified: complete original HDR color state\n";
	return 0;
}
using Ramp = std::array<std::array<WORD, 256>, 3>;
struct Dc
{
	HDC value = nullptr;
	explicit Dc(const wchar_t* display) : value(CreateDCW(display, display, nullptr, nullptr)) {}
	~Dc() { if (value) DeleteDC(value); }
};
std::wstring EncodeRamp(const Ramp& ramp)
{
	constexpr wchar_t HEX[] = L"0123456789abcdef";
	std::wstring text;
	for (const auto& channel : ramp)
		for (const auto value : channel)
			for (int shift = 12; shift >= 0; shift -= 4) text += HEX[(value >> shift) & 15];
	return text;
}
Ramp DecodeRamp(const std::wstring& text)
{
	if (text.size() != 3 * 256 * 4) throw std::invalid_argument("Invalid gamma recovery data");
	Ramp ramp {};
	size_t at = 0;
	for (auto& channel : ramp)
		for (auto& value : channel)
			for (int digit = 0; digit < 4; ++digit)
			{
				const auto ch = text[at++];
				if ((ch < L'0' || ch > L'9') && (ch < L'a' || ch > L'f'))
					throw std::invalid_argument("Invalid gamma recovery data");
				value = static_cast<WORD>((value << 4) | (ch <= L'9' ? ch - L'0' : ch - L'a' + 10));
			}
	return ramp;
}
int RestoreRamp(Api& api, std::uint32_t id, const std::wstring& display, const Ramp& ramp, std::ostream& report)
{
	std::string source;
	for (auto c : display)
	{
		if (c > 127) return 6;
		source += static_cast<char>(c);
	}
	std::uint32_t current_id = 0;
	if (api.get_id(source.c_str(), &current_id) != 0 || current_id != id) return 6;
	Dc dc(display.c_str());
	Ramp current {};
	if (!dc.value || !GetDeviceGammaRamp(dc.value, &current)) return 6;
	if (current != ramp)
	{
		SetDeviceGammaRamp(dc.value, const_cast<Ramp*>(&ramp));
		if (!GetDeviceGammaRamp(dc.value, &current) || current != ramp) return 6;
	}
	report << "Original gamma ramp verified\n";
	return 0;
}
// A genuine floating-point scRGB source. This avoids judging an HDR mode
// using only an SDR desktop whose pixel values never exceed ordinary white.
struct Pattern
{
	HWND window = nullptr;
	Microsoft::WRL::ComPtr<ID3D11Device> device;
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
	Microsoft::WRL::ComPtr<IDXGISwapChain1> swap;
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
	Microsoft::WRL::ComPtr<ID3D11DeviceContext1> modern_context;
	Microsoft::WRL::ComPtr<IDXGIOutput> output_target;
	int width = 0, height = 0;
	bool exclusive_required = false;
	~Pattern()
	{
		if (exclusive_required && swap) swap->SetFullscreenState(FALSE, nullptr);
		if (window) DestroyWindow(window);
	}
	void Create(const std::wstring& display, bool show = true, bool full_size = false)
	{
		const auto check = [](HRESULT status)
		{
			if (FAILED(status)) throw std::runtime_error("Cannot create the floating-point HDR pattern");
		};
		Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
		check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
		Microsoft::WRL::ComPtr<IDXGIAdapter1> selected;
		RECT area {};
		for (UINT a = 0; !selected; ++a)
		{
			Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
			if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;
			for (UINT o = 0;; ++o)
			{
				Microsoft::WRL::ComPtr<IDXGIOutput> output;
				if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;
				DXGI_OUTPUT_DESC desc {};
				check(output->GetDesc(&desc));
				if (display == desc.DeviceName)
				{
					selected = adapter;
					output_target = output;
					area = desc.DesktopCoordinates;
					break;
				}
			}
		}
		if (!selected) throw std::runtime_error("The selected display is unavailable");
		check(D3D11CreateDevice(selected.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
		                        D3D11_SDK_VERSION, &device, nullptr, &context));
		width = full_size ? area.right - area.left : std::min(1000L, area.right - area.left - 80);
		height = full_size ? area.bottom - area.top : std::min(380L, area.bottom - area.top - 80);
		if (width < 300 || height < 150) throw std::runtime_error("The display is too small for the HDR pattern");
		WNDCLASSW window_class {};
		window_class.lpfnWndProc = DefWindowProcW;
		window_class.hInstance = GetModuleHandleW(nullptr);
		window_class.lpszClassName = L"MonitorMageEdrPattern";
		RegisterClassW(&window_class);
		window = CreateWindowExW(full_size ? WS_EX_TOPMOST : WS_EX_TOPMOST | WS_EX_NOACTIVATE,
		                         window_class.lpszClassName, L"MonitorMage EDR experiment",
		                         full_size ? WS_POPUP : WS_POPUP | WS_BORDER, area.left + (area.right - area.left - width) / 2,
		                         area.top + (area.bottom - area.top - height) / 2, width, height,
		                         nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (!window) throw std::runtime_error("Cannot create the HDR pattern window");
		DXGI_SWAP_CHAIN_DESC1 desc {};
		desc.Width = width; desc.Height = height;
		desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		check(factory->CreateSwapChainForHwnd(device.Get(), window, &desc, nullptr, nullptr, &swap));
		Microsoft::WRL::ComPtr<IDXGISwapChain3> modern;
		check(swap.As(&modern));
		UINT support = 0;
		check(modern->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, &support));
		if (!(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
			throw std::runtime_error("The HDR pattern color space cannot be presented on this output");
		check(modern->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
		Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
		check(swap->GetBuffer(0, IID_PPV_ARGS(&texture)));
		check(device->CreateRenderTargetView(texture.Get(), nullptr, &target));
		check(context.As(&modern_context));
		if (show) ShowWindow(window, SW_SHOWNOACTIVATE);
		Draw();
		std::cout << "HDR pattern: scRGB FP16, whites 10/20/40/80/160/320/640/1280/2560 nits\n";
	}
	void EnterExclusive()
	{
		ShowWindow(window, SW_SHOW);
		SetForegroundWindow(window);
		SetFocus(window);
		// Keep the current resolution; do not request an alternate display mode.
		exclusive_required = true; // Destructor must also handle a partial entry.
		if (swap->SetFullscreenState(TRUE, output_target.Get()) != S_OK)
			throw std::runtime_error("DXGI could not enter exclusive fullscreen; no EDR request sent");
		BOOL fullscreen = FALSE;
		Microsoft::WRL::ComPtr<IDXGIOutput> actual;
		if (FAILED(swap->GetFullscreenState(&fullscreen, &actual)) || !fullscreen || !actual)
			throw std::runtime_error("DXGI did not confirm exclusive fullscreen; no EDR request sent");
		DXGI_OUTPUT_DESC expected {}, detected {};
		if (FAILED(output_target->GetDesc(&expected)) || FAILED(actual->GetDesc(&detected)) ||
			wcscmp(expected.DeviceName, detected.DeviceName))
			throw std::runtime_error("Fullscreen target did not match the requested display");
		// Flip-model chains require fresh buffers after entering fullscreen.
		target.Reset();
		context->ClearState();
		context->Flush();
		if (FAILED(swap->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0)))
			throw std::runtime_error("Cannot resize fullscreen HDR buffers");
		Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
		if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&texture))) ||
			FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, &target)))
			throw std::runtime_error("Cannot create the fullscreen HDR target");
		Microsoft::WRL::ComPtr<IDXGISwapChain3> modern;
		if (FAILED(swap.As(&modern)) || FAILED(modern->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709)))
			throw std::runtime_error("Cannot set the fullscreen scRGB color space");
		std::cout << "DXGI fullscreen state and target confirmed; Windows presentation optimizations may still apply\n";
		Draw();
	}
	void LeaveExclusive()
	{
		if (!exclusive_required) return;
		if (FAILED(swap->SetFullscreenState(FALSE, nullptr)))
			throw std::runtime_error("Could not leave DXGI fullscreen");
		BOOL fullscreen = TRUE;
		if (FAILED(swap->GetFullscreenState(&fullscreen, nullptr)) || fullscreen)
			throw std::runtime_error("DXGI did not confirm return to windowed mode");
		exclusive_required = false;
		ShowWindow(window, SW_HIDE);
		std::cout << "Return to windowed mode confirmed\n";
	}
	void Draw()
	{
		if (exclusive_required)
		{
			BOOL fullscreen = FALSE;
			if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
				throw std::runtime_error("Test cancelled with Escape");
			if (FAILED(swap->GetFullscreenState(&fullscreen, nullptr)) || !fullscreen)
				throw std::runtime_error("Exclusive fullscreen was lost; comparison stopped");
		}
		constexpr float VALUES[] { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f };
		for (int row = 0; row < 4; ++row)
			for (int col = 0; col < 9; ++col)
			{
				float color[] { VALUES[col], VALUES[col], VALUES[col], 1.0f };
				if (row > 0) for (int c = 0; c < 3; ++c) if (c != row - 1) color[c] *= 0.05f;
				RECT rect { col * width / 9, row * height / 4, (col + 1) * width / 9, (row + 1) * height / 4 };
				modern_context->ClearView(target.Get(), color, &rect, 1);
			}
		if (FAILED(swap->Present(1, 0))) throw std::runtime_error("The HDR pattern could not be presented");
	}
	void Wait(unsigned milliseconds)
	{
		const auto end = GetTickCount64() + milliseconds;
		while (GetTickCount64() < end)
		{
			MSG message {};
			while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
			{
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
			Draw();
			MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
		}
	}
};
std::wstring Quote(const std::wstring& text)
{
	if (text.find(L'"') != std::wstring::npos) throw std::invalid_argument("Invalid argument");
	return L"\"" + text + L"\"";
}
}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		Api api;
		if (argc == 11 && std::wstring(argv[1]) == L"--guard")
		{
			const auto id = static_cast<std::uint32_t>(std::stoul(argv[2]));
			const auto original = Decode(argv[3]);
			Handle parent { OpenProcess(SYNCHRONIZE, FALSE, std::stoul(argv[4])) };
			Handle ready { OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[5]) };
			Handle done { OpenEventW(SYNCHRONIZE, FALSE, argv[6]) };
			if (!parent.value || !ready.value || !done.value) return 5;
			std::ofstream report(std::filesystem::path(argv[8]), std::ios::app);
			if (!report) return 5;
			SetEvent(ready.value);
			HANDLE wait[] { parent.value, done.value };
			WaitForMultipleObjects(2, wait, FALSE, std::stoul(argv[7]));
			const int mode_result = Restore(api, id, original, report);
			const int ramp_result = RestoreRamp(api, id, argv[9], DecodeRamp(argv[10]), report);
			return mode_result ? mode_result : ramp_result;
		}
		if (argc != 3 && argc != 4)
		{
			std::cerr << "Usage: --report/--watch/--test/--test-v1/--pattern/--fullscreen \\\\.\\DISPLAY1 [seconds]\n";
			return 2;
		}
		const bool validate_fullscreen = std::wstring(argv[1]) == L"--validate-fullscreen-pattern";
		const bool validate_pattern = validate_fullscreen || std::wstring(argv[1]) == L"--validate-pattern";
		const bool fullscreen_test = std::wstring(argv[1]) == L"--fullscreen";
		const bool pattern_test = fullscreen_test || std::wstring(argv[1]) == L"--pattern";
		const bool legacy_test = std::wstring(argv[1]) == L"--test-v1";
		const bool watch = std::wstring(argv[1]) == L"--watch";
		const bool test = pattern_test || legacy_test || std::wstring(argv[1]) == L"--test";
		if ((!test && !watch && !validate_pattern && std::wstring(argv[1]) != L"--report") || ((test || watch) && argc != 4)) return 2;
		const int seconds = (test || watch) ? std::stoi(argv[3]) : 0;
		if (test && (seconds < 1 || seconds > 20)) return 2;
		if (watch && (seconds < 1 || seconds > 120)) return 2;
		std::string display;
		for (const auto c : std::wstring(argv[2]))
		{
			if (c > 127) throw std::invalid_argument("Use a GDI display name");
			display += static_cast<char>(c);
		}
		std::uint32_t driver = 0, id = 0;
		char branch[64] {};
		if (api.version) api.version(&driver, branch);
		std::cout << "Driver=" << driver << " branch=" << branch << '\n';
		int status = api.get_id(display.c_str(), &id);
		std::cout << "Display ID: " << api.Status(status) << ", id=" << id << '\n';
		if (status != 0) return 1;
		HdrData original;
		status = api.Read(id, original);
		std::cout << "HDR GET: " << api.Status(status) << ", mode=" << original.mode << ", ABI=" << (original.version >> 16) << '\n';
		if (status != 0) return 1;
		std::cout << SignalSummary(argv[2], original) << '\n';
		if (watch)
		{
			// Observation only. Never invokes HDR/color setters or recovery.
			std::cout << "Read-only watch; toggle HDR yourself. Only changed samples are printed.\n" << std::flush;
			const auto begin = GetTickCount64();
			auto previous = SignalSummary(argv[2], original);
			while (GetTickCount64() - begin < static_cast<ULONGLONG>(seconds) * 1000)
			{
				Sleep(100);
				HdrData current;
				const auto read_begin = GetTickCount64();
				const auto result = api.Read(id, current);
				const auto summary = result == 0 ? SignalSummary(argv[2], current) : api.Status(result);
				if (summary != previous)
				{
					std::cout << GetTickCount64() - begin << " ms: " << summary
						<< " query_ms=" << GetTickCount64() - read_begin << '\n' << std::flush;
					previous = summary;
				}
			}
			return 0;
		}
		if (validate_pattern)
		{
			Pattern pattern;
			pattern.Create(argv[2], false, validate_fullscreen);
			if (validate_fullscreen)
				std::cout << "Fullscreen-sized resources validated; exclusive entry was NOT attempted\n";
			std::cout << "HDR pattern creation validated without showing it or changing NVIDIA mode\n";
			return 0;
		}
		if (!test) return 0;
		Dc dc(argv[2]);
		Ramp ramp {};
		if (!dc.value || !GetDeviceGammaRamp(dc.value, &ramp))
			throw std::runtime_error("Cannot capture the original gamma ramp; no test performed");
		const auto token = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
		const auto ready_name = L"Local\\MonitorMage-EDR-ready-" + token, done_name = L"Local\\MonitorMage-EDR-done-" + token;
		Handle ready { CreateEventW(nullptr, TRUE, FALSE, ready_name.c_str()) }, done { CreateEventW(nullptr, TRUE, FALSE, done_name.c_str()) };
		wchar_t exe[32768] {};
		if (!GetModuleFileNameW(nullptr, exe, 32768) || !ready.value || !done.value) return 5;
		const auto log = std::filesystem::absolute(L"reports") / (L"edr-guardian-" + token + L".txt");
		std::filesystem::create_directories(log.parent_path());
		const auto encoded = Encode(original);
		const std::wstring wide(encoded.begin(), encoded.end());
		auto command = Quote(exe) + L" --guard " + std::to_wstring(id) + L" " + wide + L" " + std::to_wstring(GetCurrentProcessId()) +
			L" " + Quote(ready_name) + L" " + Quote(done_name) + L" " + std::to_wstring((seconds + 12) * 1000) + L" " + Quote(log.wstring()) + L" " + Quote(argv[2]) + L" " + EncodeRamp(ramp);
		STARTUPINFOW startup {};
		startup.cb = sizeof(startup); startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
		PROCESS_INFORMATION child {};
		if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child)) return 5;
		Handle guardian { child.hProcess }, thread { child.hThread };
		HANDLE wait[] { ready.value, guardian.value };
		if (WaitForMultipleObjects(2, wait, FALSE, 5000) != WAIT_OBJECT_0) return 5;
		Pattern pattern;
		if (pattern_test)
		{
			pattern.Create(argv[2], !fullscreen_test, fullscreen_test);
			if (fullscreen_test) pattern.EnterExclusive();
			std::cout << "Baseline: 3 seconds, then EDR requested\n";
			pattern.Wait(3000);
		}
		HdrData requested = original;
		if (legacy_test)
		{
			requested.version = 40 | (1 << 16);
			const WORD metadata[] { 35400, 14600, 8500, 39850, 6550, 2300, 15635, 16450, 1000, 50, 1000, 400 };
			std::copy(std::begin(metadata), std::end(metadata), requested.metadata);
		}
		requested.mode = 3;
		status = api.Write(id, requested);
		std::cout << "EDR SET: " << api.Status(status) << '\n';
		HdrData current;
		const auto read_status = api.Read(id, current);
		std::cout << "EDR GET: " << api.Status(read_status) << ", mode=" << current.mode << '\n';
		if (status == 0)
		{
			if (pattern_test) pattern.Wait(static_cast<unsigned>(seconds * 1000));
			else Sleep(static_cast<DWORD>(seconds * 1000));
		}
		HdrData delayed;
		const auto delayed_status = api.Read(id, delayed);
		std::cout << "EDR delayed GET: " << api.Status(delayed_status) << ", mode=" << delayed.mode << '\n';
		const int restored = Restore(api, id, original, std::cout);
		if (pattern_test)
		{
			std::cout << "Original mode restored: compare for 3 seconds\n";
			pattern.Wait(3000);
		}
		if (fullscreen_test)
		{
			pattern.LeaveExclusive();
			if (Restore(api, id, original, std::cout) != 0) return 3;
		}
		const int ramp_restored = RestoreRamp(api, id, argv[2], ramp, std::cout);
		SetEvent(done.value);
		if (WaitForSingleObject(guardian.value, 5000) != WAIT_OBJECT_0) return 5;
		DWORD guardian_result = 0;
		GetExitCodeProcess(guardian.value, &guardian_result);
		std::cout << "Recovery helper exit=" << guardian_result << '\n';
		if (restored || ramp_restored || guardian_result) return 3;
		return status == 0 && read_status == 0 && current.mode == 3 ? 0 : 4;
	}
	catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

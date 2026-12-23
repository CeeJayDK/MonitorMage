#include "app_state.h"
#include "unsaved_dialog.h"
#include "dithering.h"
#include "output_depth.h"
#include "diagnostics.h"
#include <set>

namespace app
{
namespace
{
// NVIDIA's undocumented dithering interface. ABI cross-checked with ColorControl
// NvService and NvAPIWrapper. No NVIDIA library is loaded on an unused setup.
struct Driver
{
	struct Module
	{
		HMODULE library = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		~Module() { if (library) FreeLibrary(library); }
	} module;
	using Query = void*(__cdecl*)(UINT);
	using Simple = int(__cdecl*)();
	using Id = int(__cdecl*)(const char*, UINT*);
	using Gpu = int(__cdecl*)(UINT, void**);
	using Get = int(__cdecl*)(UINT, dither::Reading*);
	using Set = int(__cdecl*)(void*, UINT, UINT, UINT, UINT);
	Id id;
	Gpu gpu;
	Get get;
	Set set;
	Simple unload;
	depth::Control control = nullptr;

	Driver()
	{
		const auto query = module.library ? reinterpret_cast<Query>(GetProcAddress(module.library, "nvapi_QueryInterface")) : nullptr;
		const auto init = query ? reinterpret_cast<Simple>(query(0x0150e828)) : nullptr;
		if (!init) throw std::runtime_error("NVAPI unavailable");
		control = reinterpret_cast<depth::Control>(query(0x92f9d80d));
		id = reinterpret_cast<Id>(query(0xae457190));
		gpu = reinterpret_cast<Gpu>(query(0x9ea74659));
		get = reinterpret_cast<Get>(query(0x932ac8fb));
		set = reinterpret_cast<Set>(query(0xdf0dfcdd));
		unload = reinterpret_cast<Simple>(query(0xd22bdd7e));
		if (!id || !gpu || !get || !set || !unload || init()) throw std::runtime_error("Driver unavailable");
	}
	~Driver() { unload(); }
};

std::wstring Key(const Source& output)
{
	if (!output.nvidia || output.identity.empty() || output.identity.front() == L':') return {};
	const auto keys = night::DisplayKeys(output.identity);
	return keys.size() == 1 ? *keys.begin() : L"";
}

std::wstring Setting(const Source& output)
{
	const auto key = Key(output);
	return key.empty() ? key : key + (output.hdr ? L"H" : L"S");
}

const Source* Selected()
{
	const int i = SelectedSourceIndex();
	return i >= 0 && static_cast<size_t>(i) < display_sources.size() ? &display_sources[i] : nullptr;
}

struct Device
{
	Driver& api;
	Source output;
	UINT id = 0;
	void* gpu = nullptr;

	Device(Driver& driver, const Source& source) : api(driver), output(source)
	{
		char name[64] {};
		if (Key(source).empty() || !WideCharToMultiByte(CP_UTF8, 0, source.name.c_str(), -1, name, sizeof(name), nullptr, nullptr) ||
			api.id(name, &id) || api.gpu(id, &gpu) || !gpu) throw std::runtime_error("No NVIDIA display");
	}

	dither::Reading Read() const
	{
		dither::Reading result;
		if (api.get(id, &result) || result.mode.state > 2 ||
			(result.mode.state == 1 && (result.mode.bits > 2 || result.mode.type > 4)))
			throw std::runtime_error("Cannot read NVIDIA dithering");
		return result;
	}

	void Write(dither::Mode mode) const
	{
		// Check the physical target immediately before writing. Windows can reuse DISPLAY numbers.
		const auto outputs = live::ActiveOutputs();
		for (const auto& now : outputs)
		{
			if (output.name != now.name || output.identity != now.identity) continue;
			const Device verified(api, now);
			if (verified.id != id || verified.gpu != gpu) break;
			diagnostics::Record("Dither state=", mode.state, " depth=", mode.bits, " type=", mode.type);
			if (api.set(gpu, id, mode.state, mode.bits, mode.type)) throw std::runtime_error("Driver rejected dithering");
			return;
		}
		throw std::runtime_error("Display changed");
	}
};

std::map<std::wstring, dither::Session> sessions;
std::map<std::wstring, std::wstring> issues;
std::set<std::wstring> external_changes;
bool dirty = true;
bool sample_needed = true;
std::wstring sampled_display;
int sampled_mode = -1;

void YieldToExternalChange(const std::wstring& key)
{
	external_changes.insert(key);
	sessions.erase(key);
	issues[key] = L"Changed elsewhere. Switch off and on.";
}
struct Comparison
{
	HANDLE process = nullptr;
	DWORD pid = 0;
	ULONGLONG deadline = 0;
	Source output;
	dither::Session session;
	UINT supported = 0;
	int shown = -1;
} test;

std::unique_ptr<Driver> driver;
Device Open(const Source& output)
{
	if (!driver) driver = std::make_unique<Driver>();
	return Device(*driver, output);
}

bool Powered()
{
	return corrections_requested && !power_suspended && !hdr_pending &&
		profile_action != applications::Action::Disable && !is_closing;
}

void Save(const std::wstring& key, dither::Config value)
{
	if (key.empty()) return;
	const auto old = dither_configs[key];
	dither_configs[key] = value;
	if (!render_only && !PersistPresetChoices())
	{
		dither_configs[key] = old;
		issues[key.substr(0, 16)] = L"Could not save this mode.";
		sample_needed = true;
		return;
	}
	dirty = true;
	issues.erase(key.substr(0, 16));
	external_changes.erase(key.substr(0, 16));
}

void SyncOutput(const Source& output, bool power)
{
	const auto key = Key(output);
	if (key.empty() || (test.process && Key(test.output) == key)) return;
	const auto entry = dither_configs.find(Setting(output));
	const bool wanted = power && entry != dither_configs.end() && entry->second.enabled;
	if (external_changes.count(key) || (!wanted && !sessions.count(key))) return;
	auto& session = sessions[key];
	try
	{
		auto device = Open(output);
		if (!wanted)
			session.Restore(device);
		else if (!session.Apply(device, entry->second.index))
		{
			YieldToExternalChange(key);
			return;
		}
		issues.erase(key);
	}
	catch (const std::exception& e)
	{
		diagnostics::Record("Dither update failed ", e.what());
		issues[key] = wanted ? L"NVIDIA could not apply this mode." :
			L"Check your NVIDIA settings.";
	}
	if (!session.owned) sessions.erase(key);
}
}

namespace
{
struct DepthDevice
{
	Driver api;
	Device device;

	explicit DepthDevice(const Source& source) : device(api, source)
	{
		if (!api.control || !source.supported) throw std::runtime_error("No output depth control");
	}

	void Verify() const
	{
		for (const auto& now : live::ActiveOutputs())
			if (now.identity == device.output.identity && now.name == device.output.name &&
			    now.supported && Device(device.api, now).id == device.id) return;
		throw std::runtime_error("Display changed");
	}

	depth::Signal Read() const
	{
		Verify();
		depth::Signal current;
		if (api.control(device.id, &current) || !depth::Valid(current))
			throw std::runtime_error("Unknown signal");
		return current;
	}

	void Apply(depth::Signal signal) const
	{
		Verify();
		signal.command = 2;
		if (api.control(device.id, &signal)) throw std::runtime_error("Depth request failed");
	}
};

struct DepthHandle
{
	HANDLE value = nullptr;
	~DepthHandle() { if (value) CloseHandle(value); }
	DepthHandle(const DepthHandle&) = delete;
	DepthHandle& operator=(const DepthHandle&) = delete;
	explicit DepthHandle(HANDLE handle) : value(handle) {}
};

struct DepthEvents
{
	DepthHandle ready, keep, revert;
	DepthEvents(const std::wstring& token, bool create)
		: ready(Event(token + L"-ready", create)), keep(Event(token + L"-keep", create)),
		  revert(Event(token + L"-revert", create)) {}

	static HANDLE Event(const std::wstring& name, bool create)
	{
		HANDLE handle = create ? CreateEventW(nullptr, TRUE, FALSE, name.c_str()) :
			OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, name.c_str());
		if (handle && create && GetLastError() == ERROR_ALREADY_EXISTS)
		{
			CloseHandle(handle);
			handle = nullptr;
		}
		if (!handle) throw std::runtime_error("Cannot prepare depth recovery");
		return handle;
	}
};

bool ConfirmDepth(HWND owner, UINT bpc)
{
	const std::wstring title = L"Keep " + std::to_wstring(depth::bits[bpc]) + L" bpc?";
	ui::Prompt prompt { title.c_str(), L"Keep only if the picture looks stable. The previous setting returns automatically after 20 seconds.",
	                   L"Revert", L"Keep", {}, 0, 20000 };
	return ui::Ask(owner, prompt);
}

int PickDepth(const DepthDevice& display, const depth::Signal& original)
{
	constexpr const wchar_t* labels[] { L"Driver auto", L"6 bpc", L"8 bpc", L"10 bpc", L"12 bpc", L"16 bpc" };
	const auto title = display.device.output.label + L" - " + std::to_wstring(depth::bits[original.bpc]) + L" bpc";
	ui::Prompt prompt { title.c_str(),
		L"Output depth sets the bits per color sent by NVIDIA. Dithering is separate. The screen may go blank during the test. "
		L"Changes you keep stay active after MonitorMage closes.", L"Cancel", L"Try for 20 seconds" };
	std::vector<int> options;
	const UINT current = original.policy ? 0 : original.bpc;
	for (UINT i = 0; i < std::size(labels); ++i)
	{
		if (current != i && !depth::Supported(display.api.control, display.device.id, depth::Request(original, i))) continue;
		if (current == i) prompt.selected = static_cast<int>(options.size());
		options.push_back(static_cast<int>(i));
		prompt.choices.push_back(labels[i]);
	}
	const int initial = prompt.selected;
	if (!ui::Ask(main_window, prompt) || prompt.selected == initial || prompt.selected < 0) return -1;
	return options.at(prompt.selected);
}
}

// The helper captures its own baseline before the editor may change the link.
// A crash, hung editor or missed confirmation all lead to the same rollback.
int DepthGuard(const wchar_t* token, const wchar_t* key, DWORD parent)
{
	try
	{
		DepthHandle process(OpenProcess(SYNCHRONIZE, FALSE, parent));
		if (!process.value || !parent) return 1;
		DepthEvents events(token, false);
		for (const auto& source : live::ActiveOutputs())
		{
			if (Setting(source).empty() || Setting(source) != key) continue;
			DepthDevice display(source);
			const auto original = display.Read();
			if (!SetEvent(events.ready.value)) return 1;
			HANDLE handles[] { events.keep.value, events.revert.value, process.value };
			if (WaitForMultipleObjects(3, handles, FALSE, 30000) == WAIT_OBJECT_0) return 0;
			return depth::Restore(display, original, [](DWORD ms) { Sleep(ms); }) ? 0 : 2;
		}
	}
	catch (const std::exception&) {}
	return 1;
}

void ChooseOutputDepth()
{
	if (render_only || test.process || !Selected() || Key(*Selected()).empty()) return;
	try
	{
		DepthDevice display(*Selected());
		const auto original = display.Read();
		const int choice = PickDepth(display, original);
		if (choice < 0) return;
		const auto request = depth::Request(original, choice);
		if (!depth::Matches(display.Read(), original) || !depth::Supported(display.api.control, display.device.id, request))
			throw std::runtime_error("Output unavailable");
		const auto pid = std::to_wstring(GetCurrentProcessId());
		const auto token = L"Local\\MonitorMageDepth-" + pid + L"-" + std::to_wstring(GetTickCount64());
		DepthEvents events(token, true);
		const auto exe = app_settings::ExecutablePath();
		auto cmd = L"\"" + exe.wstring() + L"\" --depth-guard " + token + L" " + Setting(display.device.output) + L" " + pid;
		STARTUPINFOW startup { sizeof(startup) };
		startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
		PROCESS_INFORMATION process {};
		if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
			throw std::runtime_error("Cannot start recovery");
		DepthHandle child(process.hProcess), thread(process.hThread);
		HANDLE waiting[] { events.ready.value, child.value };
		bool keep = false, verified = false;
		try
		{
			if (WaitForMultipleObjects(2, waiting, FALSE, 5000) == WAIT_OBJECT_0 &&
			    WaitForSingleObject(child.value, 0) == WAIT_TIMEOUT && depth::Matches(display.Read(), original))
			{
				display.Apply(request);
				Sleep(900);
				const auto actual = display.Read();
				verified = depth::Matches(actual, request);
				if (verified && ConfirmDepth(main_window, actual.bpc))
					keep = depth::Matches(display.Read(), actual);
			}
		}
		catch (const std::exception& error) { diagnostics::Record("Depth trial: ", error.what()); }
		SetEvent(keep ? events.keep.value : events.revert.value);
		DWORD result = 1;
		if (WaitForSingleObject(child.value, 8000) != WAIT_OBJECT_0 ||
		    !GetExitCodeProcess(child.value, &result) || result ||
		    !depth::Matches(display.Read(), keep ? request : original))
			throw std::runtime_error("Depth verification failed");
		if (!verified)
			ui::Notice(main_window, L"Output depth", L"That depth did not work. Your previous setting is back.");
	}
	catch (const std::exception& error)
	{
		diagnostics::Record("Output depth: ", error.what());
		ui::Notice(main_window, L"Output depth", L"Could not confirm the output depth. Check the display in NVIDIA Control Panel.");
	}
}

void DitherDisplayChanged() { dirty = true; }

void SyncDithering()
{
	static bool previous = false;
	const bool power = Powered();
	if (test.process && previous && !power) PollDitherTest(true);
	if (render_only || (!dirty && power == previous)) return;
	dirty = false;
	sample_needed = true;
	previous = power;
	if (dither_configs.empty() && sessions.empty()) return;
	for (const auto& output : display_sources) SyncOutput(output, power);
	if (sessions.empty() && !test.process) driver.reset();
}

bool AnyDithering()
{
	if (sessions.empty() || !Powered()) return false;
	for (const auto& output : display_sources)
	{
		const auto key = Key(output);
		if (sessions.count(key) && !issues.count(key)) return true;
	}
	return false;
}

dither::Config SelectedDither()
{
	const auto* output = Selected();
	if (output)
	{
		const auto at = dither_configs.find(Setting(*output));
		if (at != dither_configs.end()) return at->second;
	}
	return {};
}

bool DitherActive()
{
	const auto* output = Selected();
	if (!output || !Powered()) return false;
	const auto key = Key(*output);
	return sessions.count(key) && !issues.count(key) && SelectedDither().enabled;
}

void ChangeDither(int command)
{
	const auto* output = Selected();
	if (!output || test.process) return;
	auto config = SelectedDither();
	if (command == ID_DITHER_MODE)
	{
		const int index = static_cast<int>(SendMessageW(dither_mode, CB_GETCURSEL, 0, 0));
		if (index < 0 || index >= dither::MODE_COUNT) return;
		config.index = index;
	}
	else if (command == ID_RESET) config.index = dither::DEFAULT_MODE;
	else config.enabled = !config.enabled;
	Save(Setting(*output), config);
	RefreshInterface();
}

// Read only while the user is looking at this page. Never change session
// ownership or reapply a mode just because another program changed it.
void SampleDitherStatus()
{
	const auto* output = Selected();
	if (render_only || is_closing || settings_page || selected_effect != effect::Dithering ||
	    test.process || !IsWindowVisible(main_window) || IsIconic(main_window) || !output || Key(*output).empty())
	{
		KillTimer(main_window, TIMER_DITHER_STATUS);
		sampled_display.clear();
		if (sessions.empty() && !test.process) driver.reset();
		return;
	}
	int actual = -1;
	try
	{
		actual = dither::ModeIndex(Open(*output).Read().mode);
	}
	catch (const std::exception&) {}
	const auto display = Setting(*output);
	if (sampled_display != display || sampled_mode != actual || sample_needed)
	{
		diagnostics::Record("Dither selected=", SelectedDither().index, " readback=", actual);
		sampled_display = display;
		sampled_mode = actual;
		sample_needed = false;
		RefreshGradientFrame();
	}
	auto text = dither::CurrentStatus(actual, SelectedDither(), Powered());
	const auto issue = issues.find(Key(*output));
	if (issue != issues.end()) text += L"\n" + issue->second;
	else
	{
		MONITORINFOEXW monitor {};
		monitor.cbSize = sizeof(monitor);
		if (GetMonitorInfoW(MonitorFromWindow(curve_canvas, MONITOR_DEFAULTTONEAREST), &monitor) &&
		    _wcsicmp(monitor.szDevice, output->name.c_str()) != 0)
			text += L"\nMove the preview to the selected display.";
	}
	SetTextIfChanged(dither_note, text.c_str());
}

void RefreshDither()
{
	const bool visible = !settings_page && selected_effect == effect::Dithering;
	for (auto control : { dither_label, compare_label, dither_mode, dither_other, dither_test, dither_blind, dither_note, output_depth })
		SetControlVisible(control, visible);
	SetControlEnabled(reset_button, !visible || (Selected() && !Key(*Selected()).empty() && !test.process));
	if (!visible)
	{
		if (!sampled_display.empty())
		{
			KillTimer(main_window, TIMER_DITHER_STATUS);
			sampled_display.clear();
			if (sessions.empty() && !test.process) driver.reset();
		}
		return;
	}
	const auto* output = Selected();
	const auto key = output ? Key(*output) : L"";
	const bool available = !key.empty() && !test.process;
	for (auto control : { dither_mode, dither_other, dither_test, dither_blind, output_depth, selected_effect_toggle })
		SetControlEnabled(control, available);
	const int mode = SelectedDither().index;
	if (SendMessageW(dither_mode, CB_GETCURSEL, 0, 0) != mode) SendMessageW(dither_mode, CB_SETCURSEL, mode, 0);
	const int other = static_cast<int>(SendMessageW(dither_other, CB_GETCURSEL, 0, 0));
	if (other < 0 || other == mode) SendMessageW(dither_other, CB_SETCURSEL, mode == 0 ? 2 : 0, 0);
	if (!available || render_only)
	{
		KillTimer(main_window, TIMER_DITHER_STATUS);
		sampled_display.clear();
		SetTextIfChanged(dither_note, test.process ? L"Comparison running" :
			!output || !output->nvidia ? L"Requires an NVIDIA display." :
			key.empty() ? L"Use one display or Extend mode." : L"Current mode unavailable.");
	}
	else if (sample_needed || sampled_display != Setting(*output))
	{
		SetTimer(main_window, TIMER_DITHER_STATUS, 1500, nullptr);
		// WM_SHOWWINDOW runs before IsWindowVisible becomes true.
		if (IsWindowVisible(main_window) && !IsIconic(main_window)) SampleDitherStatus();
	}
}

// The renderer never writes to the driver. Its exit code is a proposal to keep
// the last verified mode. The editor owns rollback even if the viewer crashes.
void StartDitherTest(bool blind)
{
	const auto* output = Selected();
	if (render_only || !output || test.process || Key(*output).empty()) return;
	const auto index = SelectedDither().index;
	const int other = static_cast<int>(SendMessageW(dither_other, CB_GETCURSEL, 0, 0));
	try
	{
		const auto reading = Open(*output).Read();
		const auto mask = dither::Supported(reading);
		if (!(mask & (1u << index)) || (blind && (other < 0 || other >= dither::MODE_COUNT ||
			other == index || !(mask & (1u << other)))))
		{
			ui::Notice(main_window, L"Display Tests", L"Choose different modes supported by this driver.");
			return;
		}
		auto exe = app_settings::ExecutablePath().parent_path() / L"MonitorMage Display Tests.exe";
		auto cmd = L"\"" + exe.wstring() + L"\" --test " + std::to_wstring(reinterpret_cast<UINT_PTR>(main_window)) +
			L" " + output->name + L" " + std::to_wstring(index) + L" " + std::to_wstring(blind ? other : -1) +
			L" " + std::to_wstring(mask) + L" " + std::to_wstring(output->hdr ? 1 : 0);
		test.output = *output;
		test.supported = mask;
		STARTUPINFOW startup { sizeof(startup) };
		startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
		PROCESS_INFORMATION process {};
		if (!SetTimer(main_window, TIMER_DITHER, 200, nullptr)) throw std::runtime_error("Timer unavailable");
		if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
		{
			KillTimer(main_window, TIMER_DITHER);
			ui::Notice(main_window, L"Display Tests", L"Put MonitorMage Display Tests.exe next to MonitorMage.exe.");
			return;
		}
		CloseHandle(process.hThread);
		test.pid = process.dwProcessId;
		test.process = process.hProcess;
		test.deadline = GetTickCount64() + 185000;
		AllowSetForegroundWindow(test.pid);
		RefreshInterface();
	}
	catch (const std::exception&)
	{
		ui::Notice(main_window, L"Display Tests", L"Could not read NVIDIA dithering for this display.");
	}
}

LRESULT PreviewDither(WPARAM requested, LPARAM pid)
{
	if (!test.process || pid != test.pid || requested >= dither::MODE_COUNT ||
		!(test.supported & (1u << requested)) || GetTickCount64() >= test.deadline ||
		WaitForSingleObject(test.process, 0) != WAIT_TIMEOUT) return 0;
	try
	{
		auto device = Open(test.output);
		if (!test.session.Apply(device, static_cast<int>(requested)))
		{
			YieldToExternalChange(Key(test.output));
			return 0;
		}
		test.shown = static_cast<int>(requested);
		return 1;
	}
	catch (const std::exception& error)
	{
		diagnostics::Record("Dither test failed ", error.what());
		return 0;
	}
}

void PollDitherTest(bool cancel)
{
	if (!test.process) return;
	const bool finished = WaitForSingleObject(test.process, 0) == WAIT_OBJECT_0;
	if (!cancel && !finished && GetTickCount64() < test.deadline) return;
	KillTimer(main_window, TIMER_DITHER);
	DWORD result = 0;
	if (!cancel && finished) GetExitCodeProcess(test.process, &result);
	CloseHandle(test.process);
	test.process = nullptr;
	dirty = true;
	const auto key = Key(test.output);
	try
	{
		if (test.session.owned)
		{
			auto device = Open(test.output);
			if (!dither::Same(device.Read().mode, test.session.last))
				YieldToExternalChange(key);
			else
				test.session.Restore(device);
		}
		if (!external_changes.count(key) && test.shown >= 0 && result == dither::KEEP + test.shown)
			Save(Setting(test.output), { true, test.shown });
		else if (result != 0 && !external_changes.count(key))
			issues[key] = L"Test interrupted. Check the display and the selected mode.";
	}
	catch (const std::exception&)
	{
		issues[key] = L"Check this monitor's dithering. Restoration could not be verified.";
	}
	test = {};
	if (!cancel) RefreshInterface();
}

void StopDithering()
{
	PollDitherTest(true);
	dirty = true;
	SyncDithering();
}
}

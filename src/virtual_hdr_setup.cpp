// Standalone Virtual HDR Setup. The tray app never requests elevation.
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <ktmw32.h>
#include <wbemidl.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <iostream>
#include <fstream>
#include "virtual_hdr_registry.h"
#include "app_version.h"

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace
{
using namespace virtual_hdr;
using Microsoft::WRL::ComPtr;
constexpr auto TITLE = L"MonitorMage - Virtual HDR Setup " MONITORMAGE_VERSION_W;
constexpr auto ROOT = L"SYSTEM\\CurrentControlSet\\Enum\\";
constexpr auto PARAMETERS = L"\\Device Parameters";

std::wstring Wide(const std::exception& e)
{
	const std::string message(e.what());
	return { message.begin(), message.end() };
}

struct Text
{
	BSTR value;
	explicit Text(const wchar_t* text) : value(SysAllocString(text)) {}
	~Text() { SysFreeString(value); }
	operator BSTR() const { return value; }
};
struct Value : VARIANT
{
	Value() { VariantInit(this); }
	~Value() { VariantClear(this); }
};

void Require(HRESULT result)
{
	if (FAILED(result)) throw std::runtime_error("Windows could not read this monitor's full description.");
}

Edid ReadMonitor(const std::wstring& instance)
{
	ComPtr<IWbemLocator> locator;
	ComPtr<IWbemServices> service;
	Require(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator)));
	Require(locator->ConnectServer(Text(L"ROOT\\WMI"), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &service));
	Require(CoSetProxyBlanket(service.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
	                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE));
	const Text type(L"WmiMonitorDescriptorMethods"), method(L"WmiGetMonitorRawEEdidV1Block");
	ComPtr<IWbemClassObject> descriptor, parameters;
	Require(service->GetObject(type, 0, nullptr, &descriptor, nullptr));
	Require(descriptor->GetMethod(method, 0, &parameters, nullptr));
	ComPtr<IEnumWbemClassObject> monitors;
	Require(service->CreateInstanceEnum(type, WBEM_FLAG_FORWARD_ONLY, nullptr, &monitors));
	const auto id = instance + L"_0";
	Edid data {};
	for (;;)
	{
		ComPtr<IWbemClassObject> monitor;
		ULONG count = 0;
		Require(monitors->Next(3000, 1, &monitor, &count));
		if (!count) throw std::runtime_error("Windows could not match this connection to a monitor.");
		Value name, path;
		Require(monitor->Get(L"InstanceName", 0, &name, nullptr, nullptr));
		if (name.vt != VT_BSTR || _wcsicmp(name.bstrVal, id.c_str())) continue;
		Require(monitor->Get(L"__PATH", 0, &path, nullptr, nullptr));
		if (path.vt != VT_BSTR) throw std::runtime_error("Missing monitor path.");
		for (BYTE i = 0; i < 2; ++i)
		{
			ComPtr<IWbemClassObject> input, output;
			Require(parameters->SpawnInstance(0, &input));
			Value block, bytes;
			block.vt = VT_UI1;
			block.bVal = i;
			Require(input->Put(L"BlockId", 0, &block, 0));
			Require(service->ExecMethod(path.bstrVal, method, 0, nullptr, input.Get(), &output, nullptr));
			Require(output->Get(L"BlockContent", 0, &bytes, nullptr, nullptr));
			if (bytes.vt != (VT_ARRAY | VT_UI1) || !bytes.parray || bytes.parray->cDims != 1 ||
			    bytes.parray->rgsabound[0].cElements != 128) throw std::runtime_error("Incomplete monitor description.");
			void* raw = nullptr;
			Require(SafeArrayAccessData(bytes.parray, &raw));
			memcpy(data.data() + 128 * i, raw, 128);
			SafeArrayUnaccessData(bytes.parray);
		}
		return data;
	}
}

struct Transaction
{
	HANDLE value = CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr);
	~Transaction() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

enum class Action { None, Install, Remove, Legacy };
struct Display
{
	std::wstring instance, name, note;
	Action action = Action::None;
	Edid original {}, candidate {};
	bool hdr = false;
	std::wstring Token() const
	{
		const auto text = instance + std::to_wstring(static_cast<int>(action)) + Hash(candidate.data(), candidate.size());
		return Hash(text.data(), text.size() * sizeof(wchar_t));
	}
};

void Inspect(Display& display, bool hdrSupported)
{
	Key device, existing;
	Check(RegOpenKeyExW(HKEY_LOCAL_MACHINE, (ROOT + display.instance + PARAMETERS).c_str(), 0, KEY_READ, &device.value));
	const bool saved = Read(device.value, BACKUP, display.original.data(), 256);
	const auto status = RegOpenKeyExW(device.value, L"EDID_OVERRIDE", 0, KEY_READ, &existing.value);
	if (status == ERROR_FILE_NOT_FOUND)
	{
		if (saved) throw std::runtime_error("An earlier backup exists. Setup will leave it in place.");
		if (hdrSupported || display.hdr) throw std::runtime_error("Windows already supports HDR here.");
		display.original = ReadMonitor(display.instance);
		display.candidate = Prepare(display.original);
		if (!CheckBase(device.value, display.original)) throw std::runtime_error("The monitor identity changed.");
		display.note = L"Ready for an experimental Virtual HDR test.";
		display.action = Action::Install;
		return;
	}
	Check(status);
	if (!Existing(existing.value, display.candidate) || !CheckBase(device.value, display.candidate))
		throw std::runtime_error("An existing monitor override is protected.");
	if (saved && Prepare(display.original) == display.candidate)
		display.action = Action::Remove;
	else if (!saved && IsTrial(display.candidate))
		display.action = Action::Legacy;
	else
		throw std::runtime_error("Another monitor override is protected.");
	display.note = display.action == Action::Legacy ? L"Virtual HDR installed (original Samsung test)." : L"Virtual HDR installed.";
	if (display.hdr) display.note += L" Turn Windows HDR off before removal.";
	else if (!hdrSupported) display.note += L" Restart Windows to reload the display driver.";
}

std::vector<Display> Scan()
{
	UINT32 pathCount = 0, modeCount = 0;
	Check(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount));
	std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
	std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
	Check(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr));
	paths.resize(pathCount);
	std::vector<Display> result;
	for (const auto& path : paths)
	{
		const auto& t = path.targetInfo;
		const auto& s = path.sourceInfo;
		DISPLAYCONFIG_TARGET_DEVICE_NAME target {};
		target.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), t.adapterId, t.id };
		Check(DisplayConfigGetDeviceInfo(&target.header));
		DISPLAYCONFIG_SOURCE_DEVICE_NAME source {};
		source.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source), s.adapterId, s.id };
		Check(DisplayConfigGetDeviceInfo(&source.header));
		DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color {};
		color.header = { DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(color), t.adapterId, t.id };
		const auto known = DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS;
		Display d;
		d.hdr = known && color.advancedColorEnabled;
		d.name = target.monitorFriendlyDeviceName;
		const bool dp = t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL;
		d.name += dp ? L" DP" : t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI ? L" HDMI" : L"";
		d.name += L"  (" + std::wstring(source.viewGdiDeviceName).substr(4) + L")";
		const std::wstring raw = target.monitorDevicePath;
		const auto end = raw.find(L"#{");
		const bool clone = std::count_if(paths.begin(), paths.end(), [&](const auto& other)
		{
			const auto& a = other.sourceInfo;
			return a.id == s.id && a.adapterId.HighPart == s.adapterId.HighPart && a.adapterId.LowPart == s.adapterId.LowPart;
		}) > 1;
		bool nvidia = false;
		for (DWORD i = 0;; ++i)
		{
			DISPLAY_DEVICEW adapter {};
			adapter.cb = sizeof(adapter);
			if (!EnumDisplayDevicesW(nullptr, i, &adapter, 0)) break;
			if (!_wcsicmp(adapter.DeviceName, source.viewGdiDeviceName))
				nvidia = wcsstr(adapter.DeviceString, L"NVIDIA") != nullptr;
		}
		if (!dp || !nvidia) d.note = L"Setup currently supports NVIDIA DisplayPort only.";
		else if (!known || raw.find(L"\\\\?\\DISPLAY#") != 0 || end == raw.npos)
			d.note = L"Windows could not identify this connection.";
		else
		{
			d.instance = raw.substr(4, end - 4);
			std::replace(d.instance.begin(), d.instance.end(), L'#', L'\\');
			try
			{
				Inspect(d, color.advancedColorSupported != 0);
				if (clone && d.action == Action::Install)
				{
					d.action = Action::None;
					d.note = L"Use Extend mode or a single screen before setup.";
				}
			}
			catch (const std::exception& e)
			{
				d.action = Action::None;
				d.note = Wide(e);
			}
		}
		if (known) d.name += d.hdr ? L"    HDR on" : L"    HDR off";
		result.push_back(d);
	}
	return result;
}

void Change(HKEY root, const std::wstring& path, const Display& d)
{
	if (d.hdr || d.action == Action::None) throw std::runtime_error("Turn Windows HDR off first.");
	Transaction tx;
	if (tx.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot start a reversible update.");
	{
		Key device, overrideKey;
		Check(RegOpenKeyTransactedW(root, path.c_str(), 0, KEY_READ | KEY_WRITE, &device.value, tx.value, nullptr));
		Edid saved {};
		const bool backup = Read(device.value, BACKUP, saved.data(), 256);
		if (!CheckBase(device.value, d.candidate)) throw std::runtime_error("The display changed. Open Setup again.");
		if (d.action == Action::Install)
		{
			if (backup || Prepare(d.original) != d.candidate) throw std::runtime_error("Invalid setup state.");
			DWORD created = 0;
			Check(RegCreateKeyTransactedW(device.value, L"EDID_OVERRIDE", 0, nullptr, 0, KEY_READ | KEY_WRITE,
			                              nullptr, &overrideKey.value, &created, tx.value, nullptr));
			if (created != REG_CREATED_NEW_KEY) throw std::runtime_error("An existing override is protected.");
			Check(RegSetValueExW(device.value, BACKUP, 0, REG_BINARY, d.original.data(), 256));
			Check(RegSetValueExW(overrideKey.value, L"0", 0, REG_BINARY, d.candidate.data(), 128));
			Check(RegSetValueExW(overrideKey.value, L"1", 0, REG_BINARY, d.candidate.data() + 128, 128));
			Edid readback {};
			if (!Existing(overrideKey.value, readback) || readback != d.candidate ||
			    !Read(device.value, BACKUP, saved.data(), 256) || saved != d.original)
				throw std::runtime_error("Windows did not confirm both blocks and the backup.");
		}
		else
		{
			Check(RegOpenKeyTransactedW(device.value, L"EDID_OVERRIDE", 0, KEY_READ, &overrideKey.value, tx.value, nullptr));
			Edid current {};
			if (!Existing(overrideKey.value, current) || current != d.candidate ||
			    !(backup ? d.action == Action::Remove && Prepare(saved) == current :
			               d.action == Action::Legacy && IsTrial(current)))
				throw std::runtime_error("The monitor settings changed. Removal cancelled.");
			Check(RegDeleteKeyTransactedW(device.value, L"EDID_OVERRIDE", 0, 0, tx.value, nullptr));
			if (backup) Check(RegDeleteValueW(device.value, BACKUP));
		}
	}
	Check(CommitTransaction(tx.value) ? ERROR_SUCCESS : GetLastError());
}

const wchar_t* STEPS = L"1. In MonitorMage, select the SDR screen and choose Corrections > HDR to SDR.\n"
	L"2. Start with sRGB. Enable the correction and master power.\n"
	L"3. Turn on Windows HDR with the sun button. Use the same button to return to SDR.\n\n"
	L"Use only one conversion. If you already use the test color profile or a ReShade HDR to SDR shader, "
	L"leave the MonitorMage correction off until you remove the other conversion.";

int Dialog(const wchar_t* heading, const std::wstring& message, const std::vector<std::wstring>& labels)
{
	std::vector<TASKDIALOG_BUTTON> buttons;
	for (const auto& text : labels) buttons.push_back({ 100 + static_cast<int>(buttons.size()), text.c_str() });
	TASKDIALOGCONFIG config { sizeof(config) };
	config.pszWindowTitle = TITLE;
	config.pszMainInstruction = heading;
	config.pszContent = message.c_str();
	config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
	config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
	config.nDefaultButton = IDCANCEL;
	config.cButtons = static_cast<UINT>(buttons.size());
	config.pButtons = buttons.data();
	int choice = IDCANCEL;
	if (FAILED(TaskDialogIndirect(&config, &choice, nullptr, nullptr))) throw std::runtime_error("Cannot open setup.");
	return choice - 100;
}

void Confirm(const std::wstring& token)
{
	for (const auto& d : Scan())
	{
		if (d.action == Action::None || d.hdr || d.Token() != token) continue;
		const bool install = d.action == Action::Install;
		std::wstring message = d.name + L"\n\n";
		message += install ?
			L"Windows will offer HDR on this SDR monitor. This cannot increase its physical brightness. "
			L"The image may look washed out or go black. Keep another usable display available for recovery.\n\n"
			L"Setup will save the original description and add a two-block override for this connection only." :
			L"Setup will remove only the matching Virtual HDR override for this connection. The monitor will use its original description.";
		message += L"\n\nRestart Windows afterwards. Setup will not restart the computer for you.";
		if (Dialog(install ? L"Install Virtual HDR?" : L"Remove Virtual HDR?", message,
		           { install ? L"Install on this screen" : L"Remove from this screen" }) != 0) return;
		// Check the device again after the user has read the confirmation.
		for (const auto& latest : Scan())
		{
			if (latest.hdr || latest.action != d.action || latest.Token() != token) continue;
			Change(HKEY_LOCAL_MACHINE, ROOT + latest.instance + PARAMETERS, latest);
			std::wstring next = L"Save your work and restart Windows to reload the display driver.";
			if (install) next += std::wstring(L"\n\nAfter restarting\n\n") + STEPS;
			MessageBoxW(nullptr, next.c_str(), install ? L"Virtual HDR installed" : L"Virtual HDR removed", MB_OK | MB_ICONINFORMATION);
			return;
		}
	}
	throw std::runtime_error("The display configuration changed. Open Setup again.");
}

void Setup()
{
	for (;;)
	{
		const auto displays = Scan();
		std::vector<std::wstring> labels;
		for (const auto& d : displays) labels.push_back(d.name + L"\n" + d.note);
		labels.push_back(L"Read the setup and recovery guide\nIncludes manual CRU steps for custom resolutions.");
		const int index = Dialog(L"Virtual HDR for SDR monitors", L"Choose a screen to check setup or undo it. "
			L"Only the Samsung U28E590 on NVIDIA DisplayPort has been tested. Other compatible screens are experimental.", labels);
		if (index < 0) return;
		if (static_cast<size_t>(index) == displays.size())
		{
			wchar_t file[32768] {}, system[MAX_PATH] {};
			const auto length = GetModuleFileNameW(nullptr, file, 32768);
			if (!length || length >= 32768 || !GetSystemDirectoryW(system, MAX_PATH))
				throw std::runtime_error("Open VIRTUAL_HDR.txt in the MonitorMage folder.");
			const std::wstring exe(file);
			const auto guide = exe.substr(0, exe.rfind(L'\\') + 1) + L"VIRTUAL_HDR.txt";
			const auto editor = std::wstring(system) + L"\\notepad.exe";
			const auto quoted = L"\"" + guide + L"\"";
			if (GetFileAttributesW(guide.c_str()) == INVALID_FILE_ATTRIBUTES ||
			    reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", editor.c_str(), quoted.c_str(), nullptr, SW_SHOWNORMAL)) <= 32)
				MessageBoxW(nullptr, L"Open VIRTUAL_HDR.txt in the MonitorMage folder.", TITLE, MB_ICONINFORMATION);
			continue;
		}
		const auto& d = displays[index];
		const bool install = d.action == Action::Install;
		if (d.action == Action::None || d.hdr)
		{
			auto message = d.note;
			if (d.action != Action::None) message += std::wstring(L"\n\n") + STEPS;
			MessageBoxW(nullptr, message.c_str(), d.name.c_str(), MB_OK | MB_ICONINFORMATION);
			continue;
		}
		std::wstring details = d.note;
		if (!install) details += std::wstring(L"\n\n") + STEPS;
		details += L"\n\nChanging this screen's setup requires administrator access. You can review the change before applying it.";
		if (Dialog(d.name.c_str(), details, { install ? L"Review installation" : L"Review removal" }) != 0) continue;
		wchar_t exe[32768] {};
		const auto length = GetModuleFileNameW(nullptr, exe, 32768);
		if (!length || length >= 32768) throw std::runtime_error("Cannot find Setup.");
		const auto args = L"--review " + d.Token();
		if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", exe, args.c_str(), nullptr, SW_SHOWNORMAL)) <= 32)
		{
			if (GetLastError() == ERROR_CANCELLED) continue;
			throw std::runtime_error("Could not start administrator review.");
		}
		return;
	}
}

#ifdef VIRTUAL_HDR_TEST
void Expect(bool ok)
{
	if (!ok) throw std::runtime_error("Virtual HDR check failed");
}

template<class F> void Rejects(F test)
{
	try { test(); }
	catch (const std::exception&) { return; }
	throw std::runtime_error("Unexpected acceptance");
}

Edid Fixture()
{
	Edid data { 0, 255, 255, 255, 255, 255, 255, 0 };
	data[18] = 1;
	data[19] = 4;
	data[20] = 0xb5;
	data[126] = 1;
	data[128] = 2;
	data[129] = 3;
	data[130] = 6;
	data[132] = 0x41;
	data[133] = 16;
	data[134] = 42;
	for (int i = 0; i < 127; ++i)
	{
		data[127] -= data[i];
		data[255] -= data[i + 128];
	}
	return data;
}

void MathTest()
{
	const auto source = Fixture();
	const auto output = Prepare(source);
	Expect(std::equal(source.begin(), source.begin() + 128, output.begin()));
	Expect(output[130] == 14 && output[142] == 42 && ValidBlock(output.data() + 128));
	Rejects([&] { Prepare(output); });
	for (const int offset : { 20, 126, 128, 129, 130, 132, 254 })
	{
		auto bad = source;
		bad[offset] += 10;
		bad[offset < 128 ? 127 : 255] -= 10;
		Rejects([&] { Prepare(bad); });
	}
	auto bad = source;
	bad[40]++;
	Rejects([&] { Prepare(bad); });
}

void RegistryTest()
{
	Display test;
	test.original = Fixture();
	test.candidate = Prepare(test.original);
	test.action = Action::Install;
	const auto path = L"Software\\MonitorMage-VirtualHDR-Test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
	Key device;
	DWORD created = 0;
	Check(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &device.value, &created));
	Expect(created == REG_CREATED_NEW_KEY);
	struct Cleanup
	{
		const std::wstring& path;
		~Cleanup() { RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()); }
	} cleanup { path };
	Check(RegSetValueExW(device.value, L"EDID", 0, REG_BINARY, test.original.data(), 128));
	const auto change = [&] { Change(HKEY_CURRENT_USER, path, test); };
	change();
	Expect(Recognized(device.value));
	Rejects(change);
	test.action = Action::Remove;
	test.hdr = true;
	Rejects(change);
	test.hdr = false;
	{
		Key k;
		Check(RegOpenKeyExW(device.value, L"EDID_OVERRIDE", 0, KEY_ALL_ACCESS, &k.value));
		Edid actual {};
		Expect(Existing(k.value, actual) && actual == test.candidate);
		Check(RegSetValueExW(k.value, L"2", 0, REG_BINARY, actual.data(), 128));
		Expect(!Recognized(device.value));
		Rejects(change);
		Check(RegDeleteValueW(k.value, L"2"));
		Check(RegSetValueExW(k.value, L"1", 0, REG_BINARY, actual.data(), 128));
		Expect(!Recognized(device.value));
		Rejects(change);
		Check(RegSetValueExW(k.value, L"1", 0, REG_BINARY, actual.data() + 128, 128));
	}
	change();
	Edid backup {};
	Key missing;
	Expect(!Read(device.value, BACKUP, backup.data(), 256));
	Expect(RegOpenKeyExW(device.value, L"EDID_OVERRIDE", 0, KEY_READ, &missing.value) == ERROR_FILE_NOT_FOUND);
	Expect(CheckBase(device.value, test.original));
	Expect(!Recognized(device.value));

	// An unrelated override can advertise PQ without a Virtual HDR backup.
	Key other;
	Check(RegCreateKeyExW(device.value, L"EDID_OVERRIDE", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &other.value, nullptr));
	Check(RegSetValueExW(other.value, L"0", 0, REG_BINARY, test.candidate.data(), 128));
	Check(RegSetValueExW(other.value, L"1", 0, REG_BINARY, test.candidate.data() + 128, 128));
	Expect(!Recognized(device.value));
}
#endif
}

#ifdef VIRTUAL_HDR_TEST
int wmain(int argc, wchar_t** argv)
{
	try
	{
		if (argc == 1) MathTest();
		else if (argc == 2 && std::wstring(argv[1]) == L"--registry-test") RegistryTest();
		else if (argc == 2 && std::wstring(argv[1]) == L"--inspect")
		{
			Require(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
			for (const auto& display : Scan())
			{
				std::wcout << display.name << L" " << display.note << L"\n";
				if (display.instance.empty()) continue;
				const auto raw = ReadMonitor(display.instance);
				std::wcout << L"Live monitor SHA256 " << Hash(raw.data(), raw.size()) << L"\n";
			}
			CoUninitialize();
		}
		else if (argc == 4 && std::wstring(argv[1]) == L"--compare")
		{
			Edid before {}, after {};
			Expect(std::ifstream(argv[2], std::ios::binary).read(reinterpret_cast<char*>(before.data()), 256).good());
			Expect(std::ifstream(argv[3], std::ios::binary).read(reinterpret_cast<char*>(after.data()), 256).good());
			Expect(Prepare(before) == after && IsTrial(after));
		}
		else return 2;
		std::cout << "Virtual HDR check passed\n";
		return 0;
	}
	catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
#else
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	try
	{
		Require(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
		const std::wstring command(args);
		if (command.empty()) Setup();
		else if (command.find(L"--review ") == 0) Confirm(command.substr(9));
		else return 2;
		CoUninitialize();
		return 0;
	}
	catch (const std::exception& error)
	{
		MessageBoxW(nullptr, Wide(error).c_str(), TITLE, MB_ICONERROR);
		return 1;
	}
}
#endif

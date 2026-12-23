// Public control messages run on the editor thread. The response is a per-call
// memory mapping so a minimized instance never needs to open a console or UI.
#include "app_state.h"
#include <objbase.h>

namespace app
{
namespace
{
using Text = std::wstring;
constexpr DWORD CONTROL = 0x4d4d4301;
constexpr DWORD CAPACITY = 262144;
constexpr auto LOOK = preset_role::Look;
HANDLE remote_process = nullptr;
bool controlling = false;

struct Command { const wchar_t* name; int args; };
constexpr Command commands[] {
	{ L"status", 0 }, { L"list-looks", 0 }, { L"list-profiles", 0 }, { L"look", 1 },
	{ L"profile", 1 }, { L"profile-auto", 0 }, { L"next-look", 0 }, { L"previous-look", 0 },
	{ L"next-favorite", 0 }, { L"previous-favorite", 0 }, { L"pin-look", 0 }, { L"unpin-look", 0 },
	{ L"power", 1 }, { L"bypass", 1 }, { L"screenshot", 0 }, { L"set", 2 }
};

Text Quote(const Text& value)
{
	Text result = L"\"";
	for (const auto c : value)
	{
		if (c == L'"' || c == L'\\') result += L'\\';
		result += c < 32 ? L' ' : c;
	}
	return result + L"\"";
}

Text Flag(bool on) { return on ? L"true" : L"false"; }
Text ErrorReply(const Text& reason) { return L"{\"ok\":false,\"error\":" + Quote(reason) + L"}"; }

Text List(const std::vector<Text>& names)
{
	Text result = L"[";
	for (const auto& name : names)
	{
		if (result.size() > 1) result += L",";
		result += Quote(name);
	}
	return result + L"]";
}

std::vector<std::filesystem::path> Looks(bool favorites)
{
	std::vector<std::filesystem::path> paths;
	if (favorites) paths = favorite_looks;
	else
	{
		for (const auto& item : preset_library[LOOK])
			if (!item.path.empty()) paths.push_back(item.path);
		std::sort(paths.begin(), paths.end());
	}
	return paths;
}

Text Snapshot()
{
	const auto& draft = CurrentPreset(LOOK);
	const auto& data = draft.current;
	const int i = SelectedSourceIndex();
	const auto display = i >= 0 && size_t(i) < display_sources.size() ? display_sources[i].label : L"";
	std::vector<Text> looks, favorites, profiles { L"Desktop" };
	for (const auto& path : Looks(false)) looks.push_back(path.stem().wstring());
	for (const auto& path : favorite_looks) favorites.push_back(path.stem().wstring());
	for (const auto& rule : profile_configuration.Rules) profiles.push_back(rule.Executable.filename().wstring());
	return L"{\"ok\":true,\"running\":true,\"power\":" + Flag(corrections_requested) +
		L",\"bypass\":" + Flag(IsLookBypassed()) + L",\"paused\":" + Flag(profile_action == applications::Action::Disable) +
		L",\"display\":" + Quote(display) + L",\"profile\":" + Quote(CurrentProfileShortName()) +
		L",\"selectedProfile\":" + Quote(forced_rule.Executable.empty() ? L"Desktop" : forced_rule.Executable.filename().wstring()) +
		L",\"pinned\":" + Flag(pinned_profile) + L",\"auto\":" + Flag(profile_configuration.Enabled) +
		L",\"look\":" + Quote(draft.path.empty() ? L"Unsaved" : draft.path.stem().wstring()) +
		L",\"dirty\":" + Flag(draft.IsDirty()) + L",\"autosave\":" + Flag(autosave_enabled) +
		L",\"looks\":" + List(looks) + L",\"favorites\":" + List(favorites) + L",\"profiles\":" + List(profiles) +
		L",\"pivot\":" + std::to_wstring(pivot_position) +
		L",\"shadows\":" + std::to_wstring(data.Adjustments.Shadows) +
		L",\"highlights\":" + std::to_wstring(data.Adjustments.Highlights) +
		L",\"contrast\":" + std::to_wstring(contrast_position) + L",\"saturation\":" + std::to_wstring(data.Saturation) +
		L",\"warmth\":" + std::to_wstring(data.Adjustments.Balance[color::BALANCE_WARMTH]) +
		L",\"contrastOn\":" + Flag(contrast_enabled) + L",\"saturationOn\":" + Flag(data.SaturationEnabled) +
		L",\"warmthOn\":" + Flag(data.Adjustments.BalanceEnabled) + L"}";
}

bool SetSlider(const Text& arg)
{
	const auto split = arg.find(L' ');
	if (split == Text::npos) return false;
	const auto name = arg.substr(0, split);
	const auto number = arg.substr(split + 1);
	if (number.empty() || number.size() > 5 || number.find_first_not_of(L"-0123456789") != Text::npos) return false;
	wchar_t* end = nullptr;
	const auto value = wcstol(number.c_str(), &end, 10);
	if (*end) return false;
	auto& data = CurrentPreset(LOOK).current;
	if ((name == L"contrast" || name == L"shadows" || name == L"highlights") && value >= -50 && value <= 50)
	{
		contrast_enabled = true;
		if (name == L"contrast")
			contrast_position = value;
		else
		{
			data.LegacyToneOrder = false;
			(name == L"shadows" ? data.Adjustments.Shadows : data.Adjustments.Highlights) = value;
		}
	}
	else if (name == L"pivot" && value >= 20 && value <= 80)
	{
		contrast_enabled = true;
		pivot_position = value;
	}
	else if (name == L"saturation" && value >= 0 && value <= color::SATURATION_MAXIMUM)
	{
		data.SaturationEnabled = true;
		data.Saturation = value;
	}
	else if (name == L"warmth" && value >= -50 && value <= 50)
	{
		data.Adjustments.BalanceEnabled = true;
		data.Adjustments.Balance[color::BALANCE_WARMTH] = value;
	}
	else return false;
	OnPresetEdited(LOOK);
	LoadPresetControls();
	RefreshInterface();
	ScheduleAdjustmentApply(true);
	return true;
}

Text Dispatch(const Text& action, const Text& arg)
{
	if (action == L"status" || action == L"list-looks" || action == L"list-profiles") return Snapshot();
	if (slider_dragging || hdr_pending || is_closing) return ErrorReply(L"Busy. Try again shortly.");
	if (action == L"power" || action == L"bypass")
	{
		const bool power = action == L"power";
		if (arg != L"on" && arg != L"off" && arg != L"toggle") return ErrorReply(L"Choose on, off or toggle.");
		if (arg == L"toggle" || (arg == L"on") != (power ? corrections_requested : IsLookBypassed()))
		{
			if (power) ToggleCorrections();
			else ToggleBypass();
		}
	}
	else if (action == L"pin-look" || action == L"unpin-look")
	{
		const auto& path = CurrentPreset(LOOK).path;
		if (path.empty()) return ErrorReply(L"Save this look first.");
		auto at = std::find(favorite_looks.begin(), favorite_looks.end(), path);
		if (action == L"pin-look" && at == favorite_looks.end() && !AddFavoriteLook(path))
			return ErrorReply(L"Cannot pin this look. Check the favorite limit.");
		if (action == L"unpin-look" && at != favorite_looks.end() && !RemoveFavoriteLook(at - favorite_looks.begin()))
			return ErrorReply(L"Cannot remove the favorite.");
	}
	else if (action == L"look" || action == L"next-look" || action == L"previous-look" ||
	         action == L"next-favorite" || action == L"previous-favorite")
	{
		const auto paths = Looks(action.find(L"favorite") != Text::npos);
		if (paths.empty()) return ErrorReply(L"No saved looks in this list.");
		const auto& current = CurrentPreset(LOOK).path;
		const auto at = std::find(paths.begin(), paths.end(), current);
		const bool back = action.find(L"previous") == 0;
		const size_t n = paths.size();
		size_t index = at == paths.end() ? (back ? 0 : n - 1) : size_t(at - paths.begin());
		bool found = false;
		for (size_t step = 0; step < n; ++step)
		{
			index = (index + (back ? n - 1 : 1)) % n;
			if (action == L"look" && _wcsicmp(paths[index].stem().c_str(), arg.c_str())) continue;
			std::error_code error;
			if (!std::filesystem::is_regular_file(paths[index], error)) continue;
			found = SelectPreset(LOOK, ReadPreset(LOOK, paths[index]));
			break;
		}
		if (!found) return ErrorReply(L"Look unavailable.");
	}
	else if (action == L"profile" || action == L"profile-auto")
	{
		applications::Rule selected;
		if (action == L"profile" && _wcsicmp(arg.c_str(), L"Desktop"))
		{
			for (const auto& rule : profile_configuration.Rules)
				if (!_wcsicmp(rule.Executable.filename().c_str(), arg.c_str()) ||
				    !_wcsicmp(rule.Executable.stem().c_str(), arg.c_str()) ||
				    !_wcsicmp(programs::DisplayName(rule.Executable).c_str(), arg.c_str()))
				{
					if (!selected.Executable.empty()) return ErrorReply(L"Ambiguous program name.");
					selected = rule;
				}
			if (selected.Executable.empty()) return ErrorReply(L"Unknown application profile.");
			if (selected.Action == applications::Action::Look) ReadPreset(LOOK, selected.Look);
		}
		pinned_profile = action == L"profile";
		forced_rule = selected;
		ApplyApplicationProfile(true);
	}
	else if (action == L"set")
	{
		if (!SetSlider(arg)) return ErrorReply(L"Invalid slider or value.");
	}
	else if (action == L"screenshot" && !render_only)
	{
		if (!TakeScreenshot()) return ErrorReply(L"Screenshot unavailable or already in progress.");
	}
	else return ErrorReply(L"Unknown command.");
	return Snapshot();
}

int Print(const Text& result, int status)
{
	auto out = GetStdHandle(STD_OUTPUT_HANDLE);
	if (!out || out == INVALID_HANDLE_VALUE)
	{
		AttachConsole(ATTACH_PARENT_PROCESS);
		out = GetStdHandle(STD_OUTPUT_HANDLE);
	}
	const Text line = result + L"\r\n";
	DWORD mode = 0, written = 0;
	if (GetConsoleMode(out, &mode))
		WriteConsoleW(out, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
	else
	{
		const int size = WideCharToMultiByte(CP_UTF8, 0, line.data(), -1, nullptr, 0, nullptr, nullptr);
		std::string bytes(size, 0);
		WideCharToMultiByte(CP_UTF8, 0, line.data(), -1, bytes.data(), size, nullptr, nullptr);
		if (size) WriteFile(out, bytes.data(), size - 1, &written, nullptr);
	}
	return status;
}
}

LRESULT ControlMessage(const COPYDATASTRUCT* data)
{
	if (!data || data->dwData != CONTROL || !data->lpData || data->cbData < 72 ||
	    data->cbData > 4096 || data->cbData % 2 || !control_ready || controlling) return 0;
	const Text message(static_cast<const wchar_t*>(data->lpData), data->cbData / 2);
	const auto id = message.substr(0, 32);
	if (message[32] != L'\n' || id.find_first_not_of(L"0123456789abcdef") != Text::npos ||
	    message.find(L'\0') != Text::npos) return 0;
	const auto split = message.find(L'\n', 33);
	if (split == Text::npos) return 0;
	const auto mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, (L"Local\\MonitorMageReply-" + id).c_str());
	if (!mapping) return 0;
	auto* out = static_cast<wchar_t*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, CAPACITY));
	CloseHandle(mapping);
	if (!out) return 0;
	controlling = true;
	Text reply;
	try
	{
		static bool discovered = false;
		if (!discovered && !editor_ready) DiscoverPresets(LOOK);
		discovered = true;
		reply = Dispatch(message.substr(33, split - 33), message.substr(split + 1));
	}
	catch (const std::exception&) { reply = ErrorReply(L"Cannot complete the command."); }
	controlling = false;
	if (reply.size() >= CAPACITY / 2) reply = ErrorReply(L"Too many presets to list.");
	wcscpy_s(out, CAPACITY / 2, reply.c_str());
	UnmapViewOfFile(out);
	return 1;
}

int ControlClient(int count, LPWSTR* args)
{
	const Text option = args[1];
	if (option == L"--help")
		return Print(L"MonitorMage --status | --list-looks | --look NAME | --next-look | --previous-look | --pin-look | --unpin-look | --next-favorite | --previous-favorite | --list-profiles | --profile NAME | --profile-auto | --power on/off/toggle | --bypass on/off/toggle | --set contrast/pivot/shadows/highlights/saturation/warmth INTEGER | --screenshot", 0);
	if (option.find(L"--") != 0) return -1;
	const Text action = option.substr(2);
	const auto at = std::find_if(std::begin(commands), std::end(commands), [&](const auto& c) { return c.name == action; });
	if (at == std::end(commands))
	{
		for (const auto* prefix : { L"control-", L"render", L"benchmark-", L"self-test-", L"live-", L"matrix-",
		                            L"idle-probe", L"preview-ui", L"depth-guard" })
			if (action.find(prefix) == 0) return -1;
		return Print(ErrorReply(L"Unknown command. See --help."), 2);
	}
	if (count != at->args + 2) return Print(ErrorReply(L"Wrong argument count. See --help."), 2);
	Text arg = count > 2 ? args[2] : L"";
	if (count > 3) arg += Text(L" ") + args[3];
	if ((action == L"power" || action == L"bypass") && arg != L"on" && arg != L"off" && arg != L"toggle")
		return Print(ErrorReply(L"Choose on, off or toggle."), 2);
	if (arg.size() > 1000 || (count > 2 && arg.empty())) return Print(ErrorReply(L"Invalid argument."), 2);
	auto target = [] { return FindWindowW(control_fixture ? L"MonitorMageControlTest" : L"LutWorkbenchPreview", nullptr); };
	if (!target())
	{
		if (action == L"power" && arg == L"toggle") arg = L"on";
		if (action == L"status" || (action == L"power" && arg == L"off")) return Print(L"{\"ok\":true,\"running\":false}", 0);
		const auto exe = app_settings::ExecutablePath();
		auto cmd = L"\"" + exe.wstring() + (control_fixture ? L"\" --self-test-control-host" : L"\" --control-start");
		STARTUPINFOW startup { sizeof(startup) };
		startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
		PROCESS_INFORMATION process {};
		if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
			return Print(ErrorReply(L"Cannot start MonitorMage."), 3);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
	GUID guid {};
	if (FAILED(CoCreateGuid(&guid))) return 3;
	constexpr auto digits = L"0123456789abcdef";
	Text id;
	const auto* bytes = reinterpret_cast<const unsigned char*>(&guid);
	for (size_t i = 0; i < sizeof(guid); ++i)
	{
		id += digits[bytes[i] >> 4];
		id += digits[bytes[i] & 15];
	}
	const auto file = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, CAPACITY,
		(L"Local\\MonitorMageReply-" + id).c_str());
	if (!file) return 3;
	if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(file); return 3; }
	const auto* out = static_cast<const wchar_t*>(MapViewOfFile(file, FILE_MAP_READ, 0, 0, CAPACITY));
	if (!out) { CloseHandle(file); return 3; }
	Text request = id + L"\n" + action + L"\n" + arg;
	COPYDATASTRUCT packet { CONTROL, static_cast<DWORD>(request.size() * 2), request.data() };
	Text reply;
	const auto deadline = GetTickCount64() + 8000;
	do
	{
		if (const auto window = target())
		{
			DWORD_PTR ack = 0;
			if (!SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&packet),
			                         SMTO_ABORTIFHUNG | SMTO_BLOCK, 8000, &ack)) break;
			if (ack) { reply.assign(out, wcsnlen(out, CAPACITY / 2)); break; }
		}
		Sleep(40);
	} while (GetTickCount64() < deadline);
	UnmapViewOfFile(out);
	CloseHandle(file);
	if (reply.empty()) return Print(ErrorReply(L"No reply from MonitorMage."), 3);
	return Print(reply, reply.find(L"{\"ok\":true") == 0 ? 0 : 2);
}

void CloseRemote()
{
	if (remote_process)
	{
		// The companion exits when its parent process ends.
		CloseHandle(remote_process);
		remote_process = nullptr;
	}
}

void OpenRemote()
{
	if (remote_process && WaitForSingleObject(remote_process, 0) == WAIT_TIMEOUT)
	{
		const HWND window = FindWindowW(nullptr, L"MonitorMage Remote");
		if (window) { ShowWindow(window, SW_RESTORE); SetForegroundWindow(window); }
		return;
	}
	CloseRemote();
	const auto path = app_settings::ExecutablePath().parent_path() / L"MonitorMage Remote.exe";
	auto command = L"\"" + path.wstring() + L"\" " + std::to_wstring(GetCurrentProcessId()) + L" " +
		std::to_wstring(reinterpret_cast<UINT_PTR>(main_window));
	STARTUPINFOW startup { sizeof(startup) };
	PROCESS_INFORMATION process {};
	if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
	{
		MessageBoxW(main_window, L"Place MonitorMage Remote.exe next to MonitorMage.exe.", L"Remote", MB_ICONWARNING);
		return;
	}
	CloseHandle(process.hThread);
	remote_process = process.hProcess;
}
}

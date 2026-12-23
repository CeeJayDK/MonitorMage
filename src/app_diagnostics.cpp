#include "app_state.h"
#include "diagnostics.h"

namespace app
{
namespace
{
ULONGLONG observed_write = 0;
unsigned sample_index = 0;
constexpr unsigned SAMPLE_DELAYS_MS[] { 250, 750, 1500, 3000, 5000 };

void ScheduleSample()
{
	if (sample_index == std::size(SAMPLE_DELAYS_MS))
		return;
	const auto elapsed = GetTickCount64() - observed_write;
	const unsigned due = SAMPLE_DELAYS_MS[sample_index];
	const UINT delay = elapsed < due ? due - static_cast<UINT>(elapsed) : 1;
	if (!SetTimer(main_window, TIMER_CLAMP_SAMPLE, delay, nullptr))
		diagnostics::Record("Could not schedule clamp observation");
}

std::string ReportText()
{
	std::ostringstream report;
	report.imbue(std::locale::classic());
	report << "MonitorMage " MONITORMAGE_VERSION " diagnostic report\n";
	wchar_t number[32] {};
	DWORD bytes = sizeof(number);
	const auto status = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
		L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, number, &bytes);
	const auto build = status == ERROR_SUCCESS ? wcstoul(number, nullptr, 10) : 0;
	report << "Windows build " << build << "  displays=" << display_sources.size()
		<< "  power=" << corrections_requested << "  bypass=" << IsLookBypassed()
		<< "  logging=" << diagnostics::enabled << "\n";
	const int selected = SelectedSourceIndex();
	for (size_t i = 0; i < display_sources.size(); ++i)
	{
		const auto& output = display_sources[i];
		const auto config = ClampForOutput(output);
		report << "Display " << i + 1 << (static_cast<int>(i) == selected ? " (selected)" : "")
			<< " HDR=" << output.hdr << " NVIDIA=" << output.nvidia
			<< " supported=" << output.supported << " clamp_requested=" << config.Enabled
			<< " panel=" << diagnostics::Panel(config.Mode) << "\n";
	}
	report << "Clamp session=" << live_session.IsClampActive() << " restoring=" << live_session.IsStopping()
		<< " error=" << live_error << "\n";
	if (diagnostics::enabled)
		live_session.LogClampSample(true);
	report << "\nRecent events from this run (up to 512)\n"
		<< "user-expected means Windows selected the requested profile. It cannot verify the visible colors.\n"
		<< "GDI delta measures the separate gamma ramp. -1 means unavailable.\n"
		<< "Restore 0=restored, 10=external change kept, 11=display changed.\n";
	if (diagnostics::events.empty())
		report << "Enable Save diagnostic logs before repeating the problem. Export before exiting.\n";
	for (const auto& event : diagnostics::events)
		report << event << '\n';
	return report.str();
}
}

void WatchClamp()
{
	const auto write = diagnostics::enabled && live_session.IsClampActive() ? live_session.LastProfileWrite() : 0;
	if (write == observed_write)
		return;
	KillTimer(main_window, TIMER_CLAMP_SAMPLE);
	observed_write = write;
	sample_index = 0;
	if (write)
		ScheduleSample();
}

void SampleClamp()
{
	KillTimer(main_window, TIMER_CLAMP_SAMPLE);
	if (!diagnostics::enabled || !live_session.IsClampActive() || observed_write != live_session.LastProfileWrite())
	{
		WatchClamp();
		return;
	}
	if (sample_index >= std::size(SAMPLE_DELAYS_MS))
		return;
	live_session.LogClampSample(sample_index == 0);
	++sample_index;
	ScheduleSample();
}

int TestDiagnosticReport()
{
	const bool saved = diagnostics::enabled;
	diagnostics::Enable(false);
	diagnostics::Enable(true);
	for (int i = 0; i < 520; ++i)
		diagnostics::Record("test event ", i);
	diagnostics::Enable(false);
	diagnostics::Record("excluded event");
	const auto text = ReportText();
	const bool valid = diagnostics::events.size() == 512 && text.find("test event 519") != std::string::npos &&
		text.find("test event 0") == std::string::npos && text.find("excluded event") == std::string::npos;
	diagnostics::events.clear();
	diagnostics::Enable(saved);
	return valid ? 0 : 321;
}

void ExportDiagnostics()
{
	wchar_t file[MAX_PATH] = L"MonitorMage diagnostics.txt";
	OPENFILENAMEW dialog {};
	dialog.lStructSize = sizeof(dialog);
	dialog.hwndOwner = main_window;
	dialog.lpstrTitle = L"Export diagnostic report";
	dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0";
	dialog.lpstrFile = file;
	dialog.nMaxFile = MAX_PATH;
	dialog.lpstrDefExt = L"txt";
	dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (!GetSaveFileNameW(&dialog))
		return;
	std::ofstream out(std::filesystem::path(file), std::ios::out);
	out << ReportText();
	out.close();
	if (!out)
		MessageBoxW(main_window, L"Could not save the report. Try another folder.", L"MonitorMage", MB_ICONWARNING);
}
}

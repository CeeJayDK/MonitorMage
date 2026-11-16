// Real, reversible identity-profile timing. This is not part of the beta package.
#include <windows.h>
#include "live_lut.h"
#include "night_light.h"
#include <fstream>
#include <iostream>
#include <filesystem>

int wmain(int argc, wchar_t** argv)
{
	try
	{
		if (argc == 7 && std::wstring(argv[1]) == L"--live-guard")
			return live::RunRecoveryGuardian(argv[2], std::stoul(argv[3]), argv[4], argv[5], argv[6]);
		if (argc == 2 && std::wstring(argv[1]) == L"--outputs")
		{
			for (const auto& output : live::ActiveOutputs())
				std::wcout << output.name << L" " << output.label << L" HDR=" << output.hdr
					<< L" supported=" << output.supported << L"\n";
			return 0;
		}
		if (argc != 2 || std::filesystem::exists(argv[1])) return 2;
		const auto outputs = live::ActiveOutputs();
		if (outputs.size() != 1 || outputs[0].hdr || night::DisplayKeys(outputs[0].identity).size() != 1)
			throw std::runtime_error("This benchmark requires one SDR display and no active MonitorMage adjustments");
		std::ofstream report(std::filesystem::path(argv[1]), std::ios::binary);
		if (!report) return 2;
		report << "cycle,on_ms,off_ms,profile_ms,setup_ms,neutral_ms,hold_ms,preference_ms,original_ms,remove_ms,uninstall_ms,verify_ms,gamma_ms\n";
		live::Settings settings;
		settings.HdrFix = false;
		settings.SrgbClamp = true;
		settings.Clamp.Mode = 3; // An identity matrix: no gamut/brightness change.
		for (int cycle = 1; cycle <= 3; ++cycle)
		{
			live::Session session;
			const auto start = GetTickCount64();
			session.Start(outputs[0], settings);
			const auto enabled = GetTickCount64();
			if (!session.IsClampActive()) throw std::runtime_error(session.GamutIssue());
			Sleep(200);
			const auto stop = GetTickCount64();
			const int restored = session.Stop();
			const auto end = GetTickCount64();
			if (restored != 0) throw std::runtime_error("Restoration failed: " + std::to_string(restored));
			const auto t = session.LastStopTiming();
			report << cycle << ',' << enabled - start << ',' << end - stop << ',' << t.profile_ms << ',' << t.setup_ms
			       << ',' << t.neutral_ms << ',' << t.hold_ms << ',' << t.preference_ms << ',' << t.original_ms
			       << ',' << t.remove_ms << ',' << t.uninstall_ms << ',' << t.verify_ms << ',' << t.gamma_ms << '\n';
			report.flush();
			std::cout << "Cycle " << cycle << ": on=" << enabled - start << " ms, off=" << end - stop << " ms; restored\n";
		}
		return 0;
	}
	catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

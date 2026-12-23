#include "mhc_backend.h"
#include <iostream>
#include <filesystem>
#include "live_lut.h"
int wmain(int argc, wchar_t** argv)
{
	if (argc == 7 && std::wstring(argv[1]) == L"--live-guard")
		return live::RunRecoveryGuardian(argv[2], wcstoul(argv[3], nullptr, 10), argv[4], argv[5], argv[6]);
	// Read the actual association and build the candidate in memory. Do
	// not install, select, remove or restore any Windows color profile.
	if (argc == 3 && std::wstring(argv[1]) == L"--check-virtual-hdr")
	{
		try
		{
			for (const auto& output : live::ActiveOutputs())
			{
				if (!output.hdr || output.name != argv[2]) continue;
				mhc::Recovery state;
				const auto prepared = mhc::Prepare(output.name, state, nullptr, true, output.label);
				std::filesystem::remove(state.folder);
				std::wcout << output.label << L" previous=" << state.previous_user
				           << L" recognized=" << prepared.previous_panel_profile << L"\n";
				return prepared.previous_panel_profile ? 0 : 1;
			}
			return 2;
		}
		catch (const std::exception& error)
		{
			std::cerr << error.what() << "\n";
			return 3;
		}
	}
	// Explicit hardware opt-in, never part of CTest. The same executable hosts
	// Session's recovery helper, exactly as the distributed application does.
	if (argc == 2 && (std::wstring(argv[1]) == L"--exercise-hdr" || std::wstring(argv[1]) == L"--exercise-crash"))
	{
		try
		{
			const auto outputs = live::ActiveOutputs();
			if (outputs.size() != 1 || !outputs[0].hdr) throw std::runtime_error("This test needs one HDR display");
			const auto output = outputs[0];
			struct Dc
			{
				HDC handle;
				~Dc() { if (handle) DeleteDC(handle); }
			} dc { CreateDCW(L"DISPLAY", output.name.c_str(), nullptr, nullptr) };
			live::Ramp before {}, after {};
			if (!dc.handle || !GetDeviceGammaRamp(dc.handle, &before)) throw std::runtime_error("Cannot capture baseline");
			const auto baseline = live::CompositionBaseline(before, output);
			live::Settings settings;
			bool matched = false;
			for (int variant = 0; variant < 3; ++variant)
			{
				settings.HdrFix = variant != 0;
				settings.Gamma = variant == 2 ? 2.4 : 2.2;
				if (live::MaxRampDifference(live::BuildGammaRamp(baseline, output, settings), before) <= 2)
				{
					matched = true;
					break;
				}
			}
			if (!matched) throw std::runtime_error("Cannot preserve the current gamma during this test");
			live::Session session;
			settings.GamutExpansion = 25;
			session.Start(output, settings);
			if (!session.IsGamutActive()) throw std::runtime_error(session.GamutIssue());
			std::cout << "Integrated MHC session active at 25%\n" << std::flush;
			if (std::wstring(argv[1]) == L"--exercise-crash")
			{
				Sleep(2000);
				ExitProcess(77); // Deliberately skip destructors; the guardian restores.
			}
			Sleep(2000);
			for (int strength : { 75, 100 })
			{
				settings.GamutExpansion = strength;
				session.Update(output, settings);
				if (!session.IsGamutActive()) throw std::runtime_error("Gamut stopped during strength change");
				Sleep(2000);
			}
			settings.Bypass = true;
			session.Update(output, settings);
			if (session.IsGamutActive()) throw std::runtime_error("Bypass did not stop gamut expansion");
			if (session.Stop() != 0) throw std::runtime_error("Integrated restoration failed");
			if (!GetDeviceGammaRamp(dc.handle, &after) || live::MaxRampDifference(before, after) > 2)
				throw std::runtime_error("Original gamma ramp was not restored");
			std::cout << "Strength changes, bypass and original gamma restoration passed\n";
			return 0;
		}
		catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
	}
	if (argc == 3 && std::wstring(argv[1]) == L"--inspect")
	{
		try
		{
			mhc::Recovery state;
			const auto data = mhc::Prepare(argv[2], state);
			std::filesystem::remove(std::filesystem::path(state.folder));
			std::cout << "Native backend preparation passed; no profiles installed or colors changed.\n"
				<< "ICC bytes=" << data.baseline.size() << " minimum=" << data.minimum
				<< " peak=" << data.peak << " full-frame=" << data.full_frame << '\n';
			return 0;
		}
		catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
	}
	const int result = mhc::SelfTest();
	std::cout << "MHC profile handoff and recovery: " << result << '\n';
	return result;
}

#include "display_recovery.h"
#include "ramp_writer.h"
#include <iostream>
#include <stdexcept>

namespace
{
void Check(bool value, const char* text)
{
	if (!value) throw std::runtime_error(text);
}
}

int main()
{
	try
	{
		display_recovery::Window settling;
		Check(!settling.IsActive() && settling.NextDelay() == 0, "Idle recovery must have no timer");
		settling.Start();
		unsigned total = 0, count = 0;
		while (const auto delay = settling.NextDelay()) { total += delay; ++count; }
		Check(count == 3 && total == 2500 && !settling.IsActive(), "Display recovery must have a finite settling window");
		Check(settling.NextDelay() == 0, "Recovery must not become idle polling");
		settling.Start();
		Check(settling.NextDelay() == 250, "New notifications must restart recovery");
		settling.Stop();
		Check(settling.NextDelay() == 0, "Power off must cancel recovery");

		live::Output lg, samsung, clone, other;
		lg.name = L"DISPLAY1"; lg.identity = L"LG:3:2\n"; lg.hdr = true;
		samsung.name = L"DISPLAY2"; samsung.identity = L"Samsung:0:0\n";
		clone.name = L"DISPLAY1"; clone.identity = L"LG:0:0\nSamsung:0:0\n";
		other.name = L"DISPLAY1"; other.identity = L"Other:0:0\n";
		Check(display_recovery::MatchOutput({ lg }, clone) == 0, "Clone to TV-only must retain the TV");
		Check(display_recovery::MatchOutput({ clone }, lg) == 0, "TV-only to clone must retain the physical display");
		Check(display_recovery::MatchOutput({ samsung, lg }, clone) == 1, "Split clone should prefer the HDR display");
		Check(display_recovery::MatchOutput({ other, lg }, lg) == 1, "A reused source name must not steal the look");
		Check(display_recovery::MatchOutput({ other }, lg) == -1, "Disconnected target must not apply to an unrelated screen");
		auto renumbered_tv = lg;
		renumbered_tv.name = samsung.name;
		Check(display_recovery::SelectOutput({ renumbered_tv }, samsung) == 0, "Follow the only remaining HDR TV");
		Check(display_recovery::SelectOutput({ samsung }, renumbered_tv) == 0, "Follow the only remaining SDR monitor");
		Check(display_recovery::SelectOutput({ lg, samsung }, samsung) == 1, "Restore the preferred monitor when it returns");
		Check(display_recovery::SelectOutput({ lg, other }, samsung) == -1, "Do not guess between unrelated screens");
		Check(display_recovery::SelectOutput({ clone }, other) == -1, "Do not guess on an unrelated clone group");
		Check(display_recovery::SelectOutput({ live::Output {} }, samsung) == -1, "Ignore unidentified transient paths");
		Check(display_recovery::SelectOutput({}, samsung) == -1, "Wait when every monitor disconnects");
		Check(display_recovery::MatchOutput({}, lg) == -1, "No displays must leave recovery waiting");
		Check(display_recovery::MatchOutput({ lg }, lg) == 0, "Returning target must be found again");
		auto sdr_lg = lg; sdr_lg.hdr = false; sdr_lg.identity = L"LG:0:0\n";
		Check(display_recovery::MatchOutput({ sdr_lg }, lg) == 0, "HDR state must not change display selection");
		auto resized_lg = sdr_lg;
		resized_lg.identity = L"LG:0:0/1280x720/60-1/1\n";
		Check(display_recovery::MatchOutput({ resized_lg }, lg) == 0, "Resolution and refresh changes must keep the physical display");
		Check(display_recovery::MatchOutput({ other }, {}) == 0, "First startup may choose its initial screen");

		live::Ramp neutral {}, shifted {};
		for (size_t c = 0; c < 3; ++c)
			for (size_t i = 0; i < 256; ++i)
			{
				neutral[c][i] = static_cast<std::uint16_t>(i * 257);
				shifted[c][i] = static_cast<std::uint16_t>(i * 256);
			}
		Check(live::IsIdentityRamp(neutral) && live::IsIdentityRamp(shifted), "Both driver reset ramps must be recognized");
		auto calibrated = neutral;
		calibrated[1][128] -= 1000;
		Check(!live::IsIdentityRamp(calibrated), "Unknown calibration must not be mistaken for a reset");
		Check(!live::IsRampOurs(neutral, calibrated, calibrated, calibrated, true, false),
			"A reset to neutral must still require a display-recovery event for a custom baseline");
		volatile LONG applied = 1, pending = 0;
		live::Ramp last = calibrated, candidate {}, current = neutral, hardware = neutral;
		unsigned writes = 0;
		bool reject = false, false_success = false, read_fails = false;
		const auto read = [&](live::Ramp& ramp)
		{
			if (read_fails) return false;
			ramp = hardware;
			return true;
		};
		const auto write = [&](live::Ramp& ramp)
		{
			++writes;
			if (reject) return false;
			hardware = ramp;
			return !false_success;
		};
		const auto apply = [&](const live::Ramp& ramp, bool recovery)
		{
			return live::WriteRamp({ applied, pending, last, candidate }, current, calibrated, ramp, recovery, read, write);
		};
		Check(apply(calibrated, false).code == live::WriteCode::ExternalChange && writes == 0,
			"Ordinary edits must not overwrite an unexpected reset");
		Check(apply(calibrated, true).code == live::WriteCode::Written && hardware == calibrated && last == calibrated,
			"A display event must recover a neutral driver reset while preserving custom calibration");
		const auto written = writes;
		Check(apply(calibrated, true).code == live::WriteCode::Unchanged && writes == written,
			"Already-correct ramps must not be sent to the driver again");
		auto adjustment = calibrated;
		adjustment[0][64] -= 400;
		reject = true;
		Check(apply(adjustment, false).code == live::WriteCode::Rejected && last == calibrated && hardware == calibrated,
			"Rejected changes must keep the last accepted ramp");
		reject = false;
		Check(apply(adjustment, false).code == live::WriteCode::Written && last == adjustment && !pending,
			"A valid edit after rejection must work without restarting the session");
		current[2][90] -= 500;
		hardware = current;
		const auto external_writes = writes;
		Check(apply(calibrated, true).code == live::WriteCode::ExternalChange && writes == external_writes,
			"Display recovery must preserve an unknown external calibration");
		current = last;
		hardware = last;
		false_success = true;
		Check(apply(calibrated, false).code == live::WriteCode::Written,
			"Successful readback must win over a false driver return value");
		read_fails = true;
		Check(apply(adjustment, false).code == live::WriteCode::Temporary && pending,
			"Failed readback must retain pending recovery data");
		Check(live::IsRampOurs(hardware, calibrated, last, candidate, applied != 0, pending != 0),
			"The guardian must recognize a candidate after readback fails");
		read_fails = false;
		current = hardware;
		const auto pending_writes = writes;
		Check(apply(adjustment, false).code == live::WriteCode::Unchanged && !pending && last == adjustment && writes == pending_writes,
			"A later successful read must finish a pending write without reapplying or losing ownership");
		Check(live::RestoreRamp({ applied, pending, last, candidate }, calibrated, read, write) == 0 && hardware == calibrated,
			"The guardian must accept restored readback even when the driver reports failure");
		hardware[0][55] -= 200;
		const auto restore_writes = writes;
		Check(live::RestoreRamp({ applied, pending, last, candidate }, calibrated, read, write) == 10 && writes == restore_writes,
			"Restoration must preserve an unknown external curve");
		read_fails = true;
		Check(live::RestoreRamp({ applied, pending, last, candidate }, calibrated, read, write) == 12,
			"An unavailable display must retain a distinguishable temporary failure");
		Check(live::RetryableRestoration(12) && live::RetryableRestoration(13) && live::RetryableRestoration(14) &&
			!live::RetryableRestoration(18), "Lost ramp access can recover; broken recovery helpers must still stop safely");
		std::cout << "Display selection, bounded settling and neutral reset checks passed\n";
		return 0;
	}
	catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

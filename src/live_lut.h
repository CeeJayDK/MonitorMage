#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include <stdexcept>
#include "recovery_rules.h"
#include "adjustments.h"
#include "srgb_clamp.h"
#include "profile_timing.h"

namespace live
{
enum class Failure { Temporary, Rejected, ExternalChange };
inline constexpr int STOP_PENDING = 19;
inline bool RetryableRestoration(int code) { return code >= 12 && code <= 14; }
class Error : public std::runtime_error
{
public:
	Failure reason;
	Error(Failure value, const char* message) : std::runtime_error(message), reason(value) {}
};
struct Output
{
	std::wstring name, label, identity;
	bool safe = true; // SDR mode, retained for the timed diagnostic button.
	bool supported = true, hdr = false, nvidia = false;
	double white = 200;
};

// Small, session-local memory for a fullscreen game which uses another mode
// and gamma than the desktop. Allocate entries only after an actual mode change.
class ModeCalibrations
{
public:
	struct Entry
	{
		std::wstring identity;
		Ramp composition {}, restore {};
	};
private:
	std::vector<Entry> _entries;
public:
	void Remember(const std::wstring& identity, const Ramp& composition, const Ramp& restore)
	{
		_entries.erase(std::remove_if(_entries.begin(), _entries.end(),
			[&](const Entry& entry) { return entry.identity == identity; }), _entries.end());
		if (_entries.size() == 4) _entries.erase(_entries.begin());
		_entries.push_back({ identity, composition, restore });
	}
	const Entry* Find(const std::wstring& identity) const
	{
		const auto found = std::find_if(_entries.begin(), _entries.end(),
			[&](const Entry& entry) { return entry.identity == identity; });
		return found == _entries.end() ? nullptr : &*found;
	}
	void Clear() { _entries.clear(); }
};

struct Settings
{
	double Contrast = 0, Pivot = 0.5, Gamma = 2.2;
	bool HdrFix = true, Bypass = false;
	bool CorrectionFirst = false;
	color::Adjustments Adjustments;
	std::vector<int> Order;
	bool ApplyInSdr = false;
	double NightWarmth = 0; // Independent correction; survives creative bypass.
	bool SrgbClamp = false;
	clamp::Config Clamp;
	int GamutExpansion = 0; // Experimental HDR-only expansion, percent of safe P3 range.
};

std::vector<Output> ActiveOutputs();
bool SameDisplays(const Output&, const Output&);
// The outputs to reset when a session's monitors were rearranged, such as one display joining a clone group.
// Empty when the same monitors are still together, or when the original ramp was not neutral.
std::vector<Output> OutputsAfterLayoutChange(const std::wstring& session_identity, const Ramp& baseline,
                                             const std::vector<Output>& outputs);
double EvaluateOutputCode(double code, int channel, const Output&, const Settings&);
Ramp BuildGammaRamp(const Ramp& baseline, const Output& output, const Settings& settings);
// Separate the calibration used for composition from the captured ramp that
// must be restored. Only exact known transforms may be removed automatically.
Ramp CompositionBaseline(const Ramp& captured, const Output& output, const Ramp* carried_correction = nullptr,
                         const Ramp* carried_baseline = nullptr, const Output* carried_output = nullptr,
                         bool reset_to_identity = false);
class Session
{
	struct Impl;
	std::unique_ptr<Impl> _impl;
	Ramp _previous_correction {};
	Ramp _previous_baseline {};
	Output _previous_output;
	bool _check_carry_over = false;
	ModeCalibrations _modes;
	ProfileTiming _last_stop_timing;
	std::unique_ptr<Ramp> _pending_carry;

public:
	Session();
	~Session();
	Session(const Session&) = delete;
	Session& operator=(const Session&) = delete;
	bool IsActive() const;
	bool IsStopping() const;
	bool HasSameDisplayMode(const Output&) const;
	bool IsGamutActive() const;
	bool IsClampActive() const;
	std::string GamutIssue() const;
	void InheritCarryOver(const Session&);
	void Start(const Output&, const Settings&, bool reset_to_identity = false);
	void Update(const Output&, const Settings&, bool recovering_display = false, bool force_profile = false);
	ULONGLONG LastProfileWrite() const;
	ProfileTiming LastStopTiming() const { return _last_stop_timing; }
	// 0 restored, 10 external calibration preserved, 11 mode changed.
	// wait=false requests restoration without blocking; STOP_PENDING means
	// the same helper still owns the display and must be checked again.
	int Stop(bool retain_modes = false, bool wait = true);
	static int AsyncStopSelfTest(const wchar_t* executable);
};

int RunRecoveryGuardian(const wchar_t* file, DWORD parent, const wchar_t* ready, const wchar_t* done,
                        const wchar_t* mapping, bool probe = false, unsigned probe_delay = 0);
// Whether sessions write a log, and keep their text files after a clean stop. Off until turned on.
void SetDiagnosticsEnabled(bool enabled);
// Deletes the log files of a finished session.
void RemoveSessionLogs(const std::wstring& log_base);
int WriterLeaseSelfTest();
int BaselineStorageSelfTest();
int RecoverySelfTest(const wchar_t* executable, bool crash_parent = false);
} // namespace live

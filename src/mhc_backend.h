#pragma once
#include <windows.h>
#include <string>
#include "recovery_rules.h"
#include "mhc_profile.h"

namespace mhc
{
// Only HDR sessions which use MHC allocate this extra shared recovery block.
// Names are recorded before installation so parent death cannot orphan a profile.
struct Recovery
{
	LUID adapter {};
	UINT32 source = 0;
	DWORD original_scope = 0;
	wchar_t driver[256] {}, monitor[512] {}, previous_user[260] {};
	wchar_t names[3][128] {}, folder[MAX_PATH] {};
	volatile LONG prepared = 0;
	volatile LONG activated = 0;
	volatile LONG current_slot = -1;
};

struct Prepared
{
	Bytes baseline;
	double minimum = 0, peak = 0, full_frame = 0;
};

Prepared Prepare(const std::wstring& display, Recovery& recovery);
void Apply(Recovery&, const Prepared&, int strength, const live::Ramp& curves);
// Re-select an owned profile after a display reset without rebuilding/installing it.
bool Reapply(Recovery&, bool force = false);
// Returns false if another application has taken ownership; never replaces it.
bool Restore(Recovery&);
int SelfTest();
}

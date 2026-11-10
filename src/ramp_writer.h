#pragma once
#include <windows.h>
#include "recovery_rules.h"

namespace live
{
// A view of the existing guardian's shared state; no additional allocation.
struct RampWriteView
{
	volatile LONG& applied;
	volatile LONG& pending;
	Ramp& last;
	Ramp& candidate;
};

enum class WriteCode { Unchanged, Written, ExternalChange, Temporary, Rejected };
struct WriteResult
{
	WriteCode code;
	bool driver_accepted = false;
};

// Read/write callbacks let the same state machine exercise driver resets and
// rejection in tests without changing an actual screen or its calibration.
template<class Read, class Write>
WriteResult WriteRamp(RampWriteView state, Ramp& current, const Ramp& baseline, const Ramp& requested,
	bool recovering_display, Read read, Write write)
{
	const bool applied = InterlockedCompareExchange(&state.applied, 0, 0) != 0;
	const bool pending = InterlockedCompareExchange(&state.pending, 0, 0) != 0;
	if (!IsRampOurs(current, baseline, state.last, state.candidate, applied, pending) &&
		!(recovering_display && IsIdentityRamp(current)))
		return { WriteCode::ExternalChange };
	if (MaxRampDifference(current, requested) == 0)
	{
		// A previous write may have succeeded while its immediate read failed.
		// This later read confirms ownership and completes that pending update.
		if (pending)
		{
			state.last = requested;
			MemoryBarrier();
			InterlockedExchange(&state.applied, 1);
			InterlockedExchange(&state.pending, 0);
		}
		return { WriteCode::Unchanged };
	}
	state.candidate = requested;
	MemoryBarrier();
	InterlockedExchange(&state.pending, 1);
	const bool accepted = write(state.candidate);
	// Several drivers return failure despite keeping the ramp; readback decides.
	if (!read(current)) return { WriteCode::Temporary, accepted };
	if (MaxRampDifference(current, requested) > 2) return { WriteCode::Rejected, accepted };
	state.last = requested;
	MemoryBarrier();
	InterlockedExchange(&state.applied, 1);
	InterlockedExchange(&state.pending, 0);
	return { WriteCode::Written, accepted };
}

template<class Read, class Write>
int RestoreRamp(RampWriteView state, const Ramp& baseline, Read read, Write write)
{
	Ramp current {};
	if (!read(current)) return 12;
	const bool applied = InterlockedCompareExchange(&state.applied, 0, 0) != 0;
	const bool pending = InterlockedCompareExchange(&state.pending, 0, 0) != 0;
	if (!IsRampOurs(current, baseline, state.last, state.candidate, applied, pending)) return 10;
	Ramp restore = baseline;
	const bool accepted = write(restore);
	if (!read(current)) return 12;
	if (MaxRampDifference(current, baseline) <= 2) return 0;
	return accepted ? 14 : 13;
}
}

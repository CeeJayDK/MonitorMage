#pragma once
#include <cstdint>

namespace live
{
// Transition-only measurements; collecting them creates no timer or idle work.
struct ProfileTiming
{
	std::uint64_t setup_ms = 0, neutral_ms = 0, hold_ms = 0, preference_ms = 0;
	std::uint64_t original_ms = 0, remove_ms = 0, uninstall_ms = 0, verify_ms = 0;
	std::uint64_t profile_ms = 0, gamma_ms = 0;
};
}

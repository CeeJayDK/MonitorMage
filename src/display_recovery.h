#pragma once
#include "live_lut.h"
#include <array>

namespace display_recovery
{
// A small settling window catches a second reset after the first notification.
// Exhausting it leaves no active timer; a new display/focus event starts another.
class Window
{
	unsigned _next = 0;
	bool _active = false;
public:
	void Start() { _next = 0; _active = true; }
	void Stop() { _active = false; }
	bool IsActive() const { return _active; }
	unsigned NextDelay()
	{
		constexpr std::array<unsigned, 3> DELAYS { 250, 750, 1500 };
		if (!_active) return 0;
		if (_next < DELAYS.size()) return DELAYS[_next++];
		_active = false;
		return 0;
	}
};

inline std::vector<std::wstring> MonitorPaths(const std::wstring& identity)
{
	std::vector<std::wstring> paths;
	for (size_t start = 0; start < identity.size();)
	{
		const auto end = identity.find(L'\n', start);
		const auto line = identity.substr(start, end - start);
		const auto mode = line.rfind(L':');
		const auto flags = mode == std::wstring::npos ? mode : line.rfind(L':', mode - 1);
		if (flags == std::wstring::npos) return {};
		paths.push_back(line.substr(0, flags));
		if (end == std::wstring::npos) break;
		start = end + 1;
	}
	std::sort(paths.begin(), paths.end());
	paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
	return paths;
}

inline int MatchOutput(const std::vector<live::Output>& outputs, const live::Output& preference)
{
	if (preference.identity.empty()) return outputs.empty() ? -1 : 0;
	const auto preferred = MonitorPaths(preference.identity);
	int best = -1, best_score = 0;
	for (size_t i = 0; i < outputs.size(); ++i)
	{
		const auto members = MonitorPaths(outputs[i].identity);
		if (members.empty()) continue;
		unsigned common = 0;
		for (const auto& path : members)
			if (std::binary_search(preferred.begin(), preferred.end(), path)) ++common;
		if (!common) continue;
		// Prefer the same physical group; source names can be reused by Windows.
		int score = static_cast<int>(common) * 16;
		if (members == preferred) score += 1024;
		if (outputs[i].hdr) score += 2;
		if (outputs[i].name == preference.name) ++score;
		if (score > best_score) { best_score = score; best = static_cast<int>(i); }
	}
	return best;
}

// A Windows source number can be recycled. Only follow a different monitor
// when it is the sole identified screen, never for restoring a previous ramp.
inline int SelectOutput(const std::vector<live::Output>& outputs, const live::Output& preference)
{
	const int match = MatchOutput(outputs, preference);
	if (match >= 0 || outputs.size() != 1) return match;
	const auto paths = MonitorPaths(outputs.front().identity);
	return paths.size() == 1 && !paths.front().empty() ? 0 : -1;
}
}

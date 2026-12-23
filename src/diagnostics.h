#pragma once
#include <windows.h>
#include <deque>
#include <locale>
#include <sstream>
#include <string>

// UI thread only. Keep recent events across profile handoffs without scanning
// the temp directory or collecting anyone else's sessions.
namespace diagnostics
{
inline bool enabled = false;
inline ULONGLONG start = 0;
inline std::deque<std::string> events;

template <class... Parts>
void Record(const Parts&... parts) noexcept
{
	if (!enabled)
		return;
	try
	{
		std::ostringstream line;
		line.imbue(std::locale::classic());
		line << '+' << GetTickCount64() - start << "ms ";
		(line << ... << parts);
		if (events.size() == 512)
			events.pop_front();
		events.push_back(line.str());
	}
	catch (...)
	{
		// Logging must never interrupt a color change or restoration.
	}
}

inline void Enable(bool value)
{
	if (enabled == value)
		return;
	enabled = value;
	if (value)
	{
		start = GetTickCount64();
		events.clear();
		Record("Logging started");
	}
}

inline const char* Panel(int mode)
{
	switch (mode)
	{
		case 0: return "EDID";
		case 1: return "Display P3";
		case 2: return "Adobe RGB";
		case 3: return "sRGB";
		case 4: return "ICC";
		default: return "unknown";
	}
}
}

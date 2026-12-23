#pragma once
#include <windows.h>
#include <vector>
namespace ui
{
struct Prompt
{
	const wchar_t* title;
	const wchar_t* message;
	const wchar_t* cancel;
	const wchar_t* accept;
	std::vector<const wchar_t*> choices {};
	int selected = 0;
	UINT timeout_ms = 0;
};
bool Ask(HWND owner, Prompt& prompt);
inline void Notice(HWND owner, const wchar_t* title, const wchar_t* message)
{
	Prompt prompt { title, message, L"OK", nullptr };
	Ask(owner, prompt);
}
}
namespace unsaved
{
bool Confirm(HWND owner);
HWND PreviewDialog(HWND owner);
int SelfTest(HWND owner);
}

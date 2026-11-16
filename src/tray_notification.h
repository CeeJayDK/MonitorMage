#pragma once
#include <windows.h>
#include <shellapi.h>

namespace app_icons
{
// Cache only what Explorer accepted. A failed request must remain different
// from the desired icon so the next notification can retry it.
template<class Notify>
bool PublishTrayChange(NOTIFYICONDATAW& installed, NOTIFYICONDATAW next, Notify notify)
{
	if (!next.uFlags) return true;
	if (!notify(NIM_MODIFY, &next)) return false;
	installed = next;
	return true;
}
}

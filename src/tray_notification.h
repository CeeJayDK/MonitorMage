#pragma once
#include <windows.h>
#include <shellapi.h>

namespace app_icons
{
// Explorer can announce TaskbarCreated while the icon still exists (for example,
// after a DPI change). Refresh an existing registration before trying to add it.
template<class Notify>
bool PublishTrayChange(NOTIFYICONDATAW& installed, bool& registered, NOTIFYICONDATAW desired,
	bool force, Notify notify)
{
	auto update = desired;
	if (registered && !force)
	{
		update.uFlags = 0;
		if (installed.hIcon != desired.hIcon)
			update.uFlags |= NIF_ICON;
		if (wcscmp(installed.szTip, desired.szTip))
			update.uFlags |= NIF_TIP | NIF_SHOWTIP;
		if (!update.uFlags)
			return true;
	}
	if (registered && notify(NIM_MODIFY, &update))
	{
		installed = desired;
		return true;
	}
	// Use the full payload when Explorer lost the registration. Also handle an
	// existing icon if a previous failure made its registration uncertain.
	if (!notify(NIM_ADD, &desired) && (registered || !notify(NIM_MODIFY, &desired)))
	{
		registered = false;
		return false;
	}
	desired.uVersion = NOTIFYICON_VERSION_4;
	notify(NIM_SETVERSION, &desired);
	installed = desired;
	registered = true;
	return true;
}
}

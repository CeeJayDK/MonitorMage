#include "screenshot_sound.h"
#include <windows.h>
#include <mmsystem.h>
#include <filesystem>
#include <string>

namespace screenshot
{
void PlayCaptureSound() noexcept
{
	try
	{
		// Keep the module alive while asynchronous playback may still use it.
		// None of this is initialized during tray startup or when sound is off.
		struct Player
		{
			struct Library
			{
				HMODULE handle = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
				~Library() { if (handle) FreeLibrary(handle); }
			} library;
			using Play = BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD);
			Play play = library.handle ? reinterpret_cast<Play>(GetProcAddress(library.handle, "PlaySoundW")) : nullptr;
			std::wstring file;
			Player()
			{
				wchar_t windows[MAX_PATH] {};
				const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
				if (!length || length >= MAX_PATH) return;
				const wchar_t* candidates[] {
					L"SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\ScreenClipping\\Assets\\Sounds\\camerashutter.wav",
					L"SystemApps\\ShellExperienceHost_cw5n1h2txyewy\\Assets\\Sounds\\camerashutter.wav",
					L"Media\\Camera Shutter.wav"
				};
				for (const auto* relative : candidates)
				{
					const auto path = std::filesystem::path(windows) / relative;
					std::error_code error;
					if (std::filesystem::is_regular_file(path, error))
					{
						file = path.wstring();
						break;
					}
				}
			}
			~Player()
			{
				if (play) play(nullptr, nullptr, 0);
			}
		};
		static const Player player;
		if (!player.play) return;
		// Missing sounds stay silent rather than falling back to an error beep.
		if (!player.file.empty())
			player.play(player.file.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT | SND_SYSTEM);
		else
			player.play(L"SnapShot", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT | SND_SYSTEM);
	}
	catch (...) { /* A missing audio device or sound must never lose a screenshot. */ }
}
}

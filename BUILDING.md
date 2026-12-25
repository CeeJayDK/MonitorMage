# Building MonitorMage

The beta download is ready to run. These steps are for building the source.

## Requirements

- Windows, with an x64 build environment.
- Visual Studio 2022 or newer, or its Build Tools, with Desktop development with C++
  and a Windows SDK installed.
- CMake available on PATH.
- For the default build, install LLVM with `clang-cl` and Ninja. Both are
  available through Visual Studio Installer. I tested LLVM 22.1.8 with
  MSVC tools 14.52. Older LLVM releases may fail with newer MSVC headers.
- A Windows 10 SDK (19041 or newer), including its C++/WinRT headers, for HDR
  screenshots. The capture implementation uses C++20; the rest remains C++17.

## Build and test

1. Download or clone this repository.
2. Open a command prompt in its root folder.
3. Run `build.cmd`.

The script finds Visual Studio with vswhere, builds the app and runs CTest.
Copy `presets` beside `MonitorMage.exe` for the example looks.

| Command | Compiler | Output folder |
| --- | --- | --- |
| `build.cmd` | Clang by default, MSVC if clang-cl or Ninja is missing | `build-clang` or `build-native` |
| `build.cmd clang` | Require Clang and Ninja | `build-clang` |
| `build.cmd msvc` | MSVC and NMake | `build-native` |

Put your preferred LLVM and Ninja directories on PATH. The script also
checks the Visual Studio installation, the standard LLVM installation under
Program Files and a portable LLVM in `build-llvm22/bin` in the project.
If Clang starts but the build fails, the script reports the error.
Run `build.cmd msvc` to choose MSVC explicitly.

### Manual Clang build

From an x64 Visual Studio developer command prompt, the equivalent commands are:

```bat
cmake -S . -B build-clang -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build-clang
ctest --test-dir build-clang --output-on-failure
```

Keep the CPU-specific flags on the MonitorMageFpngeAvx2 target. Enabling AVX2
for the whole program would stop it from working on older PCs.

The main CMake target is internally named `LutWorkbench`; its output is
`MonitorMage.exe`. Keep `MonitorMage Display Tests.exe` beside it for the optional
dithering comparisons and `Virtual HDR Setup.exe` for Virtual HDR setup. The app uses the static MSVC runtime.

`build.cmd` makes a release build. `build.cmd developer` makes a developer build,
where **Save diagnostic logs** on the Settings page starts turned on. With that
setting on, each correction session writes a log to the temp folder and keeps it.

The supplied ICO files are build inputs. Node.js and Python are not needed for
a normal build. `tools/build_shared_icons.cjs` can regenerate the current icons
with Node.js and the optional `sharp` package. `tools/make_lut_fixtures.py` can
regenerate format-test images with Python and Pillow.

## Tests and hardware

Tests cover color math, LUT formats, presets, profiles, keyboard navigation,
window sizing, rendering and isolated helper-process recovery. Fake display APIs
avoid changing screen colors in automated recovery tests.

Some checks need access to a normal Windows desktop, global hotkeys or an
isolated registry key. The 0.151 tree includes 38 checks with Remote enabled.
If the .NET Framework C# compiler is missing, CMake warns and skips Remote
and its integration test. Check the latest CTest summary for this build.
Hardware validation is still needed for actual color output,
startup at sign-in, sleep/resume and display-mode changes. See BETA_CHECKLIST.txt.

To check screenshot device reuse, leave a nonblack picture on the first
display and run `build-clang\MonitorMageScreenshotTests.exe --verify-device-cache`.
This optional test captures frames in memory on separate threads, simulates
display invalidation, and checks that the 30-second timeout resets after
another capture. It takes about 40 seconds. No display settings are changed.

`MonitorMageDdcProbe` is a development-only hardware research tool. Its inspect
mode only reads monitor information; its explicitly selected power-test modes
can switch a monitor off. It is not included in the beta download.

## Package versions

Beta 2 packaged 0.133.0 as 0.133.1. The development build is 0.151.0.
A package revision can update documentation without rebuilding the executable.

## Sample LUTs and licenses

The example look presets are in `presets`. Optional import samples are in `luts`;
that folder includes the separate CC0 and third-party notices for those data.
The application license is LICENSE.txt.

## Optional browser remote

The native executable has no .NET dependency. If the Windows Framework64
C# compiler is present, the build also produces MonitorMage Remote.exe
and RemoteTests.exe. The companion targets .NET Framework 4.8 and embeds
the HTML and JavaScript. Only ship the companion and CONTROLS.txt alongside
the existing files. The integration test uses a hidden editor with temporary
presets, no hardware writes, and an HTTPS listener on IPv4 loopback.

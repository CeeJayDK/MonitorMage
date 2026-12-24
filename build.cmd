@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "DEVELOPER=OFF"
set "COMPILER=auto"
set "CONFIG_ARGS=%*"
:options
if /i "%~1"=="developer" (
  set "DEVELOPER=ON"
) else if /i "%~1"=="msvc" (
  set "COMPILER=msvc"
) else if /i "%~1"=="clang" (
  set "COMPILER=clang"
) else goto setup
if "%~2"=="" (set "CONFIG_ARGS=") else set "CONFIG_ARGS=%CONFIG_ARGS:* =%"
shift /1
goto options

:setup
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo Visual Studio C++ Build Tools are required.
  exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "LUT_VS=%%i"
if not defined LUT_VS exit /b 1
call "%LUT_VS%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if /i "%COMPILER%"=="msvc" goto msvc
set "PATH=%PATH%;%LUT_VS%\VC\Tools\Llvm\x64\bin;%ProgramFiles%\LLVM\bin;%~dp0build-llvm22\bin;%LUT_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
where /q clang-cl.exe || goto missing
where /q ninja.exe || goto missing
set "BUILD_DIR=%~dp0build-clang"
set "GENERATOR=Ninja"
set "CXX_NAME=clang-cl.exe"
for %%i in (ninja.exe) do set "MAKE_PATH=%%~$PATH:i"
echo Building MonitorMage with Clang
goto configure

:missing
echo Clang requires clang-cl and Ninja. See BUILDING.md for setup.
if /i "%COMPILER%"=="clang" exit /b 1
echo Falling back to MSVC.
:msvc
set "BUILD_DIR=%~dp0build-native"
set "GENERATOR=NMake Makefiles"
set "CXX_NAME=cl.exe"
set "MAKE_PATH=%VCToolsInstallDir%bin\Hostx64\x64\nmake.exe"
echo Building MonitorMage with MSVC
:configure
for %%i in (%CXX_NAME%) do set "CXX_PATH=%%~$PATH:i"
if not defined CXX_PATH exit /b 1
set "RETRIED="
:generate
cmake -S "%~dp0." -B "%BUILD_DIR%" -G "%GENERATOR%" -DCMAKE_BUILD_TYPE=Release -DMONITORMAGE_DEVELOPER_BUILD=%DEVELOPER% -DCMAKE_CXX_COMPILER:FILEPATH="%CXX_PATH%" -DCMAKE_MAKE_PROGRAM:FILEPATH="%MAKE_PATH%" %CONFIG_ARGS%
if errorlevel 1 exit /b 1
rem A compiler change can make CMake reset cached options during configuration.
findstr /ix /c:"CMAKE_BUILD_TYPE:STRING=Release" "%BUILD_DIR%\CMakeCache.txt" >nul || goto retry
findstr /ix /c:"MONITORMAGE_DEVELOPER_BUILD:BOOL=%DEVELOPER%" "%BUILD_DIR%\CMakeCache.txt" >nul && goto build
:retry
if defined RETRIED (
  echo CMake did not retain the requested build options.
  exit /b 1
)
set "RETRIED=1"
goto generate
:build
cmake --build "%BUILD_DIR%"
if errorlevel 1 exit /b 1
ctest --test-dir "%BUILD_DIR%" --output-on-failure
exit /b %ERRORLEVEL%

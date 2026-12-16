@echo off
rem build.cmd [build-dir] [target...] - configure (if needed) and build with MSVC + Ninja.
rem Integration settings: RelWithDebInfo, SW_DEV_STUBS=OFF, empty SW_EXTRA_SOURCES.
rem Finds the newest Visual Studio with the x64 C++ tools through vswhere, so the same script works on the
rem owner's PC (VS Build Tools 2026) and on GitHub's Windows runners (VS 2022).
setlocal
set "SW_ROOT=%~dp0.."
set "SW_BUILD=%~1"
if "%SW_BUILD%"=="" set "SW_BUILD=build-resume"
if not "%~1"=="" shift
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo build.cmd: vswhere.exe not found & exit /b 1)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo build.cmd: no Visual Studio with the x64 C++ tools & exit /b 1)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
pushd "%SW_ROOT%"
if not exist "%SW_BUILD%\build.ninja" (
  cmake -S . -B "%SW_BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSW_DEV_STUBS=OFF -DSW_EXTRA_SOURCES= || (popd & exit /b 1)
)
if "%~1"=="" (cmake --build "%SW_BUILD%") else (cmake --build "%SW_BUILD%" --target %1 %2 %3 %4 %5 %6)
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%

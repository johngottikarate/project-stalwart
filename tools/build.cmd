@echo off
rem build.cmd [build-dir] [target...] - configure (if needed) and build with MSVC + Ninja.
rem Integration settings: RelWithDebInfo, SW_DEV_STUBS=OFF, empty SW_EXTRA_SOURCES.
setlocal
set "SW_ROOT=%~dp0.."
set "SW_BUILD=%~1"
if "%SW_BUILD%"=="" set "SW_BUILD=build-resume"
if not "%~1"=="" shift
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
pushd "%SW_ROOT%"
if not exist "%SW_BUILD%\build.ninja" (
  cmake -S . -B "%SW_BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSW_DEV_STUBS=OFF -DSW_EXTRA_SOURCES= || (popd & exit /b 1)
)
if "%~1"=="" (cmake --build "%SW_BUILD%") else (cmake --build "%SW_BUILD%" --target %1 %2 %3 %4 %5 %6)
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%

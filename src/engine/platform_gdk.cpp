// platform_gdk.cpp - PlatformRuntime for the GDK targets: the Gaming Runtime brackets the process.
//
// XGameRuntimeInitialize loads xgameruntime.dll (installed with Gaming Services) and reads MicrosoftGame.config
// from the exe's folder; platform.cmake writes that file next to stalwart.exe. Uninitialize runs after Run()
// has released every runtime object (the GameInput reader lives inside Run), so it never meets
// E_GAMERUNTIME_UNINITIALIZE_ACTIVEOBJECTS, which would make the runtime unusable for the rest of the process.
#include "platform.h"
#include "common.h"
#include <XGameRuntime.h>

namespace sw {

PlatformRuntime::PlatformRuntime()
{
    const HRESULT hr = XGameRuntimeInitialize();
    if (hr == E_GAMERUNTIME_DLL_NOT_FOUND || hr == E_GAMERUNTIME_VERSION_MISMATCH)
        Fail("the Gaming Runtime is not installed or needs updating (" + HrText(hr) +
             "); install Gaming Services from the Microsoft Store, or run the win32 build");
    if (hr == E_GAMERUNTIME_GAMECONFIG_BAD_FORMAT)
        Fail("MicrosoftGame.config next to stalwart.exe cannot be parsed (" + HrText(hr) +
             "); fix src/engine/MicrosoftGame.config.in and check it against GameConfigSchema.xsd in the GDK bin folder");
    SW_CHECK(hr);
}

PlatformRuntime::~PlatformRuntime() { XGameRuntimeUninitialize(); }

const char* PlatformRuntime::Describe() { return "gdk_desktop (Gaming Runtime, GameInput)"; }

} // namespace sw

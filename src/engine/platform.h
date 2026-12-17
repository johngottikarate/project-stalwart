// platform.h - process-level platform services, one implementation per STALWART_PLATFORM
// (platform_win32.cpp, platform_gdk.cpp; chosen in src/engine/platform.cmake).
#pragma once

namespace sw {

// Lives for the whole process: created first in wWinMain, destroyed last. On the GDK targets it brackets
// the process with XGameRuntimeInitialize / XGameRuntimeUninitialize; on win32 it does nothing.
class PlatformRuntime
{
public:
    PlatformRuntime();   // throws EngineError if the platform runtime is missing
    ~PlatformRuntime();
    PlatformRuntime(const PlatformRuntime&) = delete;
    PlatformRuntime& operator=(const PlatformRuntime&) = delete;

    // e.g. "win32 (XInput)" or "gdk_desktop (Gaming Runtime, GameInput)", for the log.
    static const char* Describe();
};

} // namespace sw

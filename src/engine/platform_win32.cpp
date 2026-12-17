// platform_win32.cpp - PlatformRuntime for STALWART_PLATFORM=win32: plain Win32 needs no runtime.
#include "platform.h"

namespace sw {

PlatformRuntime::PlatformRuntime() = default;
PlatformRuntime::~PlatformRuntime() = default;
const char* PlatformRuntime::Describe() { return "win32 (XInput)"; }

} // namespace sw

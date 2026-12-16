// common.h - engine-wide includes, logging and error helpers.
#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace sw {

using Microsoft::WRL::ComPtr;

// Fatal engine error; caught in wWinMain, logged, and turned into a nonzero exit code.
struct EngineError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// Log file (stalwart.log next to the exe). Thread-safe. Also mirrored to OutputDebugString.
void LogOpen(const std::wstring& path);
void LogClose();
void Log(const char* fmt, ...);

std::string Narrow(const std::wstring& w);  // UTF-16 -> UTF-8
std::wstring Widen(const std::string& s);   // UTF-8 -> UTF-16
std::string HrText(HRESULT hr);

[[noreturn]] void ThrowHr(HRESULT hr, const char* expr, const char* file, int line);
[[noreturn]] void Fail(const std::string& message);

#define SW_CHECK(expr)                                                       \
    do {                                                                     \
        HRESULT sw_hr_ = (expr);                                             \
        if (FAILED(sw_hr_)) ::sw::ThrowHr(sw_hr_, #expr, __FILE__, __LINE__); \
    } while (0)

// Seconds since process start (QueryPerformanceCounter).
double NowSeconds();

} // namespace sw

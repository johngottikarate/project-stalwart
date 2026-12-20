// log.cpp - log file, string conversion and HRESULT helpers.
#include "common.h"
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace sw {

namespace {
std::mutex g_logMutex;
FILE* g_logFile = nullptr;

double PerfStart()
{
    static LARGE_INTEGER start = [] { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t; }();
    return static_cast<double>(start.QuadPart);
}
} // namespace

double NowSeconds()
{
    static const double startTicks = PerfStart();
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (static_cast<double>(t.QuadPart) - startTicks) / freq;
}

void LogOpen(const std::wstring& path)
{
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) fclose(g_logFile);
    g_logFile = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    NowSeconds();
}

void LogClose()
{
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) fclose(g_logFile);
    g_logFile = nullptr;
}

void Log(const char* fmt, ...)
{
    char body[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);
    char line[2100];
    snprintf(line, sizeof(line), "[%8.3f] %s\n", NowSeconds(), body);
    std::lock_guard<std::mutex> lock(g_logMutex);
    OutputDebugStringA(line);
    if (g_logFile)
    {
        fputs(line, g_logFile);
        fflush(g_logFile);
    }
}

std::string Narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Widen(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string HrText(HRESULT hr)
{
    char buf[512] = {};
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                             static_cast<DWORD>(hr), 0, buf, sizeof(buf), nullptr);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) buf[--n] = 0;
    char code[32];
    snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(hr));
    return n ? std::string(code) + " (" + buf + ")" : std::string(code);
}

void ThrowHr(HRESULT hr, const char* expr, const char* file, int line)
{
    const char* base = file;
    for (const char* p = file; *p; ++p)
        if (*p == '\\' || *p == '/') base = p + 1;
    Fail(std::string(expr) + " failed: " + HrText(hr) + " at " + base + ":" + std::to_string(line));
}

void Fail(const std::string& message)
{
    Log("ERROR: %s", message.c_str());
    throw EngineError(message);
}

} // namespace sw

// d3d_debug.h - the D3D12 debug layer, off unless asked for, with its messages written to stalwart.log.
//
// Off by default: with Windows Graphics Tools installed the layer is always available, and leaving it on would
// tax every play session and timing. --d3d-debug [on|gpu|off] or [render] d3d_debug = off | on | gpu turns it on.
// When on, every D3D12 and DXGI message goes to stalwart.log as "D3D12 <SEVERITY> #<id> [<category>]: <text>"
// (DXGI: "DXGI <SEVERITY> #<id>: <text>"), and the last line of a run is the count line
// "D3D12 debug: N errors, M warnings, C corruption, I info (...)" for scripts to grep. Nothing breaks into a debugger.
#pragma once
#include "common.h"
#include <d3d12sdklayers.h>
#include <dxgidebug.h>
#include <array>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace sw {

enum class D3dDebugMode
{
    Off,
    Layer,          // the debug layer (CPU-side validation)
    GpuValidation,  // the layer plus GPU-based validation (ID3D12Debug1::SetEnableGPUBasedValidation); much slower
};

// "off" / "0", "on" / "1", "gpu" / "2" -> mode. Returns false on anything else (out unchanged).
bool ParseD3dDebugMode(const std::string& text, D3dDebugMode& out);
const char* D3dDebugModeName(D3dDebugMode mode);

// Owns the layer for one device. Declare it before the device it watches so it is destroyed last: its destructor
// then counts the messages raised while the renderer's objects are released, and writes the count line.
class D3dDebugLog
{
public:
    D3dDebugLog() = default;
    ~D3dDebugLog();
    D3dDebugLog(const D3dDebugLog&) = delete;
    D3dDebugLog& operator=(const D3dDebugLog&) = delete;

    // Before the DXGI factory and the device exist: enables the layer as asked and logs the startup line.
    // Returns the flags for CreateDXGIFactory2 (DXGI_CREATE_FACTORY_DEBUG when DXGI's debug layer is there too).
    UINT Enable(D3dDebugMode mode);
    // After the device exists: routes its messages into the log, through ID3D12InfoQueue1's callback where the
    // runtime has it, otherwise by Drain.
    void Attach(ID3D12Device* device);
    // Logs the messages stored since the last call: DXGI's always (it has no callback), D3D12's only without the
    // callback. Call once per frame and before reporting a failure. Free when the layer is off.
    void Drain();
    bool Enabled() const { return enabled_; }

private:
    enum class Source { D3D12, DXGI };
    static void __stdcall OnMessage(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity,
                                    D3D12_MESSAGE_ID id, LPCSTR description, void* context);
    // Counts one message and logs it, up to kLinesPerId lines per (source, id) so a per-frame error cannot flood
    // the log. Thread-safe: the callback runs on whichever thread made the call that raised the message.
    void Record(Source source, int severity, int category, int id, const char* description);
    void DrainD3d12();
    void DrainDxgi();

    static constexpr uint32_t kLinesPerId = 8;
    static constexpr int kSeverities = 5;  // CORRUPTION, ERROR, WARNING, INFO, MESSAGE (D3D12 and DXGI agree)

    bool enabled_ = false;
    ComPtr<ID3D12InfoQueue> queue_;
    ComPtr<ID3D12InfoQueue1> queue1_;
    DWORD cookie_ = 0;
    bool callback_ = false;
    ComPtr<IDXGIInfoQueue> dxgiQueue_;

    std::array<std::atomic<uint64_t>, kSeverities> counts_{};
    std::atomic<uint64_t> suppressed_{0};
    std::mutex idMutex_;
    std::unordered_map<int64_t, uint32_t> linesPerId_;  // key: source << 32 | id
};

} // namespace sw

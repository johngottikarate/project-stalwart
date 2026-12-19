// d3d_debug.cpp - see d3d_debug.h.
#include "d3d_debug.h"
#include <vector>

namespace sw {

namespace {

const char* SeverityName(int severity)
{
    static const char* const names[] = {"CORRUPTION", "ERROR", "WARNING", "INFO", "MESSAGE"};
    return severity >= 0 && severity < static_cast<int>(std::size(names)) ? names[severity] : "UNKNOWN";
}

const char* CategoryName(int category)
{
    static const char* const names[] = {"APPLICATION_DEFINED", "MISCELLANEOUS", "INITIALIZATION", "CLEANUP",
                                        "COMPILATION", "STATE_CREATION", "STATE_SETTING", "STATE_GETTING",
                                        "RESOURCE_MANIPULATION", "EXECUTION", "SHADER"};
    return category >= 0 && category < static_cast<int>(std::size(names)) ? names[category] : "UNKNOWN";
}

} // namespace

bool ParseD3dDebugMode(const std::string& text, D3dDebugMode& out)
{
    if (text == "off" || text == "0") out = D3dDebugMode::Off;
    else if (text == "on" || text == "1") out = D3dDebugMode::Layer;
    else if (text == "gpu" || text == "2") out = D3dDebugMode::GpuValidation;
    else return false;
    return true;
}

const char* D3dDebugModeName(D3dDebugMode mode)
{
    switch (mode)
    {
    case D3dDebugMode::Layer: return "on";
    case D3dDebugMode::GpuValidation: return "gpu";
    default: return "off";
    }
}

UINT D3dDebugLog::Enable(D3dDebugMode mode)
{
    if (mode == D3dDebugMode::Off)
    {
        Log("D3D12 debug layer off (use --d3d-debug)");
        return 0;
    }
    ComPtr<ID3D12Debug> debug;
    if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
    {
        Log("D3D12 debug layer requested (%s) but not available: install Windows Graphics Tools; continuing without it",
            D3dDebugModeName(mode));
        return 0;
    }
    debug->EnableDebugLayer();
    enabled_ = true;

    bool gpuValidation = false;
    if (mode == D3dDebugMode::GpuValidation)
    {
        ComPtr<ID3D12Debug1> debug1;
        if (SUCCEEDED(debug.As(&debug1)))
        {
            debug1->SetEnableGPUBasedValidation(TRUE);
            gpuValidation = true;
        }
    }
    // DXGI's own layer (swap chain, Present, resize) comes with the same Graphics Tools; its messages need the
    // debug factory and arrive in a separate queue.
    UINT factoryFlags = 0;
    if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiQueue_)))) factoryFlags = DXGI_CREATE_FACTORY_DEBUG;
    Log("D3D12 debug layer enabled%s%s", gpuValidation ? ", GPU-based validation on"
                                         : (mode == D3dDebugMode::GpuValidation ? ", GPU-based validation unavailable" : ""),
        dxgiQueue_ ? ", DXGI debug on" : "");
    return factoryFlags;
}

void D3dDebugLog::Attach(ID3D12Device* device)
{
    if (!enabled_ || !device) return;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&queue_))))
    {
        Log("D3D12 debug: the device has no ID3D12InfoQueue; messages go to the debugger only");
        return;
    }
    if (SUCCEEDED(queue_.As(&queue1_)) &&
        SUCCEEDED(queue1_->RegisterMessageCallback(&D3dDebugLog::OnMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE, this, &cookie_)))
    {
        callback_ = true;
        // Device creation came before the callback; its messages are already stored.
        DrainD3d12();
    }
    Log("D3D12 debug: messages to stalwart.log by %s", callback_ ? "ID3D12InfoQueue1 callback" : "per-frame drain");
}

void D3dDebugLog::Drain()
{
    if (!enabled_) return;
    if (!callback_) DrainD3d12();
    DrainDxgi();
}

D3dDebugLog::~D3dDebugLog()
{
    if (!enabled_) return;
    Drain();
    if (callback_) queue1_->UnregisterMessageCallback(cookie_);
    const uint64_t suppressed = suppressed_.load();
    Log("D3D12 debug: %llu errors, %llu warnings, %llu corruption, %llu info (%s; %llu repeats counted, not logged)",
        static_cast<unsigned long long>(counts_[D3D12_MESSAGE_SEVERITY_ERROR].load()),
        static_cast<unsigned long long>(counts_[D3D12_MESSAGE_SEVERITY_WARNING].load()),
        static_cast<unsigned long long>(counts_[D3D12_MESSAGE_SEVERITY_CORRUPTION].load()),
        static_cast<unsigned long long>(counts_[D3D12_MESSAGE_SEVERITY_INFO].load() + counts_[D3D12_MESSAGE_SEVERITY_MESSAGE].load()),
        dxgiQueue_ ? "D3D12 and DXGI" : "D3D12 only", static_cast<unsigned long long>(suppressed));
}

void __stdcall D3dDebugLog::OnMessage(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity,
                                      D3D12_MESSAGE_ID id, LPCSTR description, void* context)
{
    static_cast<D3dDebugLog*>(context)->Record(Source::D3D12, severity, category, id, description);
}

void D3dDebugLog::Record(Source source, int severity, int category, int id, const char* description)
{
    if (severity >= 0 && severity < kSeverities) counts_[static_cast<size_t>(severity)].fetch_add(1);
    uint32_t seen = 0;
    {
        std::lock_guard<std::mutex> lock(idMutex_);
        seen = ++linesPerId_[(static_cast<int64_t>(source) << 32) | static_cast<uint32_t>(id)];
    }
    if (seen > kLinesPerId)
    {
        suppressed_.fetch_add(1);
        return;
    }
    const char* text = description ? description : "";
    const char* more = seen == kLinesPerId ? " (further repeats of this id are counted only)" : "";
    if (source == Source::D3D12)
        Log("D3D12 %s #%d [%s]: %s%s", SeverityName(severity), id, CategoryName(category), text, more);
    else
        Log("DXGI %s #%d: %s%s", SeverityName(severity), id, text, more);
}

void D3dDebugLog::DrainD3d12()
{
    if (!queue_) return;
    const UINT64 n = queue_->GetNumStoredMessagesAllowedByRetrievalFilter();
    std::vector<uint8_t> buf;
    for (UINT64 i = 0; i < n; ++i)
    {
        SIZE_T len = 0;
        if (FAILED(queue_->GetMessage(i, nullptr, &len)) || len == 0) continue;
        buf.resize(len);
        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (FAILED(queue_->GetMessage(i, msg, &len))) continue;
        Record(Source::D3D12, msg->Severity, msg->Category, msg->ID, msg->pDescription);
    }
    queue_->ClearStoredMessages();
}

void D3dDebugLog::DrainDxgi()
{
    if (!dxgiQueue_) return;
    // Only DXGI's own producer: D3D12 messages, if the runtime mirrors them here, are already counted.
    const UINT64 n = dxgiQueue_->GetNumStoredMessagesAllowedByRetrievalFilters(DXGI_DEBUG_DXGI);
    std::vector<uint8_t> buf;
    for (UINT64 i = 0; i < n; ++i)
    {
        SIZE_T len = 0;
        if (FAILED(dxgiQueue_->GetMessage(DXGI_DEBUG_DXGI, i, nullptr, &len)) || len == 0) continue;
        buf.resize(len);
        auto* msg = reinterpret_cast<DXGI_INFO_QUEUE_MESSAGE*>(buf.data());
        if (FAILED(dxgiQueue_->GetMessage(DXGI_DEBUG_DXGI, i, msg, &len))) continue;
        Record(Source::DXGI, msg->Severity, msg->Category, msg->ID, msg->pDescription);
    }
    dxgiQueue_->ClearStoredMessages(DXGI_DEBUG_DXGI);
}

} // namespace sw

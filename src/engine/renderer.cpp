// renderer.cpp - D3D12 implementation of the Stalwart frame.
#include "renderer.h"
#include "shared/ppr_shared.h"
#include <DirectXMath.h>
#include <psapi.h>
#include <algorithm>
#include <cfloat>
#include <iterator>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>

using namespace DirectX;

namespace sw {

namespace {

const DXGI_FORMAT kBackbufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;  // post.hlsl writes sRGB-encoded values
const DXGI_FORMAT kHdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
const D3D12_RESOURCE_STATES kSrvState = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;

// RTV heap layout: backbuffers 0..2, HDR 3, bloom 4..5, multisampled HDR 6. DSV heap: scene depth 0, shadow map 1, lamp
// faces 2..7, multisampled scene depth 8.
const uint32_t kRtvHdr = 3, kRtvBloomQ = 4, kRtvBloomS = 5, kRtvHdrMs = 6, kRtvAaGlow = 7, kRtvCount = 8;
const DXGI_FORMAT kGlowFormat = DXGI_FORMAT_R11G11B10_FLOAT;   // light only, never negative: half of SceneHDR's size
const uint32_t kDsvDepth = 0, kDsvShadow = 1, kDsvLampFace0 = 2, kDsvDepthMs = 8, kDsvCount = 9;
const float kLampShadowFovDegrees = 95.0f;  // a little over 90 so PCF taps at face edges stay inside

D3D12_HEAP_PROPERTIES HeapProps(D3D12_HEAP_TYPE type)
{
    D3D12_HEAP_PROPERTIES p = {};
    p.Type = type;
    p.CreationNodeMask = 1;
    p.VisibleNodeMask = 1;
    return p;
}

D3D12_RESOURCE_DESC BufferDesc(uint64_t size)
{
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = std::max<uint64_t>(size, 1);
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

D3D12_RESOURCE_DESC Tex2DDesc(DXGI_FORMAT fmt, uint32_t w, uint32_t h, uint16_t mips, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = 1;
    d.MipLevels = mips;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    d.Flags = flags;
    return d;
}

uint64_t AlignUp(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }

} // namespace

Renderer::~Renderer()
{
    DrainBeforeRelease();
    if (constants_ && constantsPtr_) constants_->Unmap(0, nullptr);
    if (fenceEvent_) CloseHandle(fenceEvent_);
}

// --------------------------------------------------------------------------- setup

void Renderer::Init(HWND hwnd, const RendererDesc& desc)
{
    desc_ = desc;
    hwnd_ = hwnd;
    width_ = std::max(1u, desc.width);
    height_ = std::max(1u, desc.height);

    CreateDevice();

    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    SW_CHECK(device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue_)));
    for (auto& a : allocators_)
        SW_CHECK(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)));
    SW_CHECK(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators_[0].Get(), nullptr, IID_PPV_ARGS(&list_)));
    SW_CHECK(list_->Close());
    SW_CHECK(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)));
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fenceEvent_) Fail("CreateEvent failed");

    // Swapchain: flip-discard, 3 buffers, UNORM (not sRGB).
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = width_;
    sd.Height = height_;
    sd.Format = kBackbufferFormat;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = kFrames;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    ComPtr<IDXGISwapChain1> sc1;
    SW_CHECK(factory_->CreateSwapChainForHwnd(queue_.Get(), hwnd, &sd, nullptr, nullptr, &sc1));
    SW_CHECK(sc1.As(&swapchain_));
    factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    // Descriptor heaps.
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = SLOT_COUNT;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    SW_CHECK(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srvHeap_)));
    hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = kRtvCount;
    SW_CHECK(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    hd.NumDescriptors = kDsvCount;
    SW_CHECK(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&dsvHeap_)));
    srvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    rtvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    dsvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    // Every slot starts as a null 2D SRV so stray reads are defined.
    for (uint32_t s = 0; s < SLOT_COUNT; ++s)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC nd = {};
        nd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        nd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        nd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nd.Texture2D.MipLevels = 1;
        device_->CreateShaderResourceView(nullptr, &nd, SrvCpu(s));
    }

    // Per-frame constants (upload heap, persistently mapped).
    D3D12_HEAP_PROPERTIES up = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC cbd = BufferDesc(kConstantStride * kFrames);
    SW_CHECK(device_->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &cbd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&constants_)));
    D3D12_RANGE noRead = {0, 0};
    SW_CHECK(constants_->Map(0, &noRead, reinterpret_cast<void**>(&constantsPtr_)));

    // Timestamp queries.
    D3D12_QUERY_HEAP_DESC qhd = {};
    qhd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qhd.Count = kFrames * kTimestampsPerFrame;
    SW_CHECK(device_->CreateQueryHeap(&qhd, IID_PPV_ARGS(&queryHeap_)));
    D3D12_HEAP_PROPERTIES rb = HeapProps(D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_DESC qbd = BufferDesc(sizeof(uint64_t) * qhd.Count);
    SW_CHECK(device_->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &qbd, D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr, IID_PPV_ARGS(&queryReadback_)));
    uint64_t freq = 0;
    if (SUCCEEDED(queue_->GetTimestampFrequency(&freq)) && freq) timestampPeriodMs_ = 1000.0 / static_cast<double>(freq);
    timingSum_.gpuAvailable = timestampPeriodMs_ > 0;

    CreateRootSignature();
    pprSupported_ = desc_.ppr && CheckPprSupport();
    samples_ = SupportedSamples(desc_.msaa);
    CreatePipelines();
    CreateShadowMap();
    CreateSizeDependent();
}

// The largest supported sample count <= wanted (1, 2, 4 or 8) for both scene formats. Feature level 11 guarantees 4 for
// these formats, but a count the device refuses must fall back with a line in the log, not fail at startup.
uint32_t Renderer::SupportedSamples(uint32_t wanted) const
{
    uint32_t n = wanted >= 8 ? 8u : wanted >= 4 ? 4u : wanted >= 2 ? 2u : 1u;
    auto supports = [&](DXGI_FORMAT format, uint32_t count) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q = {};
        q.Format = format;
        q.SampleCount = count;
        return SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q, sizeof(q))) && q.NumQualityLevels > 0;
    };
    while (n > 1 && !(supports(kHdrFormat, n) && supports(DXGI_FORMAT_D32_FLOAT, n))) n /= 2;
    Log("msaa: %u sample%s per pixel%s", n, n == 1 ? "" : "s", n == wanted ? "" : " (the requested count is not available)");
    return n;
}

// The format gate of "Formats and nominal allocation": the resolve loads and stores SceneHDR (RGBA16_FLOAT) through a
// typed UAV, and the projection uses InterlockedMin on an R32_UINT UAV. Typed UAV loads of RGBA16_FLOAT are optional
// (Microsoft, "Typed unordered access view loads"), so the check is per format, not per feature level.
bool Renderer::CheckPprSupport()
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS opt = {};
    device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opt, sizeof(opt));
    D3D12_FEATURE_DATA_FORMAT_SUPPORT hdr = {kHdrFormat, {}, {}};
    D3D12_FEATURE_DATA_FORMAT_SUPPORT map = {DXGI_FORMAT_R32_UINT, {}, {}};
    const bool hdrOk = SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &hdr, sizeof(hdr))) &&
                       (hdr.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) && (hdr.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE);
    const bool mapOk = SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &map, sizeof(map))) &&
                       (map.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) && (map.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) &&
                       (map.Support2 & D3D12_FORMAT_SUPPORT2_UAV_ATOMIC_UNSIGNED_MIN_OR_MAX);
    if (!opt.TypedUAVLoadAdditionalFormats || !hdrOk || !mapOk)
    {
        Log("ppr: off: the device lacks typed UAV %s (additional formats %d, RGBA16_FLOAT %d, R32_UINT %d)",
            "load/store or atomic min", static_cast<int>(opt.TypedUAVLoadAdditionalFormats), hdrOk ? 1 : 0, mapOk ? 1 : 0);
        return false;
    }
    Log("ppr: typed UAV load/store on RGBA16_FLOAT and atomic min on R32_UINT supported; mirrored puddles on");
    return true;
}

void Renderer::CreateDevice()
{
    // Off unless asked for (d3d_debug.h): Graphics Tools make the layer available on every run, and it costs CPU.
    const UINT factoryFlags = debugLog_.Enable(desc_.d3dDebug);
    SW_CHECK(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&factory_)));
    for (UINT i = 0;; ++i)
    {
        ComPtr<IDXGIAdapter1> a;
        if (desc_.warp)
            SW_CHECK(factory_->EnumWarpAdapter(IID_PPV_ARGS(&a)));
        else if (factory_->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 ad = {};
        a->GetDesc1(&ad);
        if (!desc_.warp && (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        ComPtr<ID3D12Device> dev;
        const HRESULT create = D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev));
        if (desc_.warp && FAILED(create))
            Fail("WARP D3D12 device creation at feature level 12_0 failed: " + HrText(create));
        if (FAILED(create)) continue;

        D3D12_FEATURE_DATA_SHADER_MODEL sm = {D3D_SHADER_MODEL_6_6};
        const HRESULT shaderModel = dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm));
        if (desc_.warp && FAILED(shaderModel))
            Fail("WARP shader model 6.6 capability query failed: " + HrText(shaderModel));
        if (FAILED(shaderModel) || sm.HighestShaderModel < D3D_SHADER_MODEL_6_6)
        {
            if (desc_.warp)
            {
                Log("WARP highest shader model: 0x%x", static_cast<unsigned>(sm.HighestShaderModel));
                Fail("WARP lacks shader model 6.6");
            }
            Log("adapter %s lacks shader model 6.6, skipping", Narrow(ad.Description).c_str());
            continue;
        }
        adapter_ = a;
        device_ = dev;
        adapterName_ = Narrow(ad.Description);

        static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0};
        D3D12_FEATURE_DATA_FEATURE_LEVELS fl = {};
        fl.NumFeatureLevels = static_cast<UINT>(std::size(levels));
        fl.pFeatureLevelsRequested = levels;
        device_->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &fl, sizeof(fl));
        D3D12_FEATURE_DATA_D3D12_OPTIONS opt = {};
        const HRESULT options = device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opt, sizeof(opt));
        if (desc_.warp && FAILED(options))
            Fail("WARP resource binding capability query failed: " + HrText(options));
        Log("adapter: %s, %llu MB VRAM, max feature level 0x%x, resource binding tier %d", adapterName_.c_str(),
            static_cast<unsigned long long>(ad.DedicatedVideoMemory >> 20), fl.MaxSupportedFeatureLevel,
            static_cast<int>(opt.ResourceBindingTier));
        if (opt.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3)
        {
            if (desc_.warp) Fail("WARP lacks resource binding tier 3 for directly indexed heaps");
            Log("warning: resource binding tier < 3; directly indexed heaps may not work");
        }
        debugLog_.Attach(device_.Get());
        return;
    }
    Fail("no hardware D3D12 adapter with feature level 12_0 and shader model 6.6 found");
}

void Renderer::CreateRootSignature()
{
    D3D12_ROOT_PARAMETER1 params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.Num32BitValues = 4;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC samplers[3] = {};
    samplers[0].Filter = D3D12_FILTER_ANISOTROPIC;
    samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[0].MaxAnisotropy = 16;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[0].ShaderRegister = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    samplers[1] = samplers[0];
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[1].AddressU = samplers[1].AddressV = samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[1].MaxAnisotropy = 1;
    samplers[1].ShaderRegister = 1;

    // Shadow comparison sampler: outside the map reads as border depth 1 -> lit.
    samplers[2] = samplers[1];
    samplers[2].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    samplers[2].AddressU = samplers[2].AddressV = samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[2].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    samplers[2].ShaderRegister = 2;

    D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs = {};
    rs.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    rs.Desc_1_1.NumParameters = 2;
    rs.Desc_1_1.pParameters = params;
    rs.Desc_1_1.NumStaticSamplers = 3;
    rs.Desc_1_1.pStaticSamplers = samplers;
    rs.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED;

    ComPtr<ID3DBlob> blob, err;
    HRESULT hr = D3D12SerializeVersionedRootSignature(&rs, &blob, &err);
    if (FAILED(hr))
        Fail("root signature: " + (err ? std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize()) : HrText(hr)));
    SW_CHECK(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rootSig_)));
}

std::vector<uint8_t> Renderer::LoadShader(const std::wstring& name) const
{
    std::wstring path = desc_.shaderDir + L"\\" + name + L".cso";
    std::ifstream f(path, std::ios::binary);
    if (!f) Fail("missing shader " + Narrow(path) + " (build the 'shaders' target from shaders/*.hlsl)");
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.empty()) Fail("empty shader " + Narrow(path));
    return data;
}

void Renderer::CreatePipelines()
{
    auto shadowVs = LoadShader(L"shadow.vs");
    auto sceneVs = LoadShader(L"scene.vs");
    auto scenePs = LoadShader(L"scene.ps");
    auto skyVs = LoadShader(L"sky.vs");
    auto skyPs = LoadShader(L"sky.ps");
    auto postVs = LoadShader(L"post.vs");
    auto postPs = LoadShader(L"post.ps");
    auto bloomVs = LoadShader(L"bloom.vs");
    auto bloomPs = LoadShader(L"bloom.ps");

    D3D12_GRAPHICS_PIPELINE_STATE_DESC base = {};
    base.pRootSignature = rootSig_.Get();
    base.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    base.SampleMask = UINT_MAX;
    base.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    base.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    base.RasterizerState.FrontCounterClockwise = FALSE;  // clockwise front faces
    base.RasterizerState.DepthClipEnable = TRUE;
    base.DepthStencilState.DepthEnable = TRUE;
    base.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    base.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    base.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    base.SampleDesc.Count = 1;

    auto build = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC d, ComPtr<ID3D12PipelineState>& out, const char* name) {
        HRESULT hr = device_->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out));
        if (FAILED(hr)) Fail(std::string("pipeline '") + name + "' creation failed: " + HrText(hr));
    };

    // Shadow: depth only, cull none, constant + slope-scaled bias.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = base;
    d.VS = {shadowVs.data(), shadowVs.size()};
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthBias = desc_.shadowDepthBias;
    d.RasterizerState.SlopeScaledDepthBias = desc_.shadowSlopeBias;
    d.RasterizerState.DepthBiasClamp = desc_.shadowBiasClamp;
    d.NumRenderTargets = 0;
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    build(d, psoShadow_, "shadow");

    // Lamp shadow faces: the same depth-only shader (pass 7), perspective depth needs a smaller bias.
    d.RasterizerState.DepthBias = desc_.lampShadowDepthBias;
    d.RasterizerState.SlopeScaledDepthBias = desc_.lampShadowSlopeBias;
    build(d, psoLampShadow_, "lamp shadow");

    // Scene: HDR + depth, cull back, in two draws (RenderFrame). The depth prepass has no PS and reads
    // positions alone (shadow.hlsl pass 1), depth LESS with writes; the shaded draw tests EQUAL without writes, so the
    // scene shader runs once per pixel. Both compute the same precise expression from the same position bits with the
    // same raster state, so their depths are bit-identical.
    d = base;
    d.VS = {sceneVs.data(), sceneVs.size()};
    d.PS = {scenePs.data(), scenePs.size()};
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = kHdrFormat;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    d.SampleDesc.Count = samples_;   // scene, sky and transparent share the scene targets
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC z = d;
        z.VS = {shadowVs.data(), shadowVs.size()};   // pass 1 of shadow.hlsl: positions alone
        z.PS = {};
        z.NumRenderTargets = 0;
        z.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
        z.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
        build(z, psoScenePrepass_, "scene depth prepass");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC e = d;
        e.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
        e.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        build(e, psoScene_, "scene");
    }

    // Sky: fullscreen triangle at z = w, LESS_EQUAL, no depth write.
    d.VS = {skyVs.data(), skyVs.size()};
    d.PS = {skyPs.data(), skyPs.size()};
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    build(d, psoSky_, "sky");

    // Transparent: scene shaders, premultiplied alpha over the lit frame, depth test without writes,
    // both faces (glass is seen from inside rooms too).
    // WARP can stall on the shared pixel shader here. The specialized variant
    // keeps the transparent shading and omits the unreachable opaque path.
    const auto transparentPs = LoadShader(L"scene.transparent.ps");
    d = base;
    d.VS = {sceneVs.data(), sceneVs.size()};
    d.PS = {transparentPs.data(), transparentPs.size()};
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = kHdrFormat;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    d.SampleDesc.Count = samples_;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    D3D12_RENDER_TARGET_BLEND_DESC& bl = d.BlendState.RenderTarget[0];
    bl.BlendEnable = TRUE;
    bl.SrcBlend = D3D12_BLEND_ONE;
    bl.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    bl.BlendOp = D3D12_BLEND_OP_ADD;
    bl.SrcBlendAlpha = D3D12_BLEND_ONE;
    bl.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    bl.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    build(d, psoTransparent_, "transparent");

    if (samples_ > 1)
    {
        // Pass 11: the averaged glass layer over SceneHDR, with the blend above and no alpha writes (puddle tags).
        const auto compositeVs = LoadShader(L"aa_composite.vs"), compositePs = LoadShader(L"aa_composite.ps");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC c = d;
        c.VS = {compositeVs.data(), compositeVs.size()};
        c.PS = {compositePs.data(), compositePs.size()};
        c.SampleDesc.Count = 1;
        c.DepthStencilState.DepthEnable = FALSE;
        c.DSVFormat = DXGI_FORMAT_UNKNOWN;
        c.NumRenderTargets = 2;
        c.RTVFormats[1] = kGlowFormat;   // the same blend and mask for both
        c.BlendState.RenderTarget[0].RenderTargetWriteMask =
            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
        build(c, psoAaComposite_, "aa composite");

        // Pass 10: colour, puddle tag and depth of every pixel (SV_Depth, no test).
        const auto resolveVs = LoadShader(L"aa_resolve.vs"), resolvePs = LoadShader(L"aa_resolve.ps");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC r = base;
        r.VS = {resolveVs.data(), resolveVs.size()};
        r.PS = {resolvePs.data(), resolvePs.size()};
        r.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        r.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        r.NumRenderTargets = 2;
        r.RTVFormats[0] = kHdrFormat;
        r.RTVFormats[1] = kGlowFormat;
        r.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        build(r, psoAaResolve_, "aa resolve");
    }

    // Post: HDR -> backbuffer, no depth.
    d = base;
    d.VS = {postVs.data(), postVs.size()};
    d.PS = {postPs.data(), postPs.size()};
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.DepthStencilState.DepthEnable = FALSE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = kBackbufferFormat;
    d.DSVFormat = DXGI_FORMAT_UNKNOWN;
    build(d, psoPost_, "post");

    // Bloom downsample: fullscreen, no depth, HDR format.
    d.VS = {bloomVs.data(), bloomVs.size()};
    d.PS = {bloomPs.data(), bloomPs.size()};
    d.RTVFormats[0] = kHdrFormat;
    build(d, psoBloom_, "bloom");

    // Mirrored puddles: compute on the same root signature (both parameters are visible to all stages).
    if (pprSupported_)
    {
        auto buildCs = [&](const wchar_t* file, ComPtr<ID3D12PipelineState>& pso, const char* what) {
            auto cs = LoadShader(file);
            D3D12_COMPUTE_PIPELINE_STATE_DESC c = {};
            c.pRootSignature = rootSig_.Get();
            c.CS = {cs.data(), cs.size()};
            HRESULT hr = device_->CreateComputePipelineState(&c, IID_PPV_ARGS(&pso));
            if (FAILED(hr)) Fail(std::string("compute pipeline '") + what + "': " + HrText(hr));
        };
        buildCs(L"reflect_plane.ProjectCS", psoPprProject_, "ppr project");
        buildCs(L"reflect_plane.ResolveCS", psoPprResolve_, "ppr resolve");
    }
}

void Renderer::CreateShadowMap()
{
    const uint32_t n = std::max(64u, desc_.shadowMapSize);
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC td = Tex2DDesc(DXGI_FORMAT_R32_TYPELESS, n, n, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    D3D12_CLEAR_VALUE cv = {};
    cv.Format = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth = 1.0f;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, kSrvState, &cv, IID_PPV_ARGS(&shadowMap_)));
    shadowMap_->SetName(L"ShadowMap");

    D3D12_DEPTH_STENCIL_VIEW_DESC dv = {};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += static_cast<SIZE_T>(kDsvShadow) * dsvStride_;
    device_->CreateDepthStencilView(shadowMap_.Get(), &dv, dsv);

    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(shadowMap_.Get(), &sv, SrvCpu(SLOT_SHADOWMAP));

    // Six-face depth for the shadowed indoor lamp.
    const uint32_t ln = std::max(64u, desc_.lampShadowSize);
    D3D12_RESOURCE_DESC ld = Tex2DDesc(DXGI_FORMAT_R32_TYPELESS, ln, ln, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    ld.DepthOrArraySize = 6;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &ld, kSrvState, &cv, IID_PPV_ARGS(&lampShadow_)));
    lampShadow_->SetName(L"LampShadow");
    for (uint32_t f = 0; f < 6; ++f)
    {
        D3D12_DEPTH_STENCIL_VIEW_DESC fv = {};
        fv.Format = DXGI_FORMAT_D32_FLOAT;
        fv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        fv.Texture2DArray.FirstArraySlice = f;
        fv.Texture2DArray.ArraySize = 1;
        D3D12_CPU_DESCRIPTOR_HANDLE fd = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        fd.ptr += static_cast<SIZE_T>(kDsvLampFace0 + f) * dsvStride_;
        device_->CreateDepthStencilView(lampShadow_.Get(), &fv, fd);
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC lv = {};
    lv.Format = DXGI_FORMAT_R32_FLOAT;
    lv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    lv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    lv.Texture2DArray.MipLevels = 1;
    lv.Texture2DArray.ArraySize = 6;
    device_->CreateShaderResourceView(lampShadow_.Get(), &lv, SrvCpu(SLOT_LAMP_SHADOW));
}

void Renderer::CreateSizeDependent()
{
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < kFrames; ++i)
    {
        SW_CHECK(swapchain_->GetBuffer(i, IID_PPV_ARGS(&backbuffers_[i])));
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtv;
        h.ptr += static_cast<SIZE_T>(i) * rtvStride_;
        device_->CreateRenderTargetView(backbuffers_[i].Get(), nullptr, h);
    }

    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    // The UAV flag only while mirrored puddles can run (step 0 measured no cost from the flag alone, but the default
    // build keeps today's resource exactly).
    const D3D12_RESOURCE_FLAGS hdrFlags = pprSupported_ ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                                                        : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_RESOURCE_DESC hd = Tex2DDesc(kHdrFormat, width_, height_, 1, hdrFlags);
    D3D12_CLEAR_VALUE hcv = {};
    hcv.Format = kHdrFormat;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &hd, kSrvState, &hcv, IID_PPV_ARGS(&hdr_)));
    hdr_->SetName(L"SceneHDR");
    D3D12_CPU_DESCRIPTOR_HANDLE hr = rtv;
    hr.ptr += static_cast<SIZE_T>(kRtvHdr) * rtvStride_;
    device_->CreateRenderTargetView(hdr_.Get(), nullptr, hr);
    device_->CreateShaderResourceView(hdr_.Get(), nullptr, SrvCpu(SLOT_SCENE_HDR));

    // Bloom levels: every source pixel is averaged into them, so small lights can't slip between taps.
    const uint32_t bw[2] = {BloomW(0), BloomW(1)}, bh[2] = {BloomH(0), BloomH(1)};
    const uint32_t brtv[2] = {kRtvBloomQ, kRtvBloomS}, bslot[2] = {SLOT_BLOOM_QUARTER, SLOT_BLOOM_SIXTEENTH};
    for (int l = 0; l < 2; ++l)
    {
        D3D12_RESOURCE_DESC bd = Tex2DDesc(kHdrFormat, bw[l], bh[l], 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &bd, kSrvState, &hcv, IID_PPV_ARGS(&bloom_[l])));
        bloom_[l]->SetName(l == 0 ? L"BloomQuarter" : L"BloomSixteenth");
        D3D12_CPU_DESCRIPTOR_HANDLE br = rtv;
        br.ptr += static_cast<SIZE_T>(brtv[l]) * rtvStride_;
        device_->CreateRenderTargetView(bloom_[l].Get(), nullptr, br);
        device_->CreateShaderResourceView(bloom_[l].Get(), nullptr, SrvCpu(bslot[l]));
    }

    D3D12_RESOURCE_DESC dd = Tex2DDesc(DXGI_FORMAT_R32_TYPELESS, width_, height_, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    D3D12_CLEAR_VALUE dcv = {};
    dcv.Format = DXGI_FORMAT_D32_FLOAT;
    dcv.DepthStencil.Depth = 1.0f;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &dd, kSrvState, &dcv, IID_PPV_ARGS(&depth_)));
    depth_->SetName(L"SceneDepth");
    D3D12_DEPTH_STENCIL_VIEW_DESC dv = {};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += static_cast<SIZE_T>(kDsvDepth) * dsvStride_;
    device_->CreateDepthStencilView(depth_.Get(), &dv, dsv);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(depth_.Get(), &sv, SrvCpu(SLOT_SCENE_DEPTH));
    CreatePprSizeDependent();
    CreateMsaaSizeDependent();
}

void Renderer::CreateMsaaSizeDependent()
{
    if (samples_ <= 1) return;
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC cd = Tex2DDesc(kHdrFormat, width_, height_, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    cd.SampleDesc.Count = samples_;
    D3D12_CLEAR_VALUE cv = {};
    cv.Format = kHdrFormat;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &cd, kSrvState, &cv, IID_PPV_ARGS(&hdrMs_)));
    hdrMs_->SetName(L"SceneHDR MS");
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(kRtvHdrMs) * rtvStride_;
    device_->CreateRenderTargetView(hdrMs_.Get(), nullptr, rtv);
    device_->CreateShaderResourceView(hdrMs_.Get(), nullptr, SrvCpu(SLOT_SCENE_HDR_MS));

    D3D12_RESOURCE_DESC dd = Tex2DDesc(DXGI_FORMAT_R32_TYPELESS, width_, height_, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    dd.SampleDesc.Count = samples_;
    cv = {};
    cv.Format = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth = 1.0f;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &dd, kSrvState, &cv, IID_PPV_ARGS(&depthMs_)));
    depthMs_->SetName(L"SceneDepth MS");
    D3D12_DEPTH_STENCIL_VIEW_DESC dv = {};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += static_cast<SIZE_T>(kDsvDepthMs) * dsvStride_;
    device_->CreateDepthStencilView(depthMs_.Get(), &dv, dsv);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    device_->CreateShaderResourceView(depthMs_.Get(), &sv, SrvCpu(SLOT_SCENE_DEPTH_MS));

    D3D12_RESOURCE_DESC gd = Tex2DDesc(kGlowFormat, width_, height_, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    cv = {};
    cv.Format = kGlowFormat;
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &gd, kSrvState, &cv, IID_PPV_ARGS(&aaGlow_)));
    aaGlow_->SetName(L"AA glow");
    rtv.ptr += static_cast<SIZE_T>(kRtvAaGlow - kRtvHdrMs) * rtvStride_;
    device_->CreateRenderTargetView(aaGlow_.Get(), nullptr, rtv);
    device_->CreateShaderResourceView(aaGlow_.Get(), nullptr, SrvCpu(SLOT_AA_GLOW));
    const D3D12_RESOURCE_DESC all[3] = {cd, dd, gd};
    Log("msaa: %ux targets at %ux%u, %.1f MB", samples_, width_, height_,
        static_cast<double>(device_->GetResourceAllocationInfo(0, 3, all).SizeInBytes) / 1048576.0);
}

// The winner map and the two UAVs for the current size. A size whose map does not fit the key turns the feature off
// for that size only (logged); the next resize tries again.
void Renderer::CreatePprSizeDependent()
{
    pprReady_ = false;
    pprMap_.Reset();
    if (!pprSupported_) return;
    if (!PprGridSupported(width_, height_, PPR_SCALE))
    {
        Log("ppr: off at %ux%u: a %ux%u winner map exceeds the key's %u blocks", width_, height_, PprGridDim(width_, PPR_SCALE),
            PprGridDim(height_, PPR_SCALE), PPR_MAX_BLOCKS);
        return;
    }
    pprGridW_ = PprGridDim(width_, PPR_SCALE);
    pprGridH_ = PprGridDim(height_, PPR_SCALE);
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC md = Tex2DDesc(DXGI_FORMAT_R32_UINT, pprGridW_, pprGridH_, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &md, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                              IID_PPV_ARGS(&pprMap_)));
    pprMap_->SetName(L"PprWinnerMap");

    D3D12_UNORDERED_ACCESS_VIEW_DESC mu = {};
    mu.Format = DXGI_FORMAT_R32_UINT;
    mu.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device_->CreateUnorderedAccessView(pprMap_.Get(), nullptr, &mu, SrvCpu(SLOT_PPR_INDEX_UAV));
    if (!pprCpuHeap_)
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd = {};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = 1;
        SW_CHECK(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&pprCpuHeap_)));
    }
    device_->CreateUnorderedAccessView(pprMap_.Get(), nullptr, &mu, pprCpuHeap_->GetCPUDescriptorHandleForHeapStart());
    D3D12_SHADER_RESOURCE_VIEW_DESC ms = {};
    ms.Format = DXGI_FORMAT_R32_UINT;
    ms.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    ms.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    ms.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(pprMap_.Get(), &ms, SrvCpu(SLOT_PPR_INDEX_SRV));
    D3D12_UNORDERED_ACCESS_VIEW_DESC hu = {};
    hu.Format = kHdrFormat;
    hu.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device_->CreateUnorderedAccessView(hdr_.Get(), nullptr, &hu, SrvCpu(SLOT_SCENE_HDR_UAV));
    pprReady_ = true;
}

void Renderer::Resize(uint32_t width, uint32_t height)
{
    width = std::max(1u, width);
    height = std::max(1u, height);
    if (width == width_ && height == height_) return;
    WaitIdle();
    for (auto& b : backbuffers_) b.Reset();
    hdr_.Reset();
    for (auto& b : bloom_) b.Reset();
    depth_.Reset();
    hdrMs_.Reset();
    depthMs_.Reset();
    aaGlow_.Reset();
    pprMap_.Reset();
    captureBuffer_.Reset();
    SW_CHECK(swapchain_->ResizeBuffers(kFrames, width, height, kBackbufferFormat, 0));
    width_ = width;
    height_ = height;
    CreateSizeDependent();
    Log("resized to %ux%u", width_, height_);
}

D3D12_CPU_DESCRIPTOR_HANDLE Renderer::SrvCpu(uint32_t slot) const
{
    D3D12_CPU_DESCRIPTOR_HANDLE h = srvHeap_->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(slot) * srvStride_;
    return h;
}

// --------------------------------------------------------------------------- static upload

void Renderer::UploadTextures(std::vector<TextureData> texSets, TextureData sky)
{
    const double t0 = NowSeconds();
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    // Textures: TEXSET_MAPS per loaded set (texset_shared.h order), then the sky.
    if (texSets.size() % TEXSET_MAPS != 0 || texSets.size() > static_cast<size_t>(TEXSET_MAX) * TEXSET_MAPS)
        Fail("UploadTextures: " + std::to_string(texSets.size()) + " texture-set images is not a whole number of sets");
    std::vector<TextureData*> texData;
    for (auto& t : texSets) texData.push_back(&t);
    texData.push_back(&sky);
    textures_.clear();
    textures_.resize(texSets.size());

    // One resource per image and its copy footprints. Resident size from the device, summed for the log.
    struct TexLayout { std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp; std::vector<UINT> rows; std::vector<UINT64> rowBytes; uint64_t bytes; };
    std::vector<TexLayout> layouts(texData.size());
    uint64_t texVram = 0, skyVram = 0, largest = 0;
    for (size_t i = 0; i < texData.size(); ++i)
    {
        const TextureData& t = *texData[i];
        if (t.mips.empty()) Fail("texture " + std::to_string(i) + " has no data");
        D3D12_RESOURCE_DESC td = Tex2DDesc(t.format, t.width, t.height, static_cast<uint16_t>(t.mips.size()), D3D12_RESOURCE_FLAG_NONE);
        ComPtr<ID3D12Resource>& res = i < texSets.size() ? textures_[i] : sky_;
        SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&res)));
        (i < texSets.size() ? texVram : skyVram) += device_->GetResourceAllocationInfo(0, 1, &td).SizeInBytes;
        TexLayout& L = layouts[i];
        const UINT n = static_cast<UINT>(t.mips.size());
        L.fp.resize(n);
        L.rows.resize(n);
        L.rowBytes.resize(n);
        device_->GetCopyableFootprints(&td, 0, n, 0, L.fp.data(), L.rows.data(), L.rowBytes.data(), &L.bytes);
        largest = std::max(largest, L.bytes);
    }

    // One staging buffer, refilled batch by batch. With 14 sets the images are about 1 GB; staging them all at once
    // would double the peak memory. Each image's CPU copy is freed as soon as it is staged.
    constexpr uint64_t kStagingBatch = 256ull << 20;
    const uint64_t stagingSize = std::max(kStagingBatch, largest);
    ComPtr<ID3D12Resource> upload;
    D3D12_HEAP_PROPERTIES up = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC ud = BufferDesc(stagingSize);
    SW_CHECK(device_->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)));
    uint8_t* mapped = nullptr;
    D3D12_RANGE noRead = {0, 0};
    SW_CHECK(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)));

    SW_CHECK(allocators_[0]->Reset());
    SW_CHECK(list_->Reset(allocators_[0].Get(), nullptr));
    uint32_t batches = 1;
    uint64_t staged = 0;
    auto submitBatch = [&](bool reopen) {
        FlushBarriers();
        SW_CHECK(list_->Close());
        ID3D12CommandList* lists[] = {list_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitIdle();
        if (!reopen) return;
        SW_CHECK(allocators_[0]->Reset());
        SW_CHECK(list_->Reset(allocators_[0].Get(), nullptr));
        ++batches;
    };

    uint64_t offset = 0;
    for (size_t i = 0; i < texData.size(); ++i)
    {
        TextureData& t = *texData[i];
        const TexLayout& L = layouts[i];
        uint64_t base = AlignUp(offset, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
        if (base + L.bytes > stagingSize)
        {
            submitBatch(true);
            base = 0;
        }
        ID3D12Resource* res = i < texSets.size() ? textures_[i].Get() : sky_.Get();
        for (size_t m = 0; m < t.mips.size(); ++m)
        {
            const auto& fp = L.fp[m];
            const size_t srcPitch = t.MipPitch(m);
            if (L.rows[m] != t.MipRows(m) || L.rowBytes[m] != srcPitch || t.mips[m].size() != t.MipBytes(m))
                Fail("texture mip layout disagrees with the D3D12 copy footprint");
            uint8_t* dst = mapped + base + fp.Offset;
            for (UINT r = 0; r < L.rows[m]; ++r)
                memcpy(dst + static_cast<size_t>(r) * fp.Footprint.RowPitch, t.mips[m].data() + r * srcPitch, srcPitch);
            D3D12_TEXTURE_COPY_LOCATION from = {};
            from.pResource = upload.Get();
            from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            from.PlacedFootprint = fp;
            from.PlacedFootprint.Offset += base;
            D3D12_TEXTURE_COPY_LOCATION to = {};
            to.pResource = res;
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.SubresourceIndex = static_cast<UINT>(m);
            list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        Transition(res, D3D12_RESOURCE_STATE_COPY_DEST, kSrvState);
        offset = base + L.bytes;
        staged += L.bytes;
        t = {};   // staged: the CPU copy is no longer needed
    }
    submitBatch(false);
    upload->Unmap(0, nullptr);

    // Set s, map k at TexSetSlot(s, k). Sets past the loaded ones keep the null SRV from Init (they read 0).
    for (size_t i = 0; i < textures_.size(); ++i)
        device_->CreateShaderResourceView(textures_[i].Get(), nullptr,
                                          SrvCpu(TexSetSlot(static_cast<uint>(i / TEXSET_MAPS), static_cast<uint>(i % TEXSET_MAPS))));
    device_->CreateShaderResourceView(sky_.Get(), nullptr, SrvCpu(SLOT_SKY));
    Log("uploaded %zu textures (%.1f MB through a %.0f MB staging buffer in %u batches) in %.0f ms", texData.size(),
        static_cast<double>(staged) / 1048576.0, static_cast<double>(stagingSize) / 1048576.0, batches,
        (NowSeconds() - t0) * 1000.0);
    Log("texture VRAM: %.1f MB for %zu texture sets (%zu images), %.1f MB sky, %.1f MB in all", static_cast<double>(texVram) / 1048576.0,
        texSets.size() / TEXSET_MAPS, texSets.size(), static_cast<double>(skyVram) / 1048576.0,
        static_cast<double>(texVram + skyVram) / 1048576.0);
}

void Renderer::UploadScene(const SceneGeometry& scene, const std::vector<MaterialGPU>& materials)
{
    const double t0 = NowSeconds();
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);

    struct BufferJob { ComPtr<ID3D12Resource>* res; const void* data; uint64_t size; D3D12_RESOURCE_STATES state; const wchar_t* name; };
    PointLight dummyLight = {};
    // The shadowed indoor lamp: the first light with shadowSlot = 1 (see LampShadowGPU).
    LampShadowGPU lamp = {};
    for (const PointLight& l : scene.lights)
    {
        if (l.shadowSlot < 0.5f || l.shadowSlot > 1.5f) continue;
        const XMVECTOR eye = XMLoadFloat3(&l.pos);
        static const XMFLOAT3 kDirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const XMFLOAT3 kUps[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
        lamp.nearZ = 0.03f;
        lamp.farZ = std::max(l.range, 0.5f);
        const XMMATRIX proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(kLampShadowFovDegrees), 1.0f, lamp.nearZ, lamp.farZ);
        for (int f = 0; f < 6; ++f)
        {
            const XMMATRIX view = XMMatrixLookToLH(eye, XMLoadFloat3(&kDirs[f]), XMLoadFloat3(&kUps[f]));
            XMStoreFloat4x4(&lamp.viewProj[f], XMMatrixMultiply(view, proj));
        }
        lamp.pos = l.pos;
        lamp.active = 1.0f;
        lamp.texel = 1.0f / static_cast<float>(std::max(64u, desc_.lampShadowSize));
        lampShadowPending_ = true;
        Log("lamp shadow: light at (%.2f, %.2f, %.2f), range %.1f m, %u px faces", l.pos.x, l.pos.y, l.pos.z, l.range,
            std::max(64u, desc_.lampShadowSize));
        break;
    }
    MaterialGPU dummyMaterial = {};
    const float4 dummyBake = {0, 0, 0, 0};   // header of an empty bake: bake.hlsli reads "no bake"
    if (!scene.bake.empty()) Log("bake: %zu float4 (%.2f MB)", scene.bake.size(), scene.bake.size() * sizeof(float4) / 1048576.0);
    Vertex dummyVertex = {};
    uint32_t dummyIndex = 0;
    const auto& verts = scene.mesh.vertices;
    // One index buffer: opaque triangles, then the transparent ones, then the opaque triangles again in reverse
    // triangle order (each keeps its winding) for the shaded draw of the scene pass. Why reversed: with LESS and no
    // prepass, of two exactly coplanar fragments the one drawn first stays; at EQUAL both pass and the one drawn last
    // stays. Drawing in reverse makes that the original first one, so the picture is the same as without a prepass.
    const auto& opaque = scene.mesh.indices;
    std::vector<uint32_t> inds;
    const DepthMesh depth = BuildDepthMesh(verts, opaque);
    inds.reserve(3 * opaque.size() + scene.transparentIndices.size());
    inds.insert(inds.end(), opaque.begin(), opaque.end());
    inds.insert(inds.end(), scene.transparentIndices.begin(), scene.transparentIndices.end());
    for (size_t t = opaque.size() / 3; t-- > 0;)
        inds.insert(inds.end(), opaque.begin() + 3 * t, opaque.begin() + 3 * t + 3);
    inds.insert(inds.end(), depth.indices.begin(), depth.indices.end());
    std::vector<BufferJob> buffers = {
        {&vertexBuffer_, verts.empty() ? static_cast<const void*>(&dummyVertex) : verts.data(),
         sizeof(Vertex) * std::max<size_t>(verts.size(), 1), kSrvState, L"Vertices"},
        {&indexBuffer_, inds.empty() ? static_cast<const void*>(&dummyIndex) : inds.data(),
         sizeof(uint32_t) * std::max<size_t>(inds.size(), 1), D3D12_RESOURCE_STATE_INDEX_BUFFER, L"Indices"},
        {&materialBuffer_, materials.empty() ? static_cast<const void*>(&dummyMaterial) : materials.data(),
         sizeof(MaterialGPU) * std::max<size_t>(materials.size(), 1), kSrvState, L"Materials"},
        {&lightBuffer_, scene.lights.empty() ? static_cast<const void*>(&dummyLight) : scene.lights.data(),
         sizeof(PointLight) * std::max<size_t>(scene.lights.size(), 1), kSrvState, L"Lights"},
        {&lampShadowData_, &lamp, sizeof(LampShadowGPU), kSrvState, L"LampShadowData"},
        {&positionBuffer_, depth.positions.empty() ? static_cast<const void*>(&dummyVertex) : depth.positions.data(),
         sizeof(float3) * std::max<size_t>(depth.positions.size(), 1), kSrvState, L"Positions"},
        {&bakeBuffer_, scene.bake.empty() ? static_cast<const void*>(&dummyBake) : scene.bake.data(),
         sizeof(float4) * std::max<size_t>(scene.bake.size(), 1), kSrvState, L"Bake"},
    };

    uint64_t total = 0;
    for (auto& b : buffers) total = AlignUp(total, 512) + b.size;
    ComPtr<ID3D12Resource> upload;
    D3D12_HEAP_PROPERTIES up = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC ud = BufferDesc(total);
    SW_CHECK(device_->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)));
    uint8_t* mapped = nullptr;
    D3D12_RANGE noRead = {0, 0};
    SW_CHECK(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)));
    SW_CHECK(allocators_[0]->Reset());
    SW_CHECK(list_->Reset(allocators_[0].Get(), nullptr));
    uint64_t offset = 0;
    for (auto& b : buffers)
    {
        offset = AlignUp(offset, 512);
        D3D12_RESOURCE_DESC bd = BufferDesc(b.size);
        SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(b.res->ReleaseAndGetAddressOf())));
        (*b.res)->SetName(b.name);
        memcpy(mapped + offset, b.data, b.size);
        list_->CopyBufferRegion(b.res->Get(), 0, upload.Get(), offset, b.size);
        Transition(b.res->Get(), D3D12_RESOURCE_STATE_COPY_DEST, b.state);
        offset += b.size;
    }
    FlushBarriers();
    upload->Unmap(0, nullptr);
    SW_CHECK(list_->Close());
    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    WaitIdle();

    // Fixed-slot SRVs.
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Format = DXGI_FORMAT_UNKNOWN;
    sv.Buffer.NumElements = static_cast<UINT>(std::max<size_t>(verts.size(), 1));
    sv.Buffer.StructureByteStride = sizeof(Vertex);
    device_->CreateShaderResourceView(vertexBuffer_.Get(), &sv, SrvCpu(SLOT_VERTICES));
    sv.Buffer.NumElements = static_cast<UINT>(std::max<size_t>(materials.size(), 1));
    sv.Buffer.StructureByteStride = sizeof(MaterialGPU);
    device_->CreateShaderResourceView(materialBuffer_.Get(), &sv, SrvCpu(SLOT_MATERIALS));
    sv.Buffer.NumElements = static_cast<UINT>(std::max<size_t>(scene.lights.size(), 1));
    sv.Buffer.StructureByteStride = sizeof(PointLight);
    device_->CreateShaderResourceView(lightBuffer_.Get(), &sv, SrvCpu(SLOT_LIGHTS));
    sv.Buffer.NumElements = 1;
    sv.Buffer.StructureByteStride = sizeof(LampShadowGPU);
    device_->CreateShaderResourceView(lampShadowData_.Get(), &sv, SrvCpu(SLOT_LAMP_SHADOW_DATA));
    sv.Buffer.NumElements = static_cast<UINT>(std::max<size_t>(scene.bake.size(), 1));
    sv.Buffer.StructureByteStride = sizeof(float4);
    device_->CreateShaderResourceView(bakeBuffer_.Get(), &sv, SrvCpu(SLOT_BAKE));
    sv.Buffer.NumElements = static_cast<UINT>(std::max<size_t>(depth.positions.size(), 1));
    sv.Buffer.StructureByteStride = sizeof(float3);
    device_->CreateShaderResourceView(positionBuffer_.Get(), &sv, SrvCpu(SLOT_POSITIONS));

    ibv_.BufferLocation = indexBuffer_->GetGPUVirtualAddress();
    ibv_.SizeInBytes = static_cast<UINT>(sizeof(uint32_t) * std::max<size_t>(inds.size(), 1));
    ibv_.Format = DXGI_FORMAT_R32_UINT;
    indexCount_ = static_cast<uint32_t>(opaque.size());   // a triangle list: a multiple of 3
    transparentCount_ = static_cast<uint32_t>(scene.transparentIndices.size());
    depthStart_ = static_cast<uint32_t>(2 * opaque.size() + scene.transparentIndices.size());
    runs_ = BuildRuns(verts, opaque);
    Log("depth mesh: %zu positions for %zu vertices", depth.positions.size(), verts.size());
    reversedStart_ = static_cast<uint32_t>(opaque.size() + scene.transparentIndices.size());
    Log("uploaded %zu vertices, %zu indices, %zu materials, %zu lights (%.1f MB staging) in %.0f ms", verts.size(),
        inds.size(), materials.size(), scene.lights.size(), static_cast<double>(total) / 1048576.0, (NowSeconds() - t0) * 1000.0);
    UploadSnowGround(scene.snowGround);
}

// The ground snow map: one RGBA8 texture with its CPU mips (street_snow.cpp). No map: the slot keeps its null SRV and
// snowMapCellsPerM stays 0, which the shader reads as "no map".
void Renderer::UploadSnowGround(const SceneGeometry::SnowGround& map)
{
    if (map.mips.empty() || map.width == 0 || map.height == 0 || map.cellsPerM <= 0.0f) return;
    const UINT n = static_cast<UINT>(map.mips.size());
    for (UINT m = 0; m < n; ++m)
        if (map.mips[m].size() != static_cast<size_t>(std::max(1u, map.width >> m)) * std::max(1u, map.height >> m))
            Fail("snow ground map: mip " + std::to_string(m) + " has the wrong size");
    D3D12_HEAP_PROPERTIES def = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC td = Tex2DDesc(DXGI_FORMAT_R8G8B8A8_UNORM, map.width, map.height, static_cast<uint16_t>(n), D3D12_RESOURCE_FLAG_NONE);
    SW_CHECK(device_->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&snowGround_)));
    snowGround_->SetName(L"SnowGround");
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(n);
    std::vector<UINT> rows(n);
    std::vector<UINT64> rowBytes(n);
    UINT64 bytes = 0;
    device_->GetCopyableFootprints(&td, 0, n, 0, fp.data(), rows.data(), rowBytes.data(), &bytes);
    ComPtr<ID3D12Resource> upload;
    D3D12_HEAP_PROPERTIES up = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC ud = BufferDesc(bytes);
    SW_CHECK(device_->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)));
    uint8_t* mapped = nullptr;
    D3D12_RANGE noRead = {0, 0};
    SW_CHECK(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)));
    SW_CHECK(allocators_[0]->Reset());
    SW_CHECK(list_->Reset(allocators_[0].Get(), nullptr));
    for (UINT m = 0; m < n; ++m)
    {
        for (UINT r = 0; r < rows[m]; ++r)
            memcpy(mapped + fp[m].Offset + static_cast<size_t>(r) * fp[m].Footprint.RowPitch,
                   map.mips[m].data() + static_cast<size_t>(r) * fp[m].Footprint.Width, rowBytes[m]);
        D3D12_TEXTURE_COPY_LOCATION from = {};
        from.pResource = upload.Get();
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = fp[m];
        D3D12_TEXTURE_COPY_LOCATION to = {};
        to.pResource = snowGround_.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.SubresourceIndex = m;
        list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
    Transition(snowGround_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kSrvState);
    FlushBarriers();
    upload->Unmap(0, nullptr);
    SW_CHECK(list_->Close());
    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    WaitIdle();
    device_->CreateShaderResourceView(snowGround_.Get(), nullptr, SrvCpu(SLOT_SNOW_GROUND));
    snowMapX0_ = map.x0;
    snowMapZ0_ = map.z0;
    snowMapCellsPerM_ = map.cellsPerM;
    Log("snow ground map: %ux%u, %u mips, %.1f MB VRAM", map.width, map.height, n,
        static_cast<double>(device_->GetResourceAllocationInfo(0, 1, &td).SizeInBytes) / 1048576.0);
}

// --------------------------------------------------------------------------- frame

void Renderer::Transition(ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    if (before == after) return;
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    barriers_.push_back(b);
}

void Renderer::FlushBarriers()
{
    if (barriers_.empty()) return;
    list_->ResourceBarrier(static_cast<UINT>(barriers_.size()), barriers_.data());
    barriers_.clear();
}

void Renderer::CheckDeviceRemoved(HRESULT hr, const char* what)
{
    if (SUCCEEDED(hr)) return;
    debugLog_.Drain();  // the layer's account of what went wrong lands in the log before the failure line
    HRESULT reason = device_ ? device_->GetDeviceRemovedReason() : S_OK;
    if (desc_.warp && device_)
    {
        Log("WARP %s: device reason %s, last observed completed fence %llu, last issued fence %llu.",
            what, HrText(reason).c_str(), static_cast<unsigned long long>(warpLastCompletedFence_),
            static_cast<unsigned long long>(fenceCounter_));
        PROCESS_MEMORY_COUNTERS memory = {};
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
            Log("WARP process peak working set %llu bytes, peak commit %llu bytes.",
                static_cast<unsigned long long>(memory.PeakWorkingSetSize),
                static_cast<unsigned long long>(memory.PeakPagefileUsage));
    }
    Fail(std::string(what) + " failed: " + HrText(hr) + (FAILED(reason) ? ", device removed: " + HrText(reason) : std::string()));
}

void Renderer::CollectTimings(uint32_t slot)
{
    if (!timingPending_[slot]) return;
    timingPending_[slot] = false;

    double gpuTotal = 0;
    if (timingSum_.gpuAvailable)
    {
        const size_t first = static_cast<size_t>(slot) * kTimestampsPerFrame;
        D3D12_RANGE range = {first * sizeof(uint64_t), (first + kTimestampsPerFrame) * sizeof(uint64_t)};
        uint64_t* timestamps = nullptr;
        if (FAILED(queryReadback_->Map(0, &range, reinterpret_cast<void**>(&timestamps)))) return;
        const uint64_t* t = timestamps + first;
        for (size_t pass = 0; pass < timingSum_.passes.size(); ++pass)
        {
            const double gpuMs = t[pass + 1] > t[pass] ? static_cast<double>(t[pass + 1] - t[pass]) * timestampPeriodMs_ : 0.0;
            timingSum_.passes[pass].gpuMs += gpuMs;
            gpuTotal += gpuMs;
        }
        D3D12_RANGE noWrite = {0, 0};
        queryReadback_->Unmap(0, &noWrite);
    }
    for (size_t pass = 0; pass < timingSum_.passes.size(); ++pass)
        timingSum_.passes[pass].cpuMs += frameCpuMs_[slot][pass];
    ++timingSum_.frames;

    // WaitIdle can collect swapchain slots in a different order from submission.
    if (frameFence_[slot] > lastTimingFence_)
    {
        lastTimingFence_ = frameFence_[slot];
        lastGpuMs_ = gpuTotal;
    }
}

void Renderer::ResetTimings()
{
    WaitIdle();
    const bool gpuAvailable = timingSum_.gpuAvailable;
    timingSum_ = {};
    timingSum_.gpuAvailable = gpuAvailable;
}

RenderTimings Renderer::AverageTimings() const
{
    RenderTimings average = timingSum_;
    if (average.frames)
    {
        const double n = static_cast<double>(average.frames);
        for (PassTimings& pass : average.passes)
        {
            pass.cpuMs /= n;
            pass.gpuMs /= n;
        }
    }
    return average;
}

// Records the six faces of the shadowed lamp into the open command list (pass 7). The light and the
// geometry are static, so this runs once after UploadScene; a moving object would mark it pending again.
void Renderer::RenderLampShadow()
{
    const uint32_t n = std::max(64u, desc_.lampShadowSize);
    D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(n), static_cast<float>(n), 0.0f, 1.0f};
    D3D12_RECT sc = {0, 0, static_cast<LONG>(n), static_cast<LONG>(n)};
    list_->RSSetViewports(1, &vp);
    list_->RSSetScissorRects(1, &sc);
    list_->SetPipelineState(psoLampShadow_.Get());
    Transition(lampShadow_.Get(), kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    FlushBarriers();
    for (uint32_t f = 0; f < 6; ++f)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE fd = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        fd.ptr += static_cast<SIZE_T>(kDsvLampFace0 + f) * dsvStride_;
        list_->ClearDepthStencilView(fd, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        list_->OMSetRenderTargets(0, nullptr, FALSE, &fd);
        const DrawConstants dc = {7, f, 0, 0};
        list_->SetGraphicsRoot32BitConstants(1, 4, &dc, 0);
        if (indexCount_) list_->DrawIndexedInstanced(indexCount_, 1, depthStart_, 0, 0);
    }
    Transition(lampShadow_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
    FlushBarriers();
    lampShadowPending_ = false;
}

void Renderer::RenderFrame(const FrameConstants& frame, bool capture, bool measure)
{
    const uint32_t slot = swapchain_->GetCurrentBackBufferIndex();
    WaitForFence(frameFence_[slot]);
    CollectTimings(slot);

    static_assert(sizeof(FrameConstants) <= kConstantStride, "FrameConstants outgrew its constant buffer slot");
    FrameConstants fc = frame;   // the ground snow map's placement belongs to the scene, not to the caller
    fc.snowMapX0 = snowMapX0_;
    fc.snowMapZ0 = snowMapZ0_;
    fc.snowMapCellsPerM = snowMapCellsPerM_;
    memcpy(constantsPtr_ + static_cast<size_t>(slot) * kConstantStride, &fc, sizeof(FrameConstants));
    const D3D12_GPU_VIRTUAL_ADDRESS cb = constants_->GetGPUVirtualAddress() + static_cast<uint64_t>(slot) * kConstantStride;

    SW_CHECK(allocators_[slot]->Reset());
    SW_CHECK(list_->Reset(allocators_[slot].Get(), psoShadow_.Get()));
    ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
    auto bindSceneInputs = [&] {
        list_->SetDescriptorHeaps(1, heaps);
        list_->SetGraphicsRootSignature(rootSig_.Get());
        list_->SetGraphicsRootConstantBufferView(0, cb);
        list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list_->IASetIndexBuffer(&ibv_);
    };
    bindSceneInputs();

    D3D12_CPU_DESCRIPTOR_HANDLE dsvBase = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE shadowDsv = dsvBase, depthDsv = dsvBase;
    shadowDsv.ptr += static_cast<SIZE_T>(kDsvShadow) * dsvStride_;
    depthDsv.ptr += static_cast<SIZE_T>(kDsvDepth) * dsvStride_;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvBase = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = rtvBase, bbRtv = rtvBase;
    hdrRtv.ptr += static_cast<SIZE_T>(kRtvHdr) * rtvStride_;
    // Where the scene passes draw: the multisampled pair, or hdr_ and depth_ themselves at one sample.
    const bool msaa = samples_ > 1;
    ID3D12Resource* const sceneColor = msaa ? hdrMs_.Get() : hdr_.Get();
    ID3D12Resource* const sceneDepth = msaa ? depthMs_.Get() : depth_.Get();
    D3D12_CPU_DESCRIPTOR_HANDLE sceneRtv = hdrRtv, sceneDsv = depthDsv;
    D3D12_CPU_DESCRIPTOR_HANDLE hdrAndGlow[2] = {hdrRtv, rtvBase};   // passes 10 and 11 write both
    if (msaa)
    {
        hdrAndGlow[1].ptr += static_cast<SIZE_T>(kRtvAaGlow) * rtvStride_;
        sceneRtv.ptr = rtvBase.ptr + static_cast<SIZE_T>(kRtvHdrMs) * rtvStride_;
        sceneDsv.ptr = dsvBase.ptr + static_cast<SIZE_T>(kDsvDepthMs) * dsvStride_;
    }
    bbRtv.ptr += static_cast<SIZE_T>(slot) * rtvStride_;

    auto setPass = [&](uint32_t pass) {
        DrawConstants dc = {pass, 0, 0, 0};
        list_->SetGraphicsRoot32BitConstants(1, 4, &dc, 0);
    };
    auto setViewport = [&](uint32_t w, uint32_t h) {
        D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
        D3D12_RECT sc = {0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
        list_->RSSetViewports(1, &vp);
        list_->RSSetScissorRects(1, &sc);
    };

    const bool recordGpu = measure && timingSum_.gpuAvailable;
    const UINT q = slot * kTimestampsPerFrame;
    UINT boundary = 0;
    double cpuStart = 0;
    // The same pass boundaries define CPU command recording and GPU elapsed time.
    auto stamp = [&] {
        if (!measure) return;
        const double now = NowSeconds();
        if (boundary) frameCpuMs_[slot][boundary - 1] = (now - cpuStart) * 1000.0;
        if (recordGpu) list_->EndQuery(queryHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, q + boundary);
        ++boundary;
        cpuStart = now;
    };

    if (lampShadowPending_) RenderLampShadow();  // once: static lamp and geometry, outside the timed passes

    stamp();
    // Pass 0: sun shadow map. The geometry is static, so the map stays valid until the sun moves (0.22 to 0.24 ms of
    // every frame until 2026-12-21). Anything that starts to move must clear sunShadowFor_ or get its own map.
    if (std::memcmp(&sunShadowFor_, &frame.sunViewProj, sizeof(sunShadowFor_)) != 0)
    {
        Transition(shadowMap_.Get(), kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        FlushBarriers();
        list_->ClearDepthStencilView(shadowDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        list_->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv);
        const uint32_t sm = std::max(64u, desc_.shadowMapSize);
        setViewport(sm, sm);
        setPass(0);
        if (indexCount_) list_->DrawIndexedInstanced(indexCount_, 1, depthStart_, 0, 0);
        Transition(shadowMap_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
        sunShadowFor_ = frame.sunViewProj;
    }
    stamp();

    // Pass 1: main scene into HDR.
    Transition(sceneColor, kSrvState, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(sceneDepth, kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    FlushBarriers();
    const float clear[4] = {0, 0, 0, 0};
    list_->ClearRenderTargetView(sceneRtv, clear, 0, nullptr);
    list_->ClearDepthStencilView(sceneDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    list_->OMSetRenderTargets(1, &sceneRtv, FALSE, &sceneDsv);
    setViewport(width_, height_);
    setPass(1);
    if (indexCount_ && desc_.warp)
    {
        // Keep triangle order and the same attachments across submissions. Clear only above.
        // Wait before reusing this allocator so a failed chunk is reported at its own fence.
        constexpr uint32_t chunkIndices = 64 * 1024 * 3;
        auto commitHeadroom = [] {
            PERFORMANCE_INFORMATION memory = {};
            if (!K32GetPerformanceInfo(&memory, sizeof(memory))) return std::string("unavailable");
            const auto pages = memory.CommitLimit > memory.CommitTotal ? memory.CommitLimit - memory.CommitTotal : 0;
            return std::to_string(static_cast<unsigned long long>(pages) * memory.PageSize) + " bytes";
        };
        // WARP compiles a pixel shader for the processor when it is first drawn with. For the scene shader that took over
        // 90 s on a hosted 4-core machine (run 50945224936), which is no hang: the first shaded chunk gets its own limit.
        constexpr uint32_t kFirstUseLimitS = 300, kChunkLimitS = 90;
        auto drawChunks = [&](const char* pass, ID3D12PipelineState* pso, uint32_t firstIndex, uint32_t firstLimitS) {
            for (uint32_t offset = 0; offset < indexCount_;)
            {
                const uint32_t count = std::min(chunkIndices, indexCount_ - offset);
                list_->SetPipelineState(pso);
                list_->DrawIndexedInstanced(count, 1, firstIndex + offset, 0, 0);
                const double start = NowSeconds();
                Log("WARP %s chunk [%u, %u) submitting at fence %llu, system commit headroom %s.",
                    pass, firstIndex + offset, firstIndex + offset + count,
                    static_cast<unsigned long long>(fenceCounter_ + 1), commitHeadroom().c_str());
                CheckDeviceRemoved(list_->Close(), "WARP chunk close");
                ID3D12CommandList* lists[] = {list_.Get()};
                queue_->ExecuteCommandLists(1, lists);
                Signal(slot);
                WaitForFence(frameFence_[slot], offset == 0 ? firstLimitS : kChunkLimitS);

                Log("WARP %s chunk complete: %.3f s, fence %llu, system commit headroom %s.", pass,
                    NowSeconds() - start, static_cast<unsigned long long>(warpLastCompletedFence_), commitHeadroom().c_str());
                cpuStart += NowSeconds() - start;
                offset += count;

                SW_CHECK(allocators_[slot]->Reset());
                SW_CHECK(list_->Reset(allocators_[slot].Get(), nullptr));
                bindSceneInputs();
                list_->OMSetRenderTargets(1, &sceneRtv, FALSE, &sceneDsv);
                setViewport(width_, height_);
                setPass(1);
            }
        };
        drawChunks("opaque depth", psoScenePrepass_.Get(), depthStart_, kChunkLimitS);
        drawChunks("opaque shaded", psoScene_.Get(), reversedStart_, kFirstUseLimitS);
    }
    else if (indexCount_)
    {
        // Depth first, then shade only the fragment that stays (EQUAL): without it the scene shader ran 2.6 to 2.8
        // times per visible pixel in the rooms (docs/agent-reports/perf.md). Both draws are inside the "scene" timing.
        // Only the stretches this camera can see (visible_runs.h), in list order; the shaded draw walks them backwards,
        // because triangle t of the list is triangle (count - 1 - t) of the reversed copy.
        VisibleRanges(runs_, MakeRunView(frame.viewProj, frame.cameraPos), visible_);
        if (desc_.drawEverything) visible_.assign(1, {0, indexCount_ / 3});
        list_->SetPipelineState(psoScenePrepass_.Get());
        for (const DrawRange& r : visible_) list_->DrawIndexedInstanced(3 * r.count, 1, depthStart_ + 3 * r.first, 0, 0);
        list_->SetPipelineState(psoScene_.Get());
        for (size_t i = visible_.size(); i-- > 0;)
            list_->DrawIndexedInstanced(3 * visible_[i].count, 1,
                                        reversedStart_ + indexCount_ - 3 * (visible_[i].first + visible_[i].count), 0, 0);
    }
    stamp();

    // Pass 2: sky where depth is still 1.
    list_->SetPipelineState(psoSky_.Get());
    setPass(2);
    list_->DrawInstanced(3, 1, 0, 0);
    stamp();

    // Pass 10: the samples become SceneHDR and SceneDepth, in the states the one-sample path leaves them in.
    if (msaa)
    {
        Transition(sceneColor, D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
        Transition(sceneDepth, D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
        Transition(hdr_.Get(), kSrvState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        Transition(depth_.Get(), kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        Transition(aaGlow_.Get(), kSrvState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        FlushBarriers();
        list_->OMSetRenderTargets(2, hdrAndGlow, FALSE, &depthDsv);
        DrawFullscreen(psoAaResolve_.Get(), 10);
    }
    stamp();

    // Passes 8-9: mirrored puddles between sky and transparent (stamps "ppr project", "ppr resolve" either way).
    if (pprReady_ && frame.ppr.pprGrid.w != 0u)
    {
        RecordPpr(frame, cb, stamp);
        // Back to the scene's targets for the transparent pass.
        list_->OMSetRenderTargets(1, &hdrRtv, FALSE, &depthDsv);
        list_->SetGraphicsRootSignature(rootSig_.Get());
        list_->SetGraphicsRootConstantBufferView(0, cb);
        setViewport(width_, height_);
    }
    else
    {
        stamp();
        stamp();
    }

    // Pass 6: transparent surfaces over the lit frame (no depth write).
    if (transparentCount_)
    {
        if (msaa)
        {   // the multisampled colour again, now as an empty premultiplied layer in front of the same depth
            Transition(sceneColor, kSrvState, D3D12_RESOURCE_STATE_RENDER_TARGET);
            Transition(sceneDepth, kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            FlushBarriers();
            list_->ClearRenderTargetView(sceneRtv, clear, 0, nullptr);
            list_->OMSetRenderTargets(1, &sceneRtv, FALSE, &sceneDsv);
        }
        list_->SetPipelineState(psoTransparent_.Get());
        setPass(6);
        list_->DrawIndexedInstanced(transparentCount_, 1, indexCount_, 0, 0);
        if (msaa)
        {   // pass 11
            Transition(sceneColor, D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
            Transition(sceneDepth, D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
            FlushBarriers();
            list_->OMSetRenderTargets(2, hdrAndGlow, FALSE, nullptr);
            DrawFullscreen(psoAaComposite_.Get(), 11);
        }
    }
    stamp();

    // Passes 4-5: bloom downsample, HDR -> 1/4 -> 1/16.
    Transition(hdr_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
    Transition(depth_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
    if (msaa) Transition(aaGlow_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
    const uint32_t bloomRtvIndex[2] = {kRtvBloomQ, kRtvBloomS};
    for (uint32_t l = 0; l < 2; ++l)
    {
        Transition(bloom_[l].Get(), kSrvState, D3D12_RESOURCE_STATE_RENDER_TARGET);
        FlushBarriers();
        D3D12_CPU_DESCRIPTOR_HANDLE br = rtvBase;
        br.ptr += static_cast<SIZE_T>(bloomRtvIndex[l]) * rtvStride_;
        list_->OMSetRenderTargets(1, &br, FALSE, nullptr);
        setViewport(BloomW(l), BloomH(l));
        DrawFullscreen(psoBloom_.Get(), 4 + l);
        Transition(bloom_[l].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
        stamp();
    }

    // Pass 3: post to the backbuffer.
    ID3D12Resource* bb = backbuffers_[slot].Get();
    setViewport(width_, height_);
    Transition(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    FlushBarriers();
    list_->OMSetRenderTargets(1, &bbRtv, FALSE, nullptr);
    list_->SetPipelineState(psoPost_.Get());
    setPass(3);
    list_->DrawInstanced(3, 1, 0, 0);
    stamp();

    if (capture)
    {
        D3D12_RESOURCE_DESC bd = bb->GetDesc();
        UINT64 bytes = 0;
        device_->GetCopyableFootprints(&bd, 0, 1, 0, &captureFootprint_, nullptr, nullptr, &bytes);
        if (!captureBuffer_ || captureBuffer_->GetDesc().Width < bytes)
        {
            captureBuffer_.Reset();
            D3D12_HEAP_PROPERTIES rb = HeapProps(D3D12_HEAP_TYPE_READBACK);
            D3D12_RESOURCE_DESC cd = BufferDesc(bytes);
            SW_CHECK(device_->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &cd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&captureBuffer_)));
        }
        Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        FlushBarriers();
        D3D12_TEXTURE_COPY_LOCATION to = {};
        to.pResource = captureBuffer_.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = captureFootprint_;
        D3D12_TEXTURE_COPY_LOCATION from = {};
        from.pResource = bb;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.SubresourceIndex = 0;
        list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        Transition(bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
        capturePending_ = true;
    }
    else
    {
        Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    }
    FlushBarriers();
    if (recordGpu)
        list_->ResolveQueryData(queryHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, q, kTimestampsPerFrame,
                                queryReadback_.Get(), static_cast<uint64_t>(q) * sizeof(uint64_t));
    SW_CHECK(list_->Close());

    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    HRESULT hr = swapchain_->Present(desc_.vsync ? 1 : 0, 0);
    if (hr != DXGI_STATUS_OCCLUDED) CheckDeviceRemoved(hr, "Present");
    debugLog_.Drain();
    Signal(slot);
    timingPending_[slot] = measure;
}

// A fullscreen pass of the anti-aliasing resolve or of bloom; DrawConstants.a = samples per pixel.
void Renderer::DrawFullscreen(ID3D12PipelineState* pso, uint32_t pass)
{
    const DrawConstants dc = {pass, samples_, 0, 0};
    list_->SetGraphicsRoot32BitConstants(1, 4, &dc, 0);
    list_->SetPipelineState(pso);
    list_->DrawInstanced(3, 1, 0, 0);
}

// Mirrored puddles, "Passes" 2-5 of docs/design/puddles-ppr.md. Enters with HDR as RENDER_TARGET, depth as DEPTH_WRITE
// and the map as UNORDERED_ACCESS, and leaves them in the same states.
//   clear:   the map (UAV) to PPR_KEY_EMPTY; UAV barrier.
//   project: HDR and depth as shader resources, the map as UAV (InterlockedMin). "ppr project" covers clear + project.
//   resolve: map -> shader resource (the transition orders it after the projection), HDR -> UAV (in-place, receivers
//            only), depth stays a shader resource.
//   restore: HDR -> RENDER_TARGET, depth -> DEPTH_WRITE, map -> UNORDERED_ACCESS for the next frame's clear.
void Renderer::RecordPpr(const FrameConstants& frame, D3D12_GPU_VIRTUAL_ADDRESS cb, const std::function<void()>& stamp)
{
    list_->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
    Transition(hdr_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kSrvState);
    Transition(depth_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, kSrvState);
    FlushBarriers();

    const D3D12_GPU_DESCRIPTOR_HANDLE gpuStart = srvHeap_->GetGPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE mapGpu = gpuStart;
    mapGpu.ptr += static_cast<UINT64>(SLOT_PPR_INDEX_UAV) * srvStride_;
    const UINT empty[4] = {PPR_KEY_EMPTY, PPR_KEY_EMPTY, PPR_KEY_EMPTY, PPR_KEY_EMPTY};
    list_->ClearUnorderedAccessViewUint(mapGpu, pprCpuHeap_->GetCPUDescriptorHandleForHeapStart(), pprMap_.Get(), empty, 0, nullptr);
    D3D12_RESOURCE_BARRIER uav = {};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = pprMap_.Get();
    list_->ResourceBarrier(1, &uav);

    list_->SetComputeRootSignature(rootSig_.Get());
    list_->SetComputeRootConstantBufferView(0, cb);
    const DrawConstants dc = {8, 0, 0, 0};
    list_->SetComputeRoot32BitConstants(1, 4, &dc, 0);
    list_->SetPipelineState(psoPprProject_.Get());
    list_->Dispatch((pprGridW_ + PPR_GROUP_X - 1) / PPR_GROUP_X, (pprGridH_ + PPR_GROUP_Y - 1) / PPR_GROUP_Y, 1);
    stamp();

    Transition(pprMap_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kSrvState);
    Transition(hdr_.Get(), kSrvState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    FlushBarriers();
    const uint4 rb = frame.ppr.resolveBounds;
    const uint32_t rw = rb.z > rb.x ? rb.z - rb.x : 0u, rh = rb.w > rb.y ? rb.w - rb.y : 0u;
    const DrawConstants rc = {9, 0, 0, 0};
    list_->SetComputeRoot32BitConstants(1, 4, &rc, 0);
    list_->SetPipelineState(psoPprResolve_.Get());
    if (rw && rh) list_->Dispatch((rw + PPR_GROUP_X - 1) / PPR_GROUP_X, (rh + PPR_GROUP_Y - 1) / PPR_GROUP_Y, 1);
    Transition(hdr_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(depth_.Get(), kSrvState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    Transition(pprMap_.Get(), kSrvState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    FlushBarriers();
    stamp();
}

void Renderer::ReadCapture(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height, size_t& rowPitch)
{
    if (!capturePending_) Fail("ReadCapture without a captured frame");
    WaitIdle();
    const auto& fp = captureFootprint_.Footprint;
    width = fp.Width;
    height = fp.Height;
    rowPitch = fp.RowPitch;
    // The last row is not padded to RowPitch, so the footprint ends at (h-1)*pitch + w*4.
    const size_t bytes = static_cast<size_t>(fp.RowPitch) * (fp.Height - 1) + static_cast<size_t>(fp.Width) * 4;
    uint8_t* p = nullptr;
    D3D12_RANGE range = {static_cast<SIZE_T>(captureFootprint_.Offset), static_cast<SIZE_T>(captureFootprint_.Offset + bytes)};
    if (desc_.warp)
        CheckDeviceRemoved(captureBuffer_->Map(0, &range, reinterpret_cast<void**>(&p)), "ReadCapture Map");
    else
        SW_CHECK(captureBuffer_->Map(0, &range, reinterpret_cast<void**>(&p)));
    rgba.assign(p + captureFootprint_.Offset, p + captureFootprint_.Offset + bytes);
    D3D12_RANGE noWrite = {0, 0};
    captureBuffer_->Unmap(0, &noWrite);
    capturePending_ = false;
}

void Renderer::Signal(uint32_t slot)
{
    ++fenceCounter_;
    CheckDeviceRemoved(queue_->Signal(fence_.Get(), fenceCounter_), "Signal");
    frameFence_[slot] = fenceCounter_;
}

void Renderer::WaitForFence(uint64_t value, uint32_t warpLimitS)
{
    if (desc_.warp && value != 0)
    {
        const auto completed = [this] {
            const uint64_t observed = fence_->GetCompletedValue();
            if (observed == UINT64_MAX)
                CheckDeviceRemoved(DXGI_ERROR_DEVICE_REMOVED, "WARP fence wait");
            warpLastCompletedFence_ = observed;
            return observed;
        };
        if (completed() >= value) return;
        CheckDeviceRemoved(fence_->SetEventOnCompletion(value, fenceEvent_), "WARP fence SetEventOnCompletion");
        const DWORD result = WaitForSingleObject(fenceEvent_, warpLimitS * 1000u);
        const uint64_t observed = completed();
        if (result != WAIT_OBJECT_0 || observed < value)
            CheckDeviceRemoved(E_FAIL, result == WAIT_TIMEOUT ? ("WARP fence wait (" + std::to_string(warpLimitS) + " s timeout)").c_str()
                                                              : "WARP fence wait");
        return;
    }
    if (value == 0 || fence_->GetCompletedValue() >= value) return;
    SW_CHECK(fence_->SetEventOnCompletion(value, fenceEvent_));
    if (WaitForSingleObject(fenceEvent_, 10000) != WAIT_OBJECT_0)
        CheckDeviceRemoved(E_FAIL, "GPU fence wait (10 s timeout)");
}

void Renderer::DrainBeforeRelease() noexcept
{
    if (!device_ || !queue_ || !fence_ || !fenceEvent_) return;
    const uint64_t marker = ++fenceCounter_;
    const HRESULT reason = device_->GetDeviceRemovedReason();
    const HRESULT signal = SUCCEEDED(reason) ? queue_->Signal(fence_.Get(), marker) : reason;
    // A previous fence wait may still have a signal pending on the ordinary event.
    const HANDLE drainEvent = SUCCEEDED(signal) ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr;
    const HRESULT event = drainEvent ? fence_->SetEventOnCompletion(marker, drainEvent) :
        (FAILED(signal) ? signal : HRESULT_FROM_WIN32(GetLastError()));
    if (SUCCEEDED(event) && WaitForSingleObject(drainEvent, 10000) == WAIT_OBJECT_0 &&
        SUCCEEDED(device_->GetDeviceRemovedReason()) && fence_->GetCompletedValue() >= marker)
    {
        CloseHandle(drainEvent);
        return;
    }

    Log("ERROR: GPU queue could not be drained before release (signal 0x%08X, event 0x%08X, device 0x%08X). Exiting with resources retained.",
        static_cast<unsigned>(signal), static_cast<unsigned>(event),
        static_cast<unsigned>(device_->GetDeviceRemovedReason()));
    // The process owns these objects. Bypass stack unwinding so no in-flight COM resource is released.
    TerminateProcess(GetCurrentProcess(), 1);
    std::_Exit(1);
}

void Renderer::WaitIdle() try
{
    ++fenceCounter_;
    CheckDeviceRemoved(queue_->Signal(fence_.Get(), fenceCounter_), "Signal");
    WaitForFence(fenceCounter_);
    for (uint32_t slot = 0; slot < kFrames; ++slot)
        CollectTimings(slot);
}
catch (...)
{
    // Upload callers may still own staging resources on the stack.
    DrainBeforeRelease();
    throw;
}

// --------------------------------------------------------------------------- sun fit

XMMATRIX FitSunViewProj(FXMVECTOR sunDir, const float3& bmin, const float3& bmax, uint32_t shadowMapSize)
{
    XMVECTOR lo = XMLoadFloat3(&bmin), hi = XMLoadFloat3(&bmax);
    XMVECTOR center = XMVectorScale(XMVectorAdd(lo, hi), 0.5f);
    float radius = std::max(1.0f, 0.5f * XMVectorGetX(XMVector3Length(XMVectorSubtract(hi, lo))));
    XMVECTOR dir = XMVector3Normalize(sunDir);
    XMVECTOR up = std::fabs(XMVectorGetY(dir)) > 0.99f ? XMVectorSet(0, 0, 1, 0) : XMVectorSet(0, 1, 0, 0);
    XMVECTOR eye = XMVectorAdd(center, XMVectorScale(dir, 2.0f * radius));
    XMMATRIX view = XMMatrixLookAtLH(eye, center, up);

    XMFLOAT3 mn = {FLT_MAX, FLT_MAX, FLT_MAX}, mx = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (int i = 0; i < 8; ++i)
    {
        XMVECTOR c = XMVectorSet(i & 1 ? bmax.x : bmin.x, i & 2 ? bmax.y : bmin.y, i & 4 ? bmax.z : bmin.z, 1.0f);
        XMFLOAT3 p;
        XMStoreFloat3(&p, XMVector3TransformCoord(c, view));
        mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
        mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
    }
    // Snap the window to whole texels (1 texel margin each side); light space is fixed per scene,
    // so the grid is stable and the shadow edges do not crawl.
    const float n = static_cast<float>(std::max(64u, shadowMapSize));
    auto snap = [n](float& a, float& b) {
        float texel = (b - a) / (n - 2.0f);
        a = std::floor(a / texel) * texel - texel;
        b = a + texel * n;
    };
    snap(mn.x, mx.x);
    snap(mn.y, mx.y);
    const float zPad = 0.01f * (mx.z - mn.z) + 0.5f;
    XMMATRIX proj = XMMatrixOrthographicOffCenterLH(mn.x, mx.x, mn.y, mx.y, mn.z - zPad, mx.z + zPad);
    return XMMatrixMultiply(view, proj);
}

} // namespace sw

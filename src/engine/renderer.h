// renderer.h - D3D12 device, swapchain, fixed-slot descriptor heap and render passes.
#pragma once
#include "common.h"
#include "d3d_debug.h"
#include "image_io.h"
#include "interfaces.h"
#include "visible_runs.h"
#include "depth_mesh.h"
#include <algorithm>
#include <array>
#include <functional>
#include <vector>

namespace sw {

struct RendererDesc
{
    std::wstring shaderDir;        // <exe dir>/shaders
    uint32_t width = 1600, height = 900;
    uint32_t shadowMapSize = 4096;
    int   shadowDepthBias = 1500;  // D3D12 DepthBias (D32: scaled by 2^(exponent(z) - 23))
    float shadowSlopeBias = 1.25f;
    float shadowBiasClamp = 0.0f;
    uint32_t lampShadowSize = 1024;  // per face of the shadowed indoor lamp
    int   lampShadowDepthBias = 200;
    float lampShadowSlopeBias = 1.5f;
    bool  vsync = true;
    bool  ppr = false;             // [ppr] enabled at creation: SceneHDR gets a UAV and the mirrored-puddle passes exist
    D3dDebugMode d3dDebug = D3dDebugMode::Off;  // [render] d3d_debug / --d3d-debug: the D3D12 debug layer (d3d_debug.h)
    bool warp = false;
    bool drawEverything = false;   // --draw-all: no visible_runs.h, to compare pictures and time
    uint32_t msaa = 1;             // samples per pixel of the scene, sky and transparent passes (1 = the plain path)
};

inline constexpr std::array kTimedRenderPasses = {"shadow", "scene", "sky", "aa resolve", "ppr project", "ppr resolve", "transparent",
                                                  "bloom 1/4", "bloom 1/16", "post"};

struct PassTimings
{
    double cpuMs = 0;
    double gpuMs = 0;
};

struct RenderTimings
{
    std::array<PassTimings, kTimedRenderPasses.size()> passes{};
    uint64_t frames = 0;
    bool gpuAvailable = false;
};

class Renderer
{
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void Init(HWND hwnd, const RendererDesc& desc);

    // Uploads the texture sets and the sky. texSets holds TEXSET_MAPS images per loaded set (albedo, normal, arm,
    // height: texset_shared.h); set s map k lands at slot TexSetSlot(s, k). The images are consumed (freed as they are
    // staged). May run on another thread while the scene is built, as long as nothing else uses the renderer then
    // (main.cpp): it records on the renderer's one command list and waits for the queue.
    void UploadTextures(std::vector<TextureData> texSets, TextureData sky);
    // Uploads the scene's buffers (vertices, indices, materials, lights, lamp shadow, bake). After UploadTextures.
    void UploadScene(const SceneGeometry& scene, const std::vector<MaterialGPU>& materials);

    void Resize(uint32_t width, uint32_t height);

    // Records, submits and presents one frame. With capture = true the backbuffer is also
    // copied to a readback buffer; fetch it with ReadCapture() (which waits for the GPU).
    void RenderFrame(const FrameConstants& frame, bool capture, bool measure = true);
    void ReadCapture(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height, size_t& rowPitch);

    void WaitIdle();

    uint32_t Width() const { return width_; }
    uint32_t Height() const { return height_; }
    const std::string& AdapterName() const { return adapterName_; }
    // Mirrored puddles can run at the current size: enabled at creation, typed UAV support, and a winner map that fits
    // the key (PprGridSupported). FrameConstants.ppr.pprGrid.w may be 1 only while this holds.
    bool PprReady() const { return pprReady_; }

    // The latest measured GPU total and matched CPU/GPU averages for completed frames.
    double LastGpuMilliseconds() const { return lastGpuMs_; }
    RenderTimings AverageTimings() const;
    // Starts a new average; frames still in flight finish first and are dropped.
    void ResetTimings();

private:
    static constexpr uint32_t kFrames = 3;
    static constexpr uint32_t kTimestampsPerFrame = static_cast<uint32_t>(kTimedRenderPasses.size()) + 1;

    void CreateDevice();
    void CreateRootSignature();
    void CreatePipelines();
    void CreateSizeDependent();
    void CreateShadowMap();
    void Transition(ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
    void FlushBarriers();
    void Signal(uint32_t slot);
    void WaitForFence(uint64_t value, uint32_t warpLimitS = 90);   // the limit on hardware is 10 s
    void DrainBeforeRelease() noexcept;
    void CollectTimings(uint32_t slot);
    std::vector<uint8_t> LoadShader(const std::wstring& name) const;
    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpu(uint32_t slot) const;
    void CheckDeviceRemoved(HRESULT hr, const char* what);
    bool CheckPprSupport();
    void CreatePprSizeDependent();
    uint32_t SupportedSamples(uint32_t wanted) const;
    void CreateMsaaSizeDependent();
    void DrawFullscreen(ID3D12PipelineState* pso, uint32_t pass);
    void RecordPpr(const FrameConstants& frame, D3D12_GPU_VIRTUAL_ADDRESS cb, const std::function<void()>& stamp);

    RendererDesc desc_;
    // Declared before every D3D12 object so it is destroyed last: messages raised while they are released still
    // reach stalwart.log, and its destructor writes the "D3D12 debug: N errors, M warnings" count line.
    D3dDebugLog debugLog_;
    HWND hwnd_ = nullptr;
    uint32_t width_ = 0, height_ = 0;
    std::string adapterName_;

    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain3> swapchain_;
    ComPtr<ID3D12CommandAllocator> allocators_[kFrames];
    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    uint64_t fenceCounter_ = 0;
    uint64_t warpLastCompletedFence_ = 0;
    uint64_t frameFence_[kFrames] = {};

    ComPtr<ID3D12DescriptorHeap> srvHeap_, rtvHeap_, dsvHeap_;
    uint32_t srvStride_ = 0, rtvStride_ = 0, dsvStride_ = 0;

    ComPtr<ID3D12RootSignature> rootSig_;
    ComPtr<ID3D12PipelineState> psoShadow_, psoLampShadow_, psoScene_, psoSky_, psoTransparent_, psoPost_, psoBloom_;
    ComPtr<ID3D12PipelineState> psoScenePrepass_;   // scene VS, no PS: depth for the EQUAL scene draw

    ComPtr<ID3D12Resource> backbuffers_[kFrames];
    ComPtr<ID3D12Resource> hdr_, depth_, shadowMap_;
    // Anti-aliasing ([render] msaa, aa_shared.h): with samples_ > 1 the scene, sky and transparent passes draw into
    // these, and passes 10-11 bring them back to hdr_ and depth_, so puddles, bloom and post never see a sample.
    uint32_t samples_ = 1;
    ComPtr<ID3D12Resource> hdrMs_, depthMs_, aaGlow_;   // kSrvState between uses; null at one sample
    ComPtr<ID3D12PipelineState> psoAaResolve_, psoAaComposite_;
    ComPtr<ID3D12Resource> lampShadow_, lampShadowData_;  // six-face depth array and its LampShadowGPU
    DirectX::XMFLOAT4X4 sunShadowFor_ = {};               // the sunViewProj the sun map holds; all zero = none yet
    bool lampShadowPending_ = false;                      // render the static faces before the next frame
    void RenderLampShadow();
    ComPtr<ID3D12Resource> bloom_[2];  // 1/4 and 1/16 size
    uint32_t BloomW(uint32_t l) const { return std::max(1u, width_ >> (2 * (l + 1))); }
    uint32_t BloomH(uint32_t l) const { return std::max(1u, height_ >> (2 * (l + 1))); }
    ComPtr<ID3D12Resource> vertexBuffer_, indexBuffer_, materialBuffer_, lightBuffer_;
    ComPtr<ID3D12Resource> positionBuffer_; // SLOT_POSITIONS (depth_mesh.h)
    ComPtr<ID3D12Resource> bakeBuffer_;   // SLOT_BAKE (SceneGeometry::bake)
    // Ground snow map (SceneGeometry::snowGround) at SLOT_SNOW_GROUND, and where it lies: RenderFrame writes
    // snowMapX0/Z0/CellsPerM into every frame's constants, so callers never need to know about it.
    ComPtr<ID3D12Resource> snowGround_;
    float snowMapX0_ = 0, snowMapZ0_ = 0, snowMapCellsPerM_ = 0;
    void UploadSnowGround(const SceneGeometry::SnowGround& map);
    std::vector<ComPtr<ID3D12Resource>> textures_;
    ComPtr<ID3D12Resource> sky_;
    D3D12_INDEX_BUFFER_VIEW ibv_ = {};
    std::vector<TriRun> runs_;       // the opaque triangles in short stretches, for skipping what the camera cannot see
    std::vector<DrawRange> visible_; // this frame's stretches
    uint32_t indexCount_ = 0;        // opaque triangles: shadow and scene passes
    uint32_t transparentCount_ = 0;  // after them in the same buffer: transparent pass only
    uint32_t depthStart_ = 0;        // last in the buffer: the opaque triangles again, indexing SLOT_POSITIONS
    uint32_t reversedStart_ = 0;     // after those: the opaque triangles in reverse order (shaded scene draw)

    ComPtr<ID3D12Resource> constants_;  // kFrames x 512 bytes, persistently mapped
    uint8_t* constantsPtr_ = nullptr;
    static constexpr uint32_t kConstantStride = 512;

    ComPtr<ID3D12Resource> captureBuffer_;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT captureFootprint_ = {};
    bool capturePending_ = false;

    ComPtr<ID3D12QueryHeap> queryHeap_;
    ComPtr<ID3D12Resource> queryReadback_;
    bool timingPending_[kFrames] = {};
    std::array<double, kTimedRenderPasses.size()> frameCpuMs_[kFrames]{};
    double timestampPeriodMs_ = 0;
    double lastGpuMs_ = 0;
    uint64_t lastTimingFence_ = 0;
    RenderTimings timingSum_;

    std::vector<D3D12_RESOURCE_BARRIER> barriers_;

    // Mirrored puddles (docs/design/puddles-ppr.md): two compute pipelines on the shared root signature, the
    // half-resolution R32_UINT winner map (SLOT_PPR_INDEX_UAV / _SRV, kept in UNORDERED_ACCESS between frames) and
    // SceneHDR's UAV (SLOT_SCENE_HDR_UAV). The map is cleared with ClearUnorderedAccessViewUint, which needs its UAV
    // in a CPU-only heap as well.
    bool pprSupported_ = false;   // desc_.ppr and the device can do it (checked once at Init)
    bool pprReady_ = false;       // ... and the map fits at the current size
    ComPtr<ID3D12PipelineState> psoPprProject_, psoPprResolve_;
    ComPtr<ID3D12Resource> pprMap_;
    ComPtr<ID3D12DescriptorHeap> pprCpuHeap_;
    uint32_t pprGridW_ = 0, pprGridH_ = 0;
};

// Orthographic sun view-projection fitted tightly around an AABB, with the window snapped
// to whole shadow-map texels so the projection never shimmers.
DirectX::XMMATRIX FitSunViewProj(DirectX::FXMVECTOR sunDir, const float3& boundsMin, const float3& boundsMax,
                                 uint32_t shadowMapSize);

} // namespace sw

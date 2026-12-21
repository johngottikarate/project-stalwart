// frame_setup.h - reads the engine-owned scene.cfg sections and assembles FrameConstants.
#pragma once
#include "common.h"
#include "d3d_debug.h"     // D3dDebugMode, [render] d3d_debug
#include "interfaces.h"
#include "shared/post_bloom.h"   // POST_BLOOM_BLEND, the default of [post] bloom_blend
#include "shared/ppr_shared.h"   // PPR_SCALE, the default of [ppr] scale
#include "ppr_frame.h"          // ParsePprArg, FindPuddlePlane, BuildPprFrame
#include "shared/texset_shared.h"   // TEXSET_MAPS, kScanMapFiles
#include <vector>

namespace sw {

struct EngineSettings
{
    // [render]
    uint32_t width = 1600, height = 900;
    uint32_t msaa = 1;               // samples per pixel of the scene passes: 1, 2, 4 or 8 (renderer.cpp)
    uint32_t shadowMapSize = 4096;
    int shadowDepthBias = 1500;
    float shadowSlopeBias = 1.25f;
    uint32_t lampShadowSize = 1024;
    int lampShadowDepthBias = 200;
    float lampShadowSlopeBias = 1.5f;
    float exposure = 1.0f, grain = 0.0f, vignette = 0.0f;
    float bloomBlend = static_cast<float>(POST_BLOOM_BLEND);   // [post] bloom_blend: share of the blurred picture in the composite
    D3dDebugMode d3dDebug = D3dDebugMode::Off;  // [render] d3d_debug = off | on | gpu; --d3d-debug overrides (ApplyD3dDebugArg)
    // [sky]
    std::string skyFile;
    float skyIntensity = 1.0f, skyRotation = 0.0f;  // radians
    float3 groundColor = {0.03f, 0.03f, 0.03f};
    // [sun]
    float3 sunDir = {0, 1, 0};  // toward the sun
    float3 sunColor = {1, 1, 1};
    float sunSoftness = 2.0f;
    // [fog]
    float3 fogColor = {0.1f, 0.1f, 0.1f};
    float fogDensity = 0.0f, fogHeightFalloff = 0.0f;
    // [weather] (read only)
    float snow = 0.0f, wetness = 0.0f;
    // [textures]
    std::vector<std::string> texSetPrefixes;  // set0.. in order: TEXSET_COUNT to TEXSET_MAX entries
    // [lights] levels of the switched channels (LIGHT_CHANNEL_LIVING, _STREET, _STAIRWELL); --switch overrides them.
    // The hero channel follows the Director's hero window (FrameConstants.lightSwitch.x).
    float living = 1.0f, street = 1.0f, stairwell = 1.0f, heroSwitch = -1.0f;
    // [ppr] mirrored puddles (docs/design/puddles-ppr.md). enabled is read once, at renderer creation (SceneHDR gets
    // its UAV then); --ppr overrides enabled and plane for one run (ApplyPprArg).
    bool pprEnabled = false;
    std::string pprPlane;            // SceneGeometry::PuddlePlane::id of the one active plane; empty: none
    uint32_t pprScale = PPR_SCALE;   // winner-map scale; only PPR_SCALE (2x2 blocks) is supported
    // Debug views (--debug-view, --debug-light): DEBUG_* and the one light kept (-1: all).
    uint32_t debugView = DEBUG_OFF;
    int debugLight = -1;
};

// "off", "no_bloom", ... "albedo" or a number -> DEBUG_*; fails on anything else.
uint32_t DebugViewFromName(const std::string& name);
const char* DebugViewName(uint32_t view);
// "living=0,street=1,stairwell=0.5": sets the named switched channels; fails on an unknown name.
uint32_t LightCircuitFromName(const std::string& name);
void ApplySwitchArg(EngineSettings& s, const std::string& text);

EngineSettings ReadEngineSettings(const Config& cfg);

// The files startup loads for each texture set, in TEXMAP_* order: <prefix><suffix>, relative to the project root.
// main.cpp's AssetLoader loads them; tools/assetcheck checks the asset manifest supplies each one (CI has no assets).
struct ScanMapFile
{
    const char* suffix;
    bool optional;   // a missing file gets a flat stand-in instead of stopping startup
};
inline constexpr ScanMapFile kScanMapFiles[TEXSET_MAPS] = {
    {"_diff_2k.png", false}, {"_nor_gl_2k.png", false}, {"_arm_2k.png", false}, {"_disp_2k.png", true}};
// --ppr: "off" disables mirrored puddles; anything else enables them on the PuddlePlane with that id (ParsePprArg).
// Fails on an empty value. Lets one build be timed off and on (review/perf/variants/<name>/args.txt).
void ApplyPprArg(EngineSettings& s, const std::string& value);
// --d3d-debug [on|gpu|off] (bare: on). Fails on any other value.
void ApplyD3dDebugArg(EngineSettings& s, const std::string& value);

// [material.*] sections in file order -> MaterialGPU table (MAT_* order).
std::vector<MaterialGPU> ParseMaterials(const Config& cfg, size_t texSetCount);

// Inspection views for close-up captures: a fixed camera that replaces the Director's, and optionally
// forces the hero window on or off. From --camera or a [view.<name>] section (--view name).
struct ViewOverride
{
    bool active = false;
    CameraState camera;
    float heroWindowOn = -1.0f;  // < 0: keep the Director's value
};

// [view.<name>]: eye and look are "x, y, z" or "marker, dx, dy, dz" (marker plus offset); fov degrees;
// hero = 0 / 1 (optional). Fails with a clear message if the section or a marker is missing.
ViewOverride ReadView(const Config& cfg, const std::string& name, const SceneGeometry& scene);
// "ex,ey,ez,tx,ty,tz[,fov]"
ViewOverride ParseCameraArg(const std::string& text);

// The light buffer's size and the span [indoorBegin, indoorEnd) that holds every indoor light (begin == end: none).
// FrameConstants.lightCount / indoorLightBegin / indoorLightEnd; indoor-only shader loops walk the span.
struct LightCounts
{
    uint32_t count = 0, indoorBegin = 0, indoorEnd = 0;
};
LightCounts CountLights(const std::vector<PointLight>& lights);

// Fills every FrameConstants field for this frame.
FrameConstants BuildFrameConstants(const EngineSettings& s, const Director& director, const DirectX::XMFLOAT4X4& sunViewProj,
                                   const LightCounts& lights, uint32_t width, uint32_t height, uint64_t frameIndex,
                                   const ViewOverride& view = {});

} // namespace sw

// frame_setup.cpp - engine settings, material table and per-frame constants.
#include "frame_setup.h"
#include <cstdlib>
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace sw {

EngineSettings ReadEngineSettings(const Config& cfg)
{
    EngineSettings s;
    s.width = static_cast<uint32_t>(std::max(16, cfg.Int("render", "width", 1600)));
    s.height = static_cast<uint32_t>(std::max(16, cfg.Int("render", "height", 900)));
    s.msaa = static_cast<uint32_t>(std::clamp(cfg.Int("render", "msaa", 1), 1, 8));
    s.shadowMapSize = static_cast<uint32_t>(std::clamp(cfg.Int("render", "shadow_map_size", 4096), 256, 16384));
    s.shadowDepthBias = cfg.Int("render", "shadow_depth_bias", 1500);
    s.shadowSlopeBias = cfg.Num("render", "shadow_slope_bias", 1.25f);
    s.lampShadowSize = static_cast<uint32_t>(std::clamp(cfg.Int("render", "lamp_shadow_size", 1024), 64, 4096));
    s.lampShadowDepthBias = cfg.Int("render", "lamp_shadow_depth_bias", 200);
    s.lampShadowSlopeBias = cfg.Num("render", "lamp_shadow_slope_bias", 1.5f);
    s.exposure = cfg.Num("render", "exposure", 1.0f);
    s.grain = cfg.Num("render", "grain", 0.0f);
    s.vignette = cfg.Num("render", "vignette", 0.0f);
    s.bloomBlend = std::clamp(cfg.Num("post", "bloom_blend", static_cast<float>(POST_BLOOM_BLEND)), 0.0f, 1.0f);
    const std::string d3dDebug = cfg.Str("render", "d3d_debug", "off");
    if (!ParseD3dDebugMode(d3dDebug, s.d3dDebug)) Fail("data/scene.cfg: [render] d3d_debug = '" + d3dDebug + "': use off, on or gpu");

    s.skyFile = cfg.Str("sky", "file");
    s.skyIntensity = cfg.Num("sky", "intensity", 1.0f);
    s.skyRotation = XMConvertToRadians(cfg.Num("sky", "rotation_degrees", 0.0f));
    s.groundColor = cfg.Vec3("sky", "ground_color", s.groundColor);

    const float az = XMConvertToRadians(cfg.Num("sun", "azimuth_degrees", 0.0f));
    const float el = XMConvertToRadians(cfg.Num("sun", "elevation_degrees", 45.0f));
    s.sunDir = {std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)};
    s.sunColor = cfg.Vec3("sun", "color", s.sunColor);
    s.sunSoftness = cfg.Num("sun", "softness_texels", 2.0f);

    s.fogColor = cfg.Vec3("fog", "color", s.fogColor);
    s.fogDensity = cfg.Num("fog", "density", 0.0f);
    s.fogHeightFalloff = cfg.Num("fog", "height_falloff", 0.0f);

    s.snow = cfg.Num("weather", "snow", 0.0f);
    s.wetness = cfg.Num("weather", "wetness", 0.0f);

    // set0, set1, ... up to TEXSET_MAX; the first missing key ends the list. The first TEXSET_COUNT are required.
    for (uint32_t i = 0; i < TEXSET_MAX; ++i)
    {
        const std::string key = "set" + std::to_string(i);
        if (!cfg.Has("textures", key)) break;
        s.texSetPrefixes.push_back(cfg.Str("textures", key));
    }
    if (s.texSetPrefixes.size() < TEXSET_COUNT)
        Fail("data/scene.cfg: [textures] set" + std::to_string(s.texSetPrefixes.size()) + " is missing (set0..set" +
             std::to_string(TEXSET_COUNT - 1) + " are required)");
    if (cfg.Has("textures", "set" + std::to_string(TEXSET_MAX)))
        Log("warning: [textures] lists more than TEXSET_MAX = %u sets; set%u and later are ignored", TEXSET_MAX, TEXSET_MAX);
    if (s.skyFile.empty()) Fail("data/scene.cfg: [sky] file is missing");
    s.living = cfg.Num("lights", "living", s.living);
    s.street = cfg.Num("lights", "street", s.street);
    s.stairwell = cfg.Num("lights", "stairwell", s.stairwell);

    s.pprEnabled = cfg.Int("ppr", "enabled", 0) != 0;
    s.pprPlane = cfg.Str("ppr", "plane");
    const int pprScale = cfg.Int("ppr", "scale", static_cast<int>(PPR_SCALE));
    if (pprScale != static_cast<int>(PPR_SCALE))
        Log("warning: [ppr] scale = %d is not supported (only %u); using %u", pprScale, PPR_SCALE, PPR_SCALE);
    return s;
}

void ApplyPprArg(EngineSettings& s, const std::string& value)
{
    if (!ParsePprArg(value, s.pprEnabled, s.pprPlane)) Fail("--ppr needs a PuddlePlane id or off");
}

void ApplyD3dDebugArg(EngineSettings& s, const std::string& value)
{
    if (!ParseD3dDebugMode(value, s.d3dDebug)) Fail("--d3d-debug takes on, gpu or off, not '" + value + "'");
}


std::vector<MaterialGPU> ParseMaterials(const Config& cfg, size_t texSetCount)
{
    std::vector<MaterialGPU> out;
    for (const std::string& sec : cfg.SectionsWithPrefix("material."))
    {
        MaterialGPU m = {};
        m.tint = cfg.Vec3(sec, "tint", {1, 1, 1});
        m.texSet = cfg.Int(sec, "tex", -1);
        m.tileMeters = cfg.Num(sec, "tile", 1.0f);
        if (m.tileMeters <= 0.0f) m.tileMeters = 1.0f;
        m.roughScale = cfg.Num(sec, "rough", 1.0f);
        m.normalStrength = cfg.Num(sec, "normal", 1.0f);
        m.metalness = cfg.Num(sec, "metal", 0.0f);
        m.emissive = cfg.Vec3(sec, "emissive", {0, 0, 0});
        m.kind = static_cast<uint>(std::max(0, cfg.Int(sec, "kind", 0)));
        if (m.texSet >= static_cast<int>(texSetCount))
        {
            Log("warning: [%s] tex = %d is out of range (%zu sets loaded); using flat tint", sec.c_str(), m.texSet, texSetCount);
            m.texSet = -1;
        }
        out.push_back(m);
    }
    if (out.size() != MAT_COUNT)
        Log("warning: scene.cfg has %zu [material.*] sections, shader_shared.h expects MAT_COUNT = %d", out.size(), MAT_COUNT);
    while (out.size() < MAT_COUNT)
    {
        MaterialGPU m = {};
        m.tint = {1, 0, 1};
        m.texSet = -1;
        m.tileMeters = 1.0f;
        m.roughScale = 1.0f;
        out.push_back(m);
    }
    return out;
}

namespace {

std::vector<std::string> SplitCommas(const std::string& text)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : text + ",")
    {
        if (c == ',')
        {
            const size_t a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
            out.push_back(a == std::string::npos ? std::string() : cur.substr(a, b - a + 1));
            cur.clear();
        }
        else cur += c;
    }
    return out;
}

float ToFloat(const std::string& v, const std::string& what)
{
    char* end = nullptr;
    const float f = std::strtof(v.c_str(), &end);
    if (v.empty() || !end || *end) Fail("bad number '" + v + "' in " + what);
    return f;
}

float3 ResolvePoint(const std::string& text, const SceneGeometry& scene, const std::string& what)
{
    const std::vector<std::string> parts = SplitCommas(text);
    char* end = nullptr;
    std::strtof(parts[0].c_str(), &end);
    const bool numeric = !parts[0].empty() && end && !*end;
    if (numeric)
    {
        if (parts.size() != 3) Fail(what + ": expected x, y, z");
        return {ToFloat(parts[0], what), ToFloat(parts[1], what), ToFloat(parts[2], what)};
    }
    for (const SceneGeometry::Marker& m : scene.markers)
    {
        if (m.name != parts[0]) continue;
        float3 p = m.pos;
        if (parts.size() == 4)
        {
            p.x += ToFloat(parts[1], what);
            p.y += ToFloat(parts[2], what);
            p.z += ToFloat(parts[3], what);
        }
        else if (parts.size() != 1) Fail(what + ": expected marker or marker, dx, dy, dz");
        return p;
    }
    Fail(what + ": no marker named '" + parts[0] + "'");
    return {};
}

} // namespace

ViewOverride ReadView(const Config& cfg, const std::string& name, const SceneGeometry& scene)
{
    const std::string sec = "view." + name;
    if (!cfg.Has(sec, "eye") || !cfg.Has(sec, "look")) Fail("data/scene.cfg: [" + sec + "] needs eye and look");
    ViewOverride v;
    v.active = true;
    v.camera.pos = ResolvePoint(cfg.Str(sec, "eye"), scene, "[" + sec + "] eye");
    v.camera.target = ResolvePoint(cfg.Str(sec, "look"), scene, "[" + sec + "] look");
    v.camera.fovYDegrees = cfg.Num(sec, "fov", 50.0f);
    v.heroWindowOn = cfg.Has(sec, "hero") ? cfg.Num(sec, "hero", 1.0f) : -1.0f;
    return v;
}

ViewOverride ParseCameraArg(const std::string& text)
{
    const std::vector<std::string> p = SplitCommas(text);
    if (p.size() != 6 && p.size() != 7) Fail("--camera expects ex,ey,ez,tx,ty,tz[,fov]");
    ViewOverride v;
    v.active = true;
    v.camera.pos = {ToFloat(p[0], "--camera"), ToFloat(p[1], "--camera"), ToFloat(p[2], "--camera")};
    v.camera.target = {ToFloat(p[3], "--camera"), ToFloat(p[4], "--camera"), ToFloat(p[5], "--camera")};
    v.camera.fovYDegrees = p.size() == 7 ? ToFloat(p[6], "--camera") : 50.0f;
    return v;
}

LightCounts CountLights(const std::vector<PointLight>& lights)
{
    LightCounts c;
    c.count = static_cast<uint32_t>(lights.size());
    bool any = false;
    for (uint32_t i = 0; i < c.count; ++i)
    {
        // ShadeLit skips indoor < 0.5, MirrorLights and interior_mat test indoor > 0.5 / < 0.5: count 0.5 as indoor so
        // the span covers every light any indoor loop can use (a wider span costs iterations, never a difference).
        if (lights[i].indoor < 0.5f) continue;
        if (!any) c.indoorBegin = i;
        c.indoorEnd = i + 1;
        any = true;
    }
    return c;
}

FrameConstants BuildFrameConstants(const EngineSettings& s, const Director& director, const XMFLOAT4X4& sunViewProj,
                                   const LightCounts& lights, uint32_t width, uint32_t height, uint64_t frameIndex,
                                   const ViewOverride& view)
{
    FrameConstants fc = {};
    const CameraState cam = view.active ? view.camera : director.Camera();
    XMVECTOR eye = XMLoadFloat3(&cam.pos);
    XMVECTOR at = XMLoadFloat3(&cam.target);
    XMVECTOR dir = XMVectorSubtract(at, eye);
    if (XMVectorGetX(XMVector3LengthSq(dir)) < 1e-8f) { at = XMVectorAdd(eye, XMVectorSet(0, 0, 1, 0)); dir = XMVectorSet(0, 0, 1, 0); }
    XMVECTOR up = XMVectorSet(0, 1, 0, 0);
    if (XMVectorGetX(XMVector3LengthSq(XMVector3Cross(XMVector3Normalize(dir), up))) < 1e-6f) up = XMVectorSet(0, 0, 1, 0);
    const float fov = XMConvertToRadians(std::clamp(cam.fovYDegrees, 1.0f, 170.0f));
    const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
    XMMATRIX viewProj = XMMatrixMultiply(XMMatrixLookAtLH(eye, at, up), XMMatrixPerspectiveFovLH(fov, aspect, 0.1f, 1500.0f));
    XMVECTOR det;
    XMStoreFloat4x4(&fc.viewProj, viewProj);
    XMStoreFloat4x4(&fc.invViewProj, XMMatrixInverse(&det, viewProj));
    fc.sunViewProj = sunViewProj;

    fc.cameraPos = cam.pos;
    fc.time = director.SceneTime();
    fc.sunDir = s.sunDir;
    fc.sunShadowSoftness = s.sunSoftness;
    fc.sunColor = s.sunColor;
    fc.skyIntensity = s.skyIntensity;
    fc.fogColor = s.fogColor;
    fc.fogDensity = s.fogDensity * director.FogDensityScale();
    fc.groundColor = s.groundColor;
    fc.fogHeightFalloff = s.fogHeightFalloff;
    fc.screenSize = {static_cast<float>(width), static_cast<float>(height)};
    fc.exposure = s.exposure;
    fc.bloomBlend = s.bloomBlend;
    fc.age = director.Age();
    fc.flicker = director.Flicker();
    fc.heroWindowOn = view.heroWindowOn >= 0.0f ? view.heroWindowOn : director.HeroWindowOn();
    fc.lightCount = lights.count;
    fc.indoorLightBegin = lights.indoorBegin;
    fc.indoorLightEnd = lights.indoorEnd;
    fc.snowAmount = s.snow;
    fc.grainStrength = s.grain;
    fc.frameIndex = static_cast<float>(frameIndex % 16777216ull);
    fc.vignette = s.vignette;
    fc.wetness = s.wetness;
    fc.skyRotation = s.skyRotation;
    if (s.heroSwitch >= 0.0f) fc.heroWindowOn = s.heroSwitch;
    fc.lightSwitch = {fc.heroWindowOn, s.living, s.street, s.stairwell};
    fc.debugView = s.debugView;
    fc.debugLight = s.debugLight;
    // Mirrored puddles: filled by the caller with BuildPprFrame (it needs the scene's PuddlePlane and the renderer's
    // state). Zero here: pprGrid.w = 0, ProjectCS / ResolveCS and the water tag do nothing.
    fc.ppr = {};
    return fc;
}

namespace {
const char* const kDebugViewNames[DEBUG_COUNT] = {"off", "no_bloom", "bloom_only", "no_fog", "fog_only", "luminance",
                                                  "direct", "indirect", "specular", "emissive", "albedo",
                                                  "ppr_confidence"};
} // namespace

uint32_t DebugViewFromName(const std::string& name)
{
    for (uint32_t i = 0; i < DEBUG_COUNT; ++i)
        if (name == kDebugViewNames[i]) return i;
    char* end = nullptr;
    const long n = std::strtol(name.c_str(), &end, 10);
    if (!name.empty() && end && *end == 0 && n >= 0 && n < DEBUG_COUNT) return static_cast<uint32_t>(n);
    std::string all;
    for (const char* v : kDebugViewNames) all += std::string(all.empty() ? "" : ", ") + v;
    Fail("--debug-view: unknown view '" + name + "' (" + all + ")");
    return DEBUG_OFF;
}

const char* DebugViewName(uint32_t view) { return view < DEBUG_COUNT ? kDebugViewNames[view] : "?"; }

uint32_t LightCircuitFromName(const std::string& name)
{
    if (name == "hero") return LIGHT_CHANNEL_HERO;
    if (name == "living") return LIGHT_CHANNEL_LIVING;
    if (name == "street") return LIGHT_CHANNEL_STREET;
    if (name == "stairwell") return LIGHT_CHANNEL_STAIRWELL;
    Fail("unknown light circuit '" + name + "' (hero, living, street, stairwell)");
}

void ApplySwitchArg(EngineSettings& s, const std::string& text)
{
    for (const std::string& part : SplitCommas(text))
    {
        const size_t eq = part.find('=');
        if (eq == std::string::npos) Fail("--switch expects name=level[,name=level]: " + part);
        const std::string name = part.substr(0, eq);
        const float level = std::clamp(ToFloat(part.substr(eq + 1), "--switch"), 0.0f, 1.0f);
        if (name == "living") s.living = level;
        else if (name == "street") s.street = level;
        else if (name == "hero") s.heroSwitch = level;
        else if (LightCircuitFromName(name) == LIGHT_CHANNEL_STAIRWELL) s.stairwell = level;
    }
}

} // namespace sw

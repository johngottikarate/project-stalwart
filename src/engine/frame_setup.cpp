// frame_setup.cpp - engine settings, material table and per-frame constants.
#include "frame_setup.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace sw {

EngineSettings ReadEngineSettings(const Config& cfg)
{
    EngineSettings s;
    s.width = static_cast<uint32_t>(std::max(16, cfg.Int("render", "width", 1600)));
    s.height = static_cast<uint32_t>(std::max(16, cfg.Int("render", "height", 900)));
    s.shadowMapSize = static_cast<uint32_t>(std::clamp(cfg.Int("render", "shadow_map_size", 4096), 256, 16384));
    s.shadowDepthBias = cfg.Int("render", "shadow_depth_bias", 1500);
    s.shadowSlopeBias = cfg.Num("render", "shadow_slope_bias", 1.25f);
    s.exposure = cfg.Num("render", "exposure", 1.0f);
    s.grain = cfg.Num("render", "grain", 0.0f);
    s.vignette = cfg.Num("render", "vignette", 0.0f);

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

    for (int i = 0; i < TEXSET_COUNT; ++i)
    {
        std::string key = "set" + std::to_string(i);
        if (!cfg.Has("textures", key)) Fail("data/scene.cfg: [textures] " + key + " is missing");
        s.texSetPrefixes.push_back(cfg.Str("textures", key));
    }
    if (s.skyFile.empty()) Fail("data/scene.cfg: [sky] file is missing");
    return s;
}

std::vector<MaterialGPU> ParseMaterials(const Config& cfg)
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
        if (m.texSet >= TEXSET_COUNT)
        {
            Log("warning: [%s] tex = %d is out of range; using flat tint", sec.c_str(), m.texSet);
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

FrameConstants BuildFrameConstants(const EngineSettings& s, const Director& director, const XMFLOAT4X4& sunViewProj,
                                   uint32_t lightCount, uint32_t width, uint32_t height, uint64_t frameIndex)
{
    FrameConstants fc = {};
    const CameraState cam = director.Camera();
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
    fc.age = director.Age();
    fc.flicker = director.Flicker();
    fc.heroWindowOn = director.HeroWindowOn();
    fc.lightCount = lightCount;
    fc.snowAmount = s.snow;
    fc.grainStrength = s.grain;
    fc.frameIndex = static_cast<float>(frameIndex % 16777216ull);
    fc.vignette = s.vignette;
    fc.wetness = s.wetness;
    fc.skyRotation = s.skyRotation;
    return fc;
}

} // namespace sw

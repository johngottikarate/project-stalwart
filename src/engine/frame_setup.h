// frame_setup.h - reads the engine-owned scene.cfg sections and assembles FrameConstants.
#pragma once
#include "common.h"
#include "interfaces.h"
#include <vector>

namespace sw {

struct EngineSettings
{
    // [render]
    uint32_t width = 1600, height = 900;
    uint32_t shadowMapSize = 4096;
    int shadowDepthBias = 1500;
    float shadowSlopeBias = 1.25f;
    float exposure = 1.0f, grain = 0.0f, vignette = 0.0f;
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
    std::vector<std::string> texSetPrefixes;  // TEXSET_COUNT entries
};

EngineSettings ReadEngineSettings(const Config& cfg);

// [material.*] sections in file order -> MaterialGPU table (MAT_* order).
std::vector<MaterialGPU> ParseMaterials(const Config& cfg);

// Fills every FrameConstants field for this frame.
FrameConstants BuildFrameConstants(const EngineSettings& s, const Director& director, const DirectX::XMFLOAT4X4& sunViewProj,
                                   uint32_t lightCount, uint32_t width, uint32_t height, uint64_t frameIndex);

} // namespace sw

// Per-vertex indirect irradiance. Buffer format is private to this file and bake.hlsli.
#pragma once
#include "interfaces.h"

#include <string>
#include <vector>

namespace sw::geo {
void BuildLightBake(SceneGeometry& scene, const Config& cfg, uint32_t droppedCircuit = 0);

// Mean diffuse reflectance of one [material.*] section, linear RGB: what the surface reflects on average.
// The measured `albedo` where the section declares one; otherwise `tint` (default 0.45), which is the colour of a
// flat material and the pre-albedo behaviour of every other one. The light bake bounces this value, and
// tools/albedotest checks texture mean x tint against it, so the two cannot disagree about what a material is.
struct MaterialAlbedo
{
    float3 rgb;
    bool measured;   // true when it came from a declared `albedo`
};
MaterialAlbedo MeanMaterialAlbedo(const Config& cfg, const std::string& section);
// Every [material.*] in file order, which is the material id order (MAT_*).
std::vector<MaterialAlbedo> MeanMaterialAlbedos(const Config& cfg);
}

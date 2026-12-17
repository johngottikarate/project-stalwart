// bake.hlsli - precomputed lighting hooks (bake track). The CPU side writes SceneGeometry::bake
// (src/geometry/light_bake.*), the engine uploads it unchanged to SLOT_BAKE, and these functions read it.
// Everything else calls only these four functions, so the bake can move between per-vertex data, probes or
// lightmaps without touching scene.hlsl, lighting.hlsli or interior_mat.hlsli.
//
//   BakeVertex(vertexId, v)        vertex shader: fetch what the pixel needs; combine channels with their levels
//                                  (LightFlicker(channel)) here or in the pixel shader, so switched lights stay live
//   BakeDiffuse(b, wpos, Ngeo)     pixel shader: rgb = baked irradiance (no albedo), a = trust 0..1 (0: no bake here)
//   BakeOutdoorIrradiance(bake, approx)          the sky ambient irradiance (already occluded) a surface receives
//   BakeIndoorAmbient(bake, diffuseAlbedo, approx) the indoor ambient radiance (bounce, window light) of a VF_INDOOR surface
//
// Until the bake exists these pass the runtime approximations through unchanged.
#ifndef STALWART_BAKE_HLSLI
#define STALWART_BAKE_HLSLI
#include "common.hlsli"
#include "sky_fog.hlsli"   // LightFlicker: per-channel levels

struct BakeInterp
{
    float4 irr : BAKE0;
};

BakeInterp BakeVertex(uint vertexId, Vertex v)
{
    BakeInterp b;
    b.irr = 0;
    return b;
}

float4 BakeDiffuse(BakeInterp b, float3 wpos, float3 Ngeo)
{
    return b.irr;
}

float3 BakeOutdoorIrradiance(float4 bake, float3 approx)
{
    return lerp(approx, bake.rgb, saturate(bake.a));
}

float3 BakeIndoorAmbient(float4 bake, float3 diffuseAlbedo, float3 approx)
{
    return lerp(approx, diffuseAlbedo * bake.rgb, saturate(bake.a));
}

#endif

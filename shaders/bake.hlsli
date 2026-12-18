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
// The CPU packs a header, four vertex-to-record offsets per row, and three RGB9E5 rows per selected vertex.
#ifndef STALWART_BAKE_HLSLI
#define STALWART_BAKE_HLSLI
#include "common.hlsli"
#include "sky_fog.hlsli"   // LightFlicker: per-channel levels

struct BakeInterp
{
    float4 irr : BAKE0;
};

float3 BakeUnpack(uint packed)
{
    uint3 mantissa = uint3(packed, packed >> 9, packed >> 18) & 511u;
    return float3(mantissa) * exp2(float(packed >> 27) - 24.0);
}

BakeInterp BakeVertex(uint vertexId, Vertex v)
{
    BakeInterp b;
    b.irr = 0;
    StructuredBuffer<uint4> data = ResourceDescriptorHeap[SLOT_BAKE];
    if (vertexId >= data[0].x) return b;
    uint row = data[1 + vertexId / 4][vertexId % 4];
    if (row == 0) return b;

    uint4 a = data[row], c = data[row + 1], d = data[row + 2];
    uint groups[10] = {a.x, a.y, a.z, a.w, c.x, c.y, c.z, c.w, d.x, d.y};
    float3 light = 0;
    if (g.debugLight >= 0)
    {
        if (uint(g.debugLight) < g.lightCount)
        {
            StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
            float channel = lights[g.debugLight].flickerChannel;
            uint group = channel < 0.0 ? 1 : 2 + min(uint(channel + 0.5), uint(LIGHT_CHANNEL_COUNT - 1));
            light = BakeUnpack(groups[group]) * LightFlicker(channel);
        }
    }
    else
    {
        light = BakeUnpack(groups[0]) + BakeUnpack(groups[1]);
        [unroll] for (uint i = 0; i < LIGHT_CHANNEL_COUNT; ++i)
            light += BakeUnpack(groups[i + 2]) * LightFlicker(float(i));
    }
    b.irr = float4(light, 1);
    return b;
}

float4 BakeDiffuse(BakeInterp b, float3 wpos, float3 Ngeo)
{
    return b.irr;
}

float3 BakeOutdoorIrradiance(float4 bake, float3 approx)
{
    return approx + bake.rgb;
}

float3 BakeIndoorAmbient(float4 bake, float3 diffuseAlbedo, float3 approx)
{
    return approx;
}

#endif

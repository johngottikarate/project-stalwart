// texsets.hlsli - the one way shaders reach a scanned texture set (src/shared/texset_shared.h, docs/design/texsets.md).
// Included by common.hlsli after the samplers. Coordinator-owned hook; the materials that sample scans own their uv.
//
//   TexSetAlbedo / TexSetNormalMap / TexSetArm / TexSetHeight   one map of set `set` at texture uv (wrap sampler)
//   TexSetMap / TexSetHeightMap                                  the Texture2D itself, for SampleGrad / SampleLevel
// uv is texture space: the surface's metres / tile, v down the image (scene.hlsl: float2(u, -v) / tileMeters). For
// per-object variation pass ScanApply(ScanUvFrame(seed, SCAN_*), uv) and turn the normal with ScanNormal.
#ifndef STALWART_TEXSETS_HLSLI
#define STALWART_TEXSETS_HLSLI

Texture2D<float4> TexSetMap(uint set, uint map)
{
    return ResourceDescriptorHeap[NonUniformResourceIndex(TexSetSlot(set, map))];
}

Texture2D<float> TexSetHeightMap(uint set)
{
    return ResourceDescriptorHeap[NonUniformResourceIndex(TexSetSlot(set, TEXMAP_HEIGHT))];
}

float3 TexSetAlbedo(uint set, float2 uv) { return TexSetMap(set, TEXMAP_ALBEDO).Sample(sWrap, uv).rgb; }
// Scan normals are cached as BC5 stereographic coordinates (+green = +bitangent): xy = n.xy / (1 + n.z). Decode them
// only through these, never with xyz * 2 - 1 or z = sqrt(1 - x^2 - y^2), which would halve every slope.
float3 TexSetNormalDecode(float2 rg)
{
    float2 xy = rg * 2.0 - 1.0;
    float r2 = dot(xy, xy);
    return float3(2.0 * xy, 1.0 - r2) / (1.0 + r2);
}
float3 TexSetNormalMap(uint set, float2 uv) { return TexSetNormalDecode(TexSetMap(set, TEXMAP_NORMAL).Sample(sWrap, uv).rg); }
// The same with explicit gradients, for scans whose UVs are rebuilt per pixel (panel facings, ScanUv crops).
float3 TexSetNormalMapGrad(uint set, float2 uv, float2 dx, float2 dy)
{
    return TexSetNormalDecode(TexSetMap(set, TEXMAP_NORMAL).SampleGrad(sWrap, uv, dx, dy).rg);
}
float3 TexSetArm(uint set, float2 uv) { return TexSetMap(set, TEXMAP_ARM).Sample(sWrap, uv).rgb; }
// 0..1, 0.5 where the set ships no height map (a 1x1 mid-grey texel).
float TexSetHeight(uint set, float2 uv) { return TexSetHeightMap(set).Sample(sWrap, uv); }

#endif

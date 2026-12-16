// interior_mat.hlsli - modelled 3D interiors (interior track).
// Hooks called by scene.hlsl. The coordinator fixed these signatures; the interior track owns the bodies.
//   ShadeInteriorMaterial: procedural surface detail for MAT_PLASTER..MAT_BULB (albedo already carries
//                          VF_ALBEDO_OVERRIDE). uv is in metres along the surface.
//   IndoorAmbient:         light that is not modelled directly (bounce, light through the window) for VF_INDOOR
//                          surfaces. ShadeLit has already added the indoor point lights and skipped sun and sky.
//   ShadeTransparent:      KIND_TRANSPARENT materials and VF_REAL_INTERIOR window panes. Returns premultiplied
//                          radiance (rgb) and coverage (a); scene.hlsl applies fog.
#ifndef STALWART_INTERIOR_MAT_HLSLI
#define STALWART_INTERIOR_MAT_HLSLI
#include "lighting.hlsli"
#include "weathering.hlsli"

void ShadeInteriorMaterial(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
}

float3 IndoorAmbient(Surface s, PixelIn pin, float3 V)
{
    // Placeholder: a small uniform bounce scaled by baked visibility.
    return s.albedo * (1.0 - s.metal) * s.occl * 0.02;
}

float4 ShadeTransparent(PixelIn pin, float3 V, float sunShadow, float3 albedo, float rough)
{
    // Placeholder: clear dielectric. Reflection of the sky, coverage = Fresnel.
    float3 N = dot(pin.Ng, V) < 0.0 ? -pin.Ng : pin.Ng;
    float NoV = saturate(dot(N, V));
    float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
    float3 R = reflect(-V, N);
    float3 refl = SkyRadiance(R, 0.0);
    return float4(refl * F, F);
}

#endif

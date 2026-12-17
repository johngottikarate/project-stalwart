// sky_fog.hlsli - equirect sky lookup, exponential height fog and point-light glow in the fog.
// Shared by scene.hlsl and sky.hlsl so geometry melts into the sky with the same fog.
#ifndef STALWART_SKY_FOG_HLSLI
#define STALWART_SKY_FOG_HLSLI

#include "common.hlsli"

// ---- tunables -------------------------------------------------------------------------
static const float3 DUSK_TINT          = float3(0.80, 0.89, 1.06); // cold multiplier on the daylight HDRI
static const float  ZENITH_DARKEN      = 0.30;   // sky gets this much darker toward the zenith (dusk)
static const float  FOG_SKY_HUE        = 0.35;   // how much the fog colour takes the sky's hue
static const float  FOG_SUN_LOBE       = 0.10;   // forward-scatter brightening toward the low sun
static const float  FOG_LIGHT_SCATTER  = 3.0;    // multiplier on point-light in-scattering (halo strength)
static const float  FOG_LIGHT_MIN_DENS = 0.004;  // haze floor so lamps keep a halo above the fog layer
static const float  SKY_FAR            = 1500.0; // metres; length used for sky rays

Texture2D<float4> SkyTex() { Texture2D<float4> t = ResourceDescriptorHeap[SLOT_SKY]; return t; }

float SkyMipCount()
{
    uint w, h, levels;
    SkyTex().GetDimensions(0, w, h, levels);
    return float(levels);
}

// Equirect convention used everywhere: rotate about +Y by skyRotation,
// u = atan2(x, z) / 2pi + 0.5, v = acos(y) / pi.
float3 SkySampleRaw(float3 dir, float mip)
{
    Texture2D<float4> sky = SkyTex();
    uint w, h, levels;
    sky.GetDimensions(0, w, h, levels);
    float s, c;
    sincos(g.skyRotation, s, c);
    float3 r = float3(dir.x * c + dir.z * s, dir.y, -dir.x * s + dir.z * c);
    float u = atan2(r.x, r.z) * (1.0 / TWO_PI) + 0.5;
    float v = acos(clamp(r.y, -1.0, 1.0)) * (1.0 / PI);
    // The sampler wraps (correct across the u seam); keep v half a texel inside so the
    // poles never wrap into each other at coarse mips.
    float hm = max(float(h) * exp2(-mip), 1.0);
    v = clamp(v, 0.5 / hm, 1.0 - 0.5 / hm);
    return sky.SampleLevel(sWrap, float2(u, v), mip).rgb;
}

// Sky radiance for direction dir (pre-exposure), dusk-graded; below the horizon fades to ground.
float3 SkyRadiance(float3 dir, float mip)
{
    float3 up = float3(dir.x, max(dir.y, 0.015), dir.z);
    float3 s = SkySampleRaw(normalize(up), mip) * g.skyIntensity * DUSK_TINT;
    s *= lerp(1.0, 1.0 - ZENITH_DARKEN, saturate(dir.y));
    float below = smoothstep(0.02, -0.12, dir.y);
    return lerp(s, g.groundColor, below);
}

// ---- exponential height fog -----------------------------------------------------------
// density(y) = fogDensity * exp(-falloff * y). Optical depth of the segment a->b in closed form.
float FogOpticalDepth(float3 a, float3 b)
{
    float3 dv = b - a;
    float len = length(dv);
    float k = g.fogHeightFalloff * dv.y;
    float f = abs(k) > 1e-3 ? (1.0 - exp(-k)) / k : 1.0 - 0.5 * k;
    return g.fogDensity * exp(-g.fogHeightFalloff * a.y) * len * f;
}

float3 FogColor(float3 viewDir)
{
    float3 skyH = SkyRadiance(normalize(float3(viewDir.x, 0.12, viewDir.z)), max(SkyMipCount() - 4.0, 0.0));
    float3 hue = skyH / max(Luma(skyH), 1e-4);
    float3 c = g.fogColor * lerp(float3(1, 1, 1), hue, FOG_SKY_HUE);
    float sunLobe = pow(saturate(dot(viewDir, g.sunDir)), 6.0);
    return c + g.sunColor * (FOG_SUN_LOBE * sunLobe) * Luma(g.fogColor) * 4.0;
}

float LightFlicker(float channel)
{
    if (channel < 0.0) return 1.0;
    uint ch = min(uint(channel + 0.5), uint(LIGHT_CHANNEL_COUNT - 1));
    if (ch >= uint(LIGHT_CHANNEL_HERO)) return saturate(g.lightSwitch[ch - uint(LIGHT_CHANNEL_HERO)]);
    return g.flicker[ch];
}

// Single scattering from every point light along the ray camera->end, in a locally
// homogeneous medium: integral of 1/(h^2 + (s-s0)^2) over the part of the ray inside the
// light's range is (atan((s1-s0)/h) - atan((sa-s0)/h)) / h.
float3 LightInScatter(float3 camPos, float3 endPos)
{
    float3 dv = endPos - camPos;
    float len = length(dv);
    float3 dir = dv / max(len, 1e-4);
    float3 sum = 0;
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    [loop] for (uint i = 0; i < g.lightCount; ++i)
    {
        if (g.debugLight >= 0 && int(i) != g.debugLight) continue;
        PointLight L = lights[i];
        float3 toL = L.pos - camPos;
        float s0 = dot(toL, dir);
        float h2 = max(dot(toL, toL) - s0 * s0, 0.0);
        float r2 = L.range * L.range;
        if (h2 >= r2) continue;
        float halfLen = sqrt(r2 - h2);
        float a0 = max(0.0, s0 - halfLen);
        float a1 = min(len, s0 + halfLen);
        if (a1 <= a0) continue;
        float h = sqrt(max(h2, 0.0025));
        float integral = (atan((a1 - s0) / h) - atan((a0 - s0) / h)) / h;
        float sigma = max(g.fogDensity * exp(-g.fogHeightFalloff * L.pos.y), FOG_LIGHT_MIN_DENS);
        float trans = exp(-FogOpticalDepth(camPos, L.pos));
        // The shade toward the ray's closest point inside the range (light_desc.h): a street lamp's reflector
        // throws its halo downward. Approximate for wide halos; the post track owns a better integral.
        float3 toP = camPos + dir * clamp(s0, a0, a1) - L.pos;
        float3 dP = toP / max(length(toP), 1e-4);
        float shade = LightShade(L, dP.x, dP.y, dP.z);
        sum += L.color * (L.intensity * LightFlicker(L.flickerChannel) * shade * sigma * integral * trans / (4.0 * PI));
    }
    return sum * FOG_LIGHT_SCATTER;
}

// Applies fog to radiance arriving from worldPos (or from SKY_FAR along a sky ray).
float3 ApplyFog(float3 radiance, float3 worldPos)
{
    float3 viewDir = normalize(worldPos - g.cameraPos);
    float tau = FogOpticalDepth(g.cameraPos, worldPos);
    float trans = exp(-tau);
    float3 fc = FogColor(viewDir);
    return radiance * trans + fc * (1.0 - trans) + LightInScatter(g.cameraPos, worldPos);
}

#endif

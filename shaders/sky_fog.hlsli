// sky_fog.hlsli - equirect sky lookup, exponential height fog and point-light glow in the fog.
// Shared by scene.hlsl and sky.hlsl so geometry melts into the sky with the same fog.
#ifndef STALWART_SKY_FOG_HLSLI
#define STALWART_SKY_FOG_HLSLI

#include "common.hlsli"
#include "post_fog.h"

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

// LightFlicker for a per-lane channel without a dynamic index into a constant vector
// (which the compiler lowers to a scratch array). The eight channel levels are read
// once per call with constant indices, so the values are LightFlicker's, bit for bit.
float FogChannelLevel(float channel, float4 levels0, float4 levels1)
{
    if (channel < 0.0) return 1.0;
    uint ch = min(uint(channel + 0.5), uint(LIGHT_CHANNEL_COUNT - 1));
    float4 v = ch >= 4u ? levels1 : levels0;
    uint c = ch & 3u;
    return c == 0u ? v.x : (c == 1u ? v.y : (c == 2u ? v.z : v.w));
}

// The shared chord integral evaluates the emitter radius, range window and
// reflector along the visible segment. Approximate density and transmittance
// once per lamp, then apply the same circuit levels as surface lighting.
//
// Culling, three phases per block of 64 lights, none of which changes the result:
// 1. Wave bundle: every view ray starts at the camera, so the wave's rays fit in one cone
//    (the first lane's direction, the widest angle to it, the longest length). The active
//    lanes share out the lights, two FogBundleMayHit tests each, and OR their bits into
//    the wave's candidates. 34 lights cost each lane two tests instead of 34.
// 2. Per lane: FogChordMayHit (closest point, no division) on the candidates only.
// 3. FogLightChord on the lane's set bits, lowest first: the same lights in the same
//    order as a plain loop, and both culls reject only lights whose chord is exactly 0.
float3 LightInScatter(float3 camPos, float3 endPos)
{
    float3 dv = endPos - camPos;
    float len = length(dv);
    if (len <= 1e-4) return 0.0;
    float3 dir = dv / len;
    float3 sum = 0;
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];

    // Phase 1 setup: the wave's ray bundle. The 1e-4 widening covers rounding in the cosines.
    // Both reductions run on the float bits as unsigned integers, which order like the floats
    // for non-negative values and reduce in one wave instruction instead of a shuffle ladder.
    // A negative cosine is clamped to 0: FogBundleMayHit then skips the angular test, exactly
    // as it would for the negative minimum.
    float3 axis = WaveReadLaneFirst(dir);
    float cosSpread = asfloat(WaveActiveMin(asuint(max(dot(dir, axis), 0.0)))) - 1e-4;
    float maxLen = asfloat(WaveActiveMax(asuint(len)));
    uint rank = WavePrefixCountBits(true);
    uint activeLanes = WaveActiveCountBits(true);
    float4 levels0 = float4(LightFlicker(0.0), LightFlicker(1.0), LightFlicker(2.0), LightFlicker(3.0));
    float4 levels1 = float4(LightFlicker(4.0), LightFlicker(5.0), LightFlicker(6.0), LightFlicker(7.0));

    // Blocks of 64 lights, so the scene's 34 take one pass: each lane tests two lights whose
    // loads are issued together (the second index is clamped so the load is always in
    // bounds), and the two halves of the mask reduce independently. One load latency and one
    // pair of reductions per pixel instead of two of each in sequence.
    [loop] for (uint base = 0; base < g.lightCount; base += 64u)
    {
        uint count = min(g.lightCount - base, 64u);
        uint bitsLo = 0, bitsHi = 0;
        [loop] for (uint k = rank; k < count; k += 2u * activeLanes)
        {
            uint k1 = k + activeLanes;
            PointLight C0 = lights[base + k];
            PointLight C1 = lights[base + min(k1, count - 1u)];
            bool hit0 = FogBundleMayHit(C0.pos - camPos, C0.range, axis, cosSpread, maxLen);
            bool hit1 = k1 < count && FogBundleMayHit(C1.pos - camPos, C1.range, axis, cosSpread, maxLen);
            if (hit0) { if (k < 32u) bitsLo |= 1u << k; else bitsHi |= 1u << (k - 32u); }
            if (hit1) { if (k1 < 32u) bitsLo |= 1u << k1; else bitsHi |= 1u << (k1 - 32u); }
        }
        uint candLo = WaveActiveBitOr(bitsLo);
        uint candHi = WaveActiveBitOr(bitsHi);

        [loop] while ((candLo | candHi) != 0u)
        {
            uint j;
            if (candLo != 0u) { j = firstbitlow(candLo); candLo &= candLo - 1u; }
            else { j = 32u + firstbitlow(candHi); candHi &= candHi - 1u; }
            uint i = base + j;
            PointLight L = lights[i];
            if (!FogChordMayHit(L.pos, L.range, camPos, dir, len)) continue;
            if (g.debugLight >= 0 && int(i) != g.debugLight) continue;
            float level = L.intensity * FogChannelLevel(L.flickerChannel, levels0, levels1);
            if (level <= 0.0) continue;
            float integral = FogLightChord(L, camPos, dir, len);
            if (integral <= 0.0) continue;
            float sigma = max(g.fogDensity * exp(-g.fogHeightFalloff * L.pos.y), FOG_LIGHT_MIN_DENS);
            float trans = exp(-FogOpticalDepth(camPos, L.pos));
            sum += L.color * (level * sigma * integral * trans / (4.0 * PI));
        }
    }
    return sum * FOG_LIGHT_SCATTER;
}

// The fog between the camera and worldPos (or SKY_FAR along a sky ray) as its two terms: radiance arriving from there
// reaches the camera as radiance * trans + scatter. The lamp loop runs once, so a caller that weights the terms
// differently (premultiplied transparents: the surface is attenuated, the fog in front of it scales with coverage)
// pays for one evaluation. The debug views fold in here: no_fog is trans 1, scatter 0; fog_only is trans 0.
void FogSplit(float3 worldPos, out float trans, out float3 scatter)
{
    trans = 1.0;
    scatter = 0.0;
    if (g.debugView == DEBUG_NO_FOG) return;
    float3 viewDir = normalize(worldPos - g.cameraPos);
    float t = exp(-FogOpticalDepth(g.cameraPos, worldPos));
    scatter = FogColor(viewDir) * (1.0 - t) + LightInScatter(g.cameraPos, worldPos);
    trans = g.debugView == DEBUG_FOG_ONLY ? 0.0 : t;
}

// Applies fog to radiance arriving from worldPos (or from SKY_FAR along a sky ray).
float3 ApplyFog(float3 radiance, float3 worldPos)
{
    float trans;
    float3 scatter;
    FogSplit(worldPos, trans, scatter);
    return radiance * trans + scatter;
}

#endif

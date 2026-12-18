// light_desc.h - how light leaves a PointLight, written once and compiled twice: by C++ (the bake, tools/lighttest)
// and by HLSL (the runtime direct light in lighting.hlsli, the fog halos in sky_fog.hlsli and the visible emitter in
// scene.hlsl). Every consumer of a light calls these functions, so the bulb you see, the light it casts, its halo in
// the fog and the bounce baked from it cannot disagree. Coordinator-owned contract; include after shader_shared.h.
//
// Units: intensity I is the irradiance at 1 m toward the brightest direction (colour * I), as in shader_shared.h.
// A light with radius r is a sphere of radiance I / (pi r^2) (a sphere seen from any side has projected area pi r^2).
#ifndef STALWART_LIGHT_DESC_H
#define STALWART_LIGHT_DESC_H

#ifdef __cplusplus
#include <algorithm>
#include <cmath>
namespace sw {
#define SWL_FN inline
#define SWL_IN(T) const T&
inline float SwlSaturate(float x) { return std::min(1.0f, std::max(0.0f, x)); }
inline float SwlSqrt(float x) { return std::sqrt(x); }
#else
#define SWL_FN
#define SWL_IN(T) T
float SwlSaturate(float x) { return saturate(x); }
float SwlSqrt(float x) { return sqrt(x); }
#endif

// Low two bits select the switch. Bits 2..4 encode flicker + 1 (zero is steady).
// The bake-anchor bit preserves the existing courtyard receiver footprint.
SWL_FN uint LightRouting(uint circuit, int flicker, bool bakeAnchor)
{
    return (circuit - LIGHT_CHANNEL_HERO) | (uint(flicker + 1) << 2u) | (bakeAnchor ? 32u : 0u);
}
SWL_FN uint LightCircuit(SWL_IN(PointLight) light) { return LIGHT_CHANNEL_HERO + (light.routing & 3u); }
SWL_FN int LightFlickerChannel(SWL_IN(PointLight) light) { return int((light.routing >> 2u) & 7u) - 1; }
SWL_FN bool LightBakeAnchor(SWL_IN(PointLight) light) { return (light.routing & 32u) != 0u; }
SWL_FN bool LightCaptureMuted(SWL_IN(PointLight) light) { return (light.routing & 64u) != 0u; }
SWL_FN float LightModulate(float circuit, float flicker) { return SwlSaturate(circuit) * flicker; }

// Retain the three rows and legacy summation order for the scene's used pairs.
// Slot 4 holds the legacy combined steady sum; slot 5 is spare. Slot 1 keeps statue bounce independently
// from the street poles in slot 8, so their default packing does not change.
SWL_FN uint LightBakeGroup(SWL_IN(PointLight) light)
{
    int flicker = LightFlickerChannel(light);
    if (flicker >= 0) return 2u + uint(flicker);
    uint circuit = LightCircuit(light);
    return circuit == LIGHT_CHANNEL_STREET && !LightBakeAnchor(light) ? 1u : 2u + circuit;
}
SWL_FN uint BakeGroupCircuit(uint group)
{
    if (group == 1u || group == 3u) return LIGHT_CHANNEL_STREET;
    if (group == 2u) return LIGHT_CHANNEL_STAIRWELL;
    return group - 2u;
}
SWL_FN int BakeGroupFlicker(uint group) { return group >= 2u && group <= 3u ? int(group - 2u) : -1; }

static const float kLightPi = 3.14159265f;
static const float kLightLegacyMinD2 = 0.04f;     // radius 0: the old point-light clamp at 0.2 m
static const float kLightDefaultConeSoft = 0.05f;

// Irradiance per unit intensity at squared distance d2 (m^2), including the smooth range window
// (1 - (d2/range^2)^2)^2. A light with a radius is evaluated as a sphere: 1 / (d2 + r^2), finite at the emitter.
SWL_FN float LightFalloff(SWL_IN(PointLight) L, float d2)
{
    float r2 = L.range * L.range;
    if (d2 >= r2) return 0.0f;
    float q = d2 / r2;
    float win = SwlSaturate(1.0f - q * q);
    win *= win;
    float denom = L.radius > 0.0f ? d2 + L.radius * L.radius : (d2 > kLightLegacyMinD2 ? d2 : kLightLegacyMinD2);
    return win / denom;
}

// Relative intensity toward the unit direction (dx, dy, dz) that points FROM the light TO the receiver:
// 1 inside the shade's cone, L.outside beyond it, with a smooth edge. A bare light (axis 0) returns 1.
SWL_FN float LightShade(SWL_IN(PointLight) L, float dx, float dy, float dz)
{
    float al = L.axis.x * L.axis.x + L.axis.y * L.axis.y + L.axis.z * L.axis.z;
    if (al < 1e-6f) return 1.0f;
    float c = (dx * L.axis.x + dy * L.axis.y + dz * L.axis.z) / SwlSqrt(al);
    float soft = L.coneSoft > 0.0f ? L.coneSoft : kLightDefaultConeSoft;
    float t = SwlSaturate((c - (L.coneCos - soft)) / (2.0f * soft));
    t = t * t * (3.0f - 2.0f * t);
    return L.outside + (1.0f - L.outside) * t;
}

// ---- the shade plane (PointLight.shadeY) ------------------------------------------------------------------------
// A slab over a bulb (an entrance canopy) can only hide receivers above the plane of its underside: the segment from
// the bulb to a point below that plane never reaches the slab, and for a point above it the segment crosses the plane
// at a spot that depends on its direction alone, so the cone describes which directions the slab covers. The shade
// therefore applies only from shadeY up, which keeps the slab's own underside, the door and the wall under it lit
// while the fog and the wall above stay dark. The shade fades in over kLightShadeYBand above shadeY so that a lit
// surface crossing the plane outside the slab never shows a one-pixel step. Set shadeY = underside + 1 cm, and the
// whole band then lies inside the slab wherever the slab is (its thickness must exceed 1 cm + the band).
static const float kLightShadeYBand = 0.02f;

// The shade toward a receiver at world height receiverY; (dx, dy, dz) as for LightShade. shadeY 0 returns LightShade
// unchanged. Every consumer with a receiver (direct light, the bake) calls this one.
SWL_FN float LightShadeAt(SWL_IN(PointLight) L, float dx, float dy, float dz, float receiverY)
{
    float shade = LightShade(L, dx, dy, dz);
    if (L.shadeY == 0.0f) return shade;
    float t = SwlSaturate((receiverY - L.shadeY) * (1.0f / kLightShadeYBand));
    t = t * t * (3.0f - 2.0f * t);
    return shade * t + (1.0f - t);   // exactly 1 below the band, exactly the shade above it
}

// The height at which the fog chord (post_fog.h) switches from the bare light to the shade: the middle of the band.
// The smoothstep is point-symmetric about that height, so a hard split there integrates to the same value as the
// band to first order; the remainder is bounded by the band's width times how fast the integrand changes across it.
SWL_FN float LightShadeSplitY(SWL_IN(PointLight) L)
{
    return L.shadeY + 0.5f * kLightShadeYBand;
}

// Share of the light's radiance an observer sees on its emitter, through its shade or lens (emitterTransmit; 1 when
// unset). One definition for the visible emitter (LightEmitterRadiance), the reflection of the emitter (lighting.hlsli
// LightBRDF and its cap) and, later, mirrored puddles. Diffuse illumination, the bake and the fog use the full intensity.
SWL_FN float LightSeenTransmit(SWL_IN(PointLight) L)
{
    return L.emitterTransmit > 0.0f ? L.emitterTransmit : 1.0f;
}

// Radiance of the visible emitter per unit colour and level: I / (pi r^2), times what its shade or lens lets through.
// 0 for a light without a radius (the emitter then keeps its material's emissive value).
SWL_FN float LightEmitterRadiance(SWL_IN(PointLight) L)
{
    if (L.radius <= 0.0f) return 0.0f;
    return L.intensity * LightSeenTransmit(L) / (kLightPi * L.radius * L.radius);
}

// Radiant flux per unit colour (the integral of intensity over the sphere, ignoring the cone's soft edge):
// 4 pi I for a bare light; 2 pi I [(1 - coneCos) + (1 + coneCos) * outside] for a shaded one. For energy checks.
SWL_FN float LightFlux(SWL_IN(PointLight) L)
{
    float al = L.axis.x * L.axis.x + L.axis.y * L.axis.y + L.axis.z * L.axis.z;
    if (al < 1e-6f) return 4.0f * kLightPi * L.intensity;
    return 2.0f * kLightPi * L.intensity * ((1.0f - L.coneCos) + (1.0f + L.coneCos) * L.outside);
}

// Size used to widen specular highlights so a lamp reflects as a disc, not a pin-prick.
SWL_FN float LightSourceRadius(SWL_IN(PointLight) L, float legacyRadius)
{
    return L.radius > 0.0f ? L.radius : legacyRadius;
}

#ifdef __cplusplus
} // namespace sw
#endif
#endif

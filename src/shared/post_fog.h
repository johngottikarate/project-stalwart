// Single-scattering chord integral shared by HLSL and fogtest. Distances in
// the local chord are divided by light range to keep the window polynomial small.
#ifndef STALWART_POST_FOG_H
#define STALWART_POST_FOG_H

#include "shader_shared.h"
#include "light_desc.h"


#ifdef __cplusplus
namespace sw {
#define SWF_INLINE inline
#define SWF_IN(T) const T&
#define SWF_IN_OUT(T) T&
#define SWF_MIN std::min
#define SWF_MAX std::max
#define SWF_ABS std::fabs
#define SWF_ATAN std::atan
#define SWF_ATAN2 std::atan2
#define SWF_TAN std::tan
#define SWF_LOOP
#else
#define SWF_INLINE
#define SWF_IN(T) T
#define SWF_IN_OUT(T) inout T
#define SWF_MIN min
#define SWF_MAX max
#define SWF_ABS abs
#define SWF_ATAN atan
#define SWF_ATAN2 atan2
#define SWF_TAN tan
#define SWF_LOOP [loop]
#endif

SWF_INLINE float FogDot(float3 a, float3 b)
{
#ifdef __cplusplus
    return a.x * b.x + a.y * b.y + a.z * b.z;
#else
    return dot(a, b);
#endif
}

// The attenuation numerator (1-q^2)^2 divided by (q+rr), with
// q=h2+x^2. Polynomial terms and the arctangent remainder are integrated
// separately. A sphere radius of zero uses this outside its legacy clamp.
SWF_INLINE float FogRadialUnclamped(float lo, float hi, float h2, float rr)
{
    const float width2 = SWF_MAX(h2 + rr, 1.0e-16f);
    const float width = SwlSqrt(width2);
    const float radiusWindow = 1.0f - rr * rr;
    const float c0 = (h2 - rr) * (h2 * h2 - 2.0f + rr * rr);
    const float c2 = h2 * (3.0f * h2 - 2.0f * rr) + rr * rr - 2.0f;
    const float c4 = 3.0f * h2 - rr;
    const float lo2 = lo * lo, hi2 = hi * hi;
    const float f0 = lo * (c0 + lo2 * (c2 / 3.0f + lo2 * (c4 / 5.0f + lo2 / 7.0f)));
    const float f1 = hi * (c0 + hi2 * (c2 / 3.0f + hi2 * (c4 / 5.0f + hi2 / 7.0f)));
    // atan2 avoids subtracting two angles rounded to pi/2 along an axial ray.
    const float angle = SWF_ATAN2(width * (hi - lo), width2 + lo * hi);
    return SWF_MAX(f1 - f0 + radiusWindow * radiusWindow * angle / width, 0.0f);
}

SWF_INLINE float FogRadialClampPrimitive(float x, float h2)
{
    const float x2 = x * x;
    const float window = 1.0f - h2 * h2;
    return x * (window * window + x2 * (-4.0f * h2 * window / 3.0f +
           x2 * ((6.0f * h2 * h2 - 2.0f) / 5.0f + x2 * (4.0f * h2 / 7.0f + x2 / 9.0f))));
}

// One FogRadialUnclamped site, reached at most twice: the shader inlines this function, and
// each extra site was another copy of the polynomial and arctangent in a large pixel shader.
SWF_INLINE float FogRadial(float lo, float hi, float h2, float rr, float clamp2)
{
    float integral = 0.0f;
    float pieceLo = lo, pieceHi = hi, nextLo = 0.0f, nextHi = 0.0f;
    if (h2 < clamp2)
    {
        const float edge = SwlSqrt(clamp2 - h2);
        const float insideLo = SWF_MAX(lo, -edge);
        const float insideHi = SWF_MIN(hi, edge);
        if (insideHi > insideLo)
        {
            integral = (FogRadialClampPrimitive(insideHi, h2) - FogRadialClampPrimitive(insideLo, h2)) / clamp2;
            pieceHi = insideLo;                 // empty unless lo < insideLo
            nextLo = insideHi; nextHi = hi;     // empty unless hi > insideHi
        }
    }
    SWF_LOOP
    for (int i = 0; i < 2; ++i)
    {
        if (pieceHi > pieceLo) integral += FogRadialUnclamped(pieceLo, pieceHi, h2, rr);
        pieceLo = nextLo; pieceHi = nextHi; nextLo = 0.0f; nextHi = 0.0f;
    }
    return integral;
}

SWF_INLINE float FogConeRoot(float t, float across, float along, float edge, float lo, float hi)
{
    // Squaring intersects two cones. Keep only the one on the signed side of the light.
    return t > lo && t < hi && (across + along * t) * edge >= 0.0f ? t : hi;
}

SWF_INLINE float2 FogConeRoots(float across, float along, float h2, float edge, float lo, float hi)
{
    if (SWF_ABS(edge) >= 1.0f) return float2(hi, hi);
    if (SWF_ABS(edge) < 1.0e-6f)
    {
        const float root = SWF_ABS(along) >= 1.0e-6f ? -across / along : hi;
        return float2(FogConeRoot(root, across, along, 0.0f, lo, hi), hi);
    }

    const float edge2 = edge * edge;
    const float a = along * along - edge2;
    const float b = across * along;
    const float c = across * across - edge2 * h2;
    if (SWF_ABS(a) < 1.0e-7f)
    {
        const float root = SWF_ABS(b) >= 1.0e-12f ? -c / (2.0f * b) : hi;
        return float2(FogConeRoot(root, across, along, edge, lo, hi), hi);
    }
    const float discriminant = edge2 * (across * across + a * h2);
    if (discriminant < 0.0f) return float2(hi, hi);
    const float root = SwlSqrt(discriminant);
    // Solve the larger root first to avoid cancellation in a grazing chord.
    const float q = -b - (b >= 0.0f ? root : -root);
    if (q == 0.0f) return float2(FogConeRoot(0.0f, across, along, edge, lo, hi), hi);
    return float2(FogConeRoot(q / a, across, along, edge, lo, hi),
                  FogConeRoot(c / q, across, along, edge, lo, hi));
}

SWF_INLINE float3 FogChordPoint(float3 offset, float3 dir, float x)
{
    return float3(offset.x + dir.x * x, offset.y + dir.y * x, offset.z + dir.z * x);
}

SWF_INLINE float FogShadeAt(SWF_IN(PointLight) light, float3 p, float q)
{
    const float invLength = 1.0f / SwlSqrt(SWF_MAX(q, 1.0e-20f));
    return LightShade(light, p.x * invLength, p.y * invLength, p.z * invLength);
}

// Four Gauss-Legendre nodes over the soft spans in the angular coordinate
// theta=atan(x/width). The change of variable concentrates effort near the emitter.
// base is subtracted from the shade: FogLightChord integrates the spill floor analytically
// over the whole chord and asks only for the shade above it, (1 - outside) * smoothstep.
SWF_INLINE float FogSoftSpan(SWF_IN(PointLight) light, float3 offset, float3 dir,
                             float lo, float hi, float h2, float rr, float clamp2, float base)
{
    const float width2 = SWF_MAX(SWF_MAX(h2 + rr, clamp2), 1.0e-16f);
    const float width = SwlSqrt(width2);
    const float t0 = SWF_ATAN(lo / width), t1 = SWF_ATAN(hi / width);
    const float middle = (t0 + t1) * 0.5f, halfWidth = (t1 - t0) * 0.5f;
    const float nodes[4] = {-0.861136312f, -0.339981044f, 0.339981044f, 0.861136312f};
    const float weights[4] = {0.347854845f, 0.652145155f, 0.652145155f, 0.347854845f};
    const float range2 = light.range * light.range;
    float sum = 0.0f;
#ifndef __cplusplus
    [unroll]
#endif
    for (int i = 0; i < 4; ++i)
    {
        const float x = width * SWF_TAN(middle + nodes[i] * halfWidth);
        const float q = h2 + x * x;
        const float shape = FogShadeAt(light, FogChordPoint(offset, dir, x), q) - base;
        sum += weights[i] * shape * LightFalloff(light, q * range2) * (x * x + width2);
    }
    return sum * halfWidth * range2 / width;
}

// Cheap cull for the light loop: does the segment [origin, origin+dir*len] come within
// the light's range? It needs only pos and range, has no division or square root, and
// is false only where FogLightChord returns exactly 0 (the chord rejects h2 >= 1 or an
// empty clip). The 1e-3 margin on range^2 absorbs the rounding difference between this
// closest-point form and the chord's normalized one; fogtest checks the rejection holds.
SWF_INLINE bool FogChordMayHit(float3 lightPos, float range, float3 origin, float3 dir, float len)
{
    const float3 toLight = float3(lightPos.x - origin.x, lightPos.y - origin.y, lightPos.z - origin.z);
    const float t = SWF_MIN(SWF_MAX(FogDot(toLight, dir), 0.0f), len);
    const float3 miss = float3(toLight.x - dir.x * t, toLight.y - dir.y * t, toLight.z - dir.z * t);
    return range > 0.0f && len > 0.0f && FogDot(miss, miss) < range * range * 1.001f;
}

// Bundle cull, shared by a whole wave: can any segment that leaves the common origin
// within acos(cosSpread) of the unit axis, and is no longer than maxLen, come within
// the light's range? toLight is the light position minus the origin. The sphere is
// hit only if its centre is within reach and within spread + asin(range/distance)
// of the axis. Both angles stay below pi/2 here, so comparing cosines is exact.
// Margins on range and on cosSpread (applied by the caller) only keep extra lights.
SWF_INLINE bool FogBundleMayHit(float3 toLight, float range, float3 axis, float cosSpread, float maxLen)
{
    const float reach = range * 1.001f + 1.0e-3f;
    const float d2 = FogDot(toLight, toLight);
    if (d2 <= reach * reach) return true;          // the origin is inside the range
    const float d = SwlSqrt(d2);
    if (d > maxLen + reach) return false;          // out of reach of the longest segment
    if (cosSpread <= 0.0f) return true;            // a bundle this wide gets no angular test
    const float sinB = reach / d, cosB = SwlSqrt(SWF_MAX(1.0f - sinB * sinB, 0.0f));
    const float sinSpread = SwlSqrt(SWF_MAX(1.0f - cosSpread * cosSpread, 0.0f));
    return FogDot(toLight, axis) >= d * (cosSpread * cosB - sinSpread * sinB);
}

// Up to three (interval, weight) radial terms, filled in order, skipping empty or unweighted
// ones so that lanes of a wave line up on the same loop iteration. Fixed slots, no array:
// a dynamically indexed local array would be lowered to scratch memory.
struct FogTerms
{
    float lo0, hi0, w0, lo1, hi1, w1, lo2, hi2, w2;
    int count;
};

SWF_INLINE void FogPushTerm(SWF_IN_OUT(FogTerms) t, float lo, float hi, float w)
{
    if (!(hi > lo) || w == 0.0f) return;
    if (t.count == 0) { t.lo0 = lo; t.hi0 = hi; t.w0 = w; }
    else if (t.count == 1) { t.lo1 = lo; t.hi1 = hi; t.w1 = w; }
    else { t.lo2 = lo; t.hi2 = hi; t.w2 = w; }
    ++t.count;
}

// Integral of LightFalloff times LightShadeAt along [origin, origin+dir*len].
// dir is unit-length. Medium density, transmittance and intensity are applied by the caller.
//
// LightShade is outside + (1 - outside) * smoothstep across the reflector's soft edge, so the
// chord splits exactly into: outside * the radial integral over the whole chord, plus
// (1 - outside) * the radial integral where the shade is full, plus the shade above the spill
// floor across the soft spans (Gauss-Legendre). A ray under a street lamp costs two analytic
// radial integrals instead of one per span, and every case runs the same two small loops.
//
// The shade plane (PointLight.shadeY, light_desc.h): the chord's height is linear in x, so the
// part below LightShadeSplitY is one interval B, where the light is bare, and the rest is one
// interval A, where the shade applies. B is a span of full light like any other: it shares the
// (1 - outside) weight of the full spans and merges with the full span it touches. A full span
// set on A that is not one interval is two spans at A's two ends (the cosine has a single
// extremum), so one of them touches B: the queue still needs at most three terms.
SWF_INLINE float FogLightChord(SWF_IN(PointLight) light, float3 origin, float3 dir, float len)
{
    if (light.range <= 0.0f || len <= 0.0f) return 0.0f;
    const float invRange = 1.0f / light.range;
    const float3 toLight = float3(light.pos.x - origin.x, light.pos.y - origin.y, light.pos.z - origin.z);
    const float s = FogDot(toLight, dir);
    const float3 offset = float3((s * dir.x - toLight.x) * invRange,
                                 (s * dir.y - toLight.y) * invRange,
                                 (s * dir.z - toLight.z) * invRange);
    const float h2 = FogDot(offset, offset);
    if (h2 >= 1.0f) return 0.0f;
    const float extent = SwlSqrt(1.0f - h2);
    float lo = SWF_MAX(-s * invRange, -extent);
    float hi = SWF_MIN((len - s) * invRange, extent);
    if (hi <= lo) return 0.0f;

    const float normalizedRadius = light.radius * invRange;
    const float rr = light.radius > 0.0f ? normalizedRadius * normalizedRadius : 0.0f;
    const float clamp2 = light.radius > 0.0f ? 0.0f : kLightLegacyMinD2 * invRange * invRange;
    const float axis2 = FogDot(light.axis, light.axis);
    const bool shaded = axis2 >= 1.0e-6f && light.outside != 1.0f;

    // A = [aLo, aHi] sees the shade, B = [bLo, bHi] the bare light. Without a plane A is the chord.
    float aLo = lo, aHi = hi, bLo = 0.0f, bHi = 0.0f;
    if (shaded && light.shadeY != 0.0f)
    {
        // Below the plane where dir.y * x < rise, the plane's height over the closest point. Measured from the
        // origin in world units, so a level ray's side of the plane is exact (the difference of two near heights).
        const float rise = (LightShadeSplitY(light) - origin.y - dir.y * s) * invRange;
        if (dir.y > 0.0f) { bLo = lo; bHi = SWF_MIN(rise / dir.y, hi); }
        else if (dir.y < 0.0f) { bLo = SWF_MAX(rise / dir.y, lo); bHi = hi; }
        else if (rise > 0.0f) { bLo = lo; bHi = hi; }
        if (!(bHi > bLo)) { bLo = 0.0f; bHi = 0.0f; }   // all above: exactly the chord without a plane
        else if (bLo <= lo && bHi >= hi) aHi = aLo;     // all below: bare
        else
        {
            // Crossing. Turn a falling chord around (x -> -x, dir -> -dir: the same points, the same
            // closest point), so that B always comes first and the span scan below meets it first.
            float xp = dir.y > 0.0f ? bHi : bLo;   // where the chord meets the plane
            if (dir.y < 0.0f)
            {
                dir = float3(-dir.x, -dir.y, -dir.z);
                const float oldLo = lo;
                lo = -hi; hi = -oldLo; xp = -xp;
            }
            bLo = lo; bHi = xp; aLo = xp; aHi = hi;
        }
    }

    FogTerms terms;
    terms.lo0 = 0.0f; terms.hi0 = 0.0f; terms.w0 = 0.0f;
    terms.lo1 = 0.0f; terms.hi1 = 0.0f; terms.w1 = 0.0f;
    terms.lo2 = 0.0f; terms.hi2 = 0.0f; terms.w2 = 0.0f;
    terms.count = 0;
    float soft0Lo = 0.0f, soft0Hi = 0.0f, soft1Lo = 0.0f, soft1Hi = 0.0f;
    const float soft = light.coneSoft > 0.0f ? light.coneSoft : kLightDefaultConeSoft;

    if (!shaded || !(aHi > aLo))
        FogPushTerm(terms, lo, hi, 1.0f);
    else if (h2 < 1.0e-14f)
    {
        // An axial ray has two constant directions with an abrupt change at the lamp.
        FogPushTerm(terms, bLo, bHi, 1.0f);
        FogPushTerm(terms, aLo, SWF_MIN(aHi, 0.0f), LightShade(light, -dir.x, -dir.y, -dir.z));
        FogPushTerm(terms, SWF_MAX(aLo, 0.0f), aHi, LightShade(light, dir.x, dir.y, dir.z));
    }
    else
    {
        const float invAxis = 1.0f / SwlSqrt(axis2);
        const float across = FogDot(offset, light.axis) * invAxis;
        const float along = FogDot(dir, light.axis) * invAxis;
        // Which shade edges does A cross? Seen from the lamp, the line sweeps half a
        // great circle, so its cosine to the axis is one sinusoid in that angle, with a single
        // extremum where d/dx (across + along x) / sqrt(h2 + x^2) = 0, at x = along h2 / across,
        // of value +-sqrt(along^2 + across^2 / h2). On the clipped chord the range of the cosine
        // is therefore spanned by the two end values and that extremum when it falls inside.
        // An edge outside that range has no root on the chord, so its quadratic is skipped.
        // The 1e-4 margin keeps any chord that the root solve could round onto an edge.
        const float lowerEdge = light.coneCos - soft, upperEdge = light.coneCos + soft;
        const float cosLo = (across + along * aLo) / SwlSqrt(h2 + aLo * aLo);
        const float cosHi = (across + along * aHi) / SwlSqrt(h2 + aHi * aHi);
        const float peak = along * h2;
        const bool interior = across > 0.0f ? (peak > across * aLo && peak < across * aHi)
                            : (across < 0.0f && peak < across * aLo && peak > across * aHi);
        const float extremum = SwlSqrt(along * along + across * across / h2);
        const float chordMax = interior && across > 0.0f ? extremum : SWF_MAX(cosLo, cosHi);
        const float chordMin = interior && across < 0.0f ? -extremum : SWF_MIN(cosLo, cosHi);
        const float margin = 1.0e-4f;
        const bool crossLower = chordMin < lowerEdge + margin && chordMax > lowerEdge - margin;
        const bool crossUpper = chordMin < upperEdge + margin && chordMax > upperEdge - margin;
        const float fullWeight = 1.0f - light.outside;
        if (!crossLower && !crossUpper)
        {
            // One span of a single kind. Most rays that pass above or beside a street lamp end here.
            if (chordMin >= upperEdge) FogPushTerm(terms, lo, hi, 1.0f);
            else
            {
                FogPushTerm(terms, lo, hi, light.outside);
                FogPushTerm(terms, bLo, bHi, fullWeight);
                if (chordMax > lowerEdge) { soft0Lo = aLo; soft0Hi = aHi; }
            }
        }
        else
        {
            const float2 lower = crossLower ? FogConeRoots(across, along, h2, lowerEdge, aLo, aHi) : float2(aHi, aHi);
            const float2 upper = crossUpper ? FogConeRoots(across, along, h2, upperEdge, aLo, aHi) : float2(aHi, aHi);
            const float a = SWF_MIN(lower.x, lower.y), b = SWF_MAX(lower.x, lower.y);
            const float c = SWF_MIN(upper.x, upper.y), d = SWF_MAX(upper.x, upper.y);
            const float middleLo = SWF_MAX(a, c), middleHi = SWF_MIN(b, d);
            const float cuts[5] = {SWF_MIN(a, c), SWF_MIN(middleLo, middleHi), SWF_MAX(middleLo, middleHi), SWF_MAX(b, d), aHi};

            // Classify the five spans by the shade at their middle (no integration here).
            // The cosine is one sinusoid, so there are at most two full spans and two soft
            // spans. A third soft span can only come from rounding at a root, is a few ulps
            // wide, and keeps just its spill-floor share through the whole-chord term.
            // While the scan is still next to B, full spans join B's term.
            FogPushTerm(terms, lo, hi, light.outside);
            bool joinB = bHi > bLo;
            float begin = aLo;
            int softCount = 0;
#ifndef __cplusplus
            [unroll]
#endif
            for (int i = 0; i < 5; ++i)
            {
                const float end = SWF_MAX(cuts[i], begin);
                const float m = (begin + end) * 0.5f;
                const float cosine = (across + along * m) / SwlSqrt(h2 + m * m);
                if (end > begin)
                {
                    const bool full = cosine >= upperEdge;
                    if (joinB && full) bHi = end;
                    else
                    {
                        joinB = false;
                        if (full) FogPushTerm(terms, begin, end, fullWeight);
                        else if (cosine > lowerEdge)
                        {
                            if (softCount == 0) { soft0Lo = begin; soft0Hi = end; }
                            else if (softCount == 1) { soft1Lo = begin; soft1Hi = end; }
                            ++softCount;
                        }
                    }
                }
                begin = end;
            }
            FogPushTerm(terms, bLo, bHi, fullWeight);
        }
    }

    // One FogRadial site for every case.
    float integral = 0.0f;
    SWF_LOOP
    for (int i = 0; i < terms.count; ++i)
    {
        integral += terms.w0 * FogRadial(terms.lo0, terms.hi0, h2, rr, clamp2);
        terms.lo0 = terms.lo1; terms.hi0 = terms.hi1; terms.w0 = terms.w1;
        terms.lo1 = terms.lo2; terms.hi1 = terms.hi2; terms.w1 = terms.w2;
    }
    // One FogSoftSpan site: the shade above the spill floor across at most two soft spans.
    SWF_LOOP
    for (int k = 0; k < 2 && soft0Hi > soft0Lo; ++k)
    {
        integral += FogSoftSpan(light, offset, dir, soft0Lo, soft0Hi, h2, rr, clamp2, light.outside);
        soft0Lo = soft1Lo; soft0Hi = soft1Hi; soft1Lo = 0.0f; soft1Hi = 0.0f;
    }
    return integral * invRange;
}

#ifdef __cplusplus
} // namespace sw
#endif
#undef SWF_INLINE
#undef SWF_IN
#undef SWF_IN_OUT
#undef SWF_MIN
#undef SWF_MAX
#undef SWF_ABS
#undef SWF_ATAN
#undef SWF_ATAN2
#undef SWF_TAN
#undef SWF_LOOP
#endif

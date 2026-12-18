// slab_shade.h - the light shade (light_desc.h) that a slab over a bulb forms: entrance canopies today, balconies,
// bus shelters and porch roofs next. Used by block_gen.cpp (the block entrances) and street_build.cpp (the street
// porch), and checked by lighttest and fogtest against the slab it was fitted to.
#pragma once
#include "geometry/geo_util.h"
#include "shared/shader_shared.h"

#include <algorithm>

namespace sw::geo {

// shadeY sits this far above the slab's underside: the soffit is below the plane (lit), and the plane plus the
// shade's fade-in band (kLightShadeYBand) lie inside the slab, so no visible surface crosses them under the slab.
constexpr float kShadePlaneAboveUnderside = 0.01f;

// The slab is open at the front and both sides and a wall closes the back. corner[] is its open lower outline in world
// space (wall-left, front-left, front-right, wall-right): the lowest, outermost edge a ray from the bulb must clear,
// so a drip edge that hangs below the soffit counts. topRise is the slab's height above that outline; underY is the
// height of the soffit itself.
//
// The cone is the least-squares circle on the unit sphere through the outline's directions seen from the bulb, so an
// off-centre bulb gets a tilted cone. That circle's plane normal is the direction along which those unit vectors vary
// least: the smallest eigenvector of their covariance C, found by power iteration on trace(C) I - C (whose largest
// eigenvector it is). The soft edge spans the outline's spread around the circle, and its dark end never comes below
// the upper outline, so the slab's top and everything over it are fully dark: not the fog, not the wall above, not the
// bake. shadeY limits all of that to receivers above the soffit, so the soffit, the door and the steps keep the bulb.
inline void ShadeUnderSlab(PointLight& L, const V3 (&corner)[4], float topRise, float underY)
{
    constexpr int kSeg = 16, kN = 3 * kSeg + 1;
    const V3 pos{L.pos.x, L.pos.y, L.pos.z};
    V3 lower[kN], upper[kN], mean{};
    for (int i = 0; i < kN; ++i)
    {
        const int s = std::min(i / kSeg, 2);
        const float t = static_cast<float>(i - s * kSeg) / static_cast<float>(kSeg);
        const V3 p = corner[s] + (corner[s + 1] - corner[s]) * t;
        lower[i] = Normalize(p - pos);
        upper[i] = Normalize(p + V3{0, topRise, 0} - pos);
        mean += lower[i];
    }
    mean = mean * (1.0f / static_cast<float>(kN));
    float C[3][3] = {};
    for (const V3& d : lower)
    {
        const float e[3] = {d.x - mean.x, d.y - mean.y, d.z - mean.z};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) C[r][c] += e[r] * e[c];
    }
    const float tr = C[0][0] + C[1][1] + C[2][2];
    V3 a{0, -1, 0};
    for (int it = 0; it < 64; ++it)
    {
        const float v[3] = {a.x, a.y, a.z};
        float w[3];
        for (int r = 0; r < 3; ++r) w[r] = tr * v[r] - (C[r][0] * v[0] + C[r][1] * v[1] + C[r][2] * v[2]);
        a = Normalize(V3{w[0], w[1], w[2]});
    }
    if (a.y > 0.0f) a = -a;   // the lit side faces down, out from under the slab
    float lo = 1.0f, hi = -1.0f, top = -1.0f;
    for (int i = 0; i < kN; ++i)
    {
        lo = std::min(lo, Dot(a, lower[i]));
        hi = std::max(hi, Dot(a, lower[i]));
        top = std::max(top, Dot(a, upper[i]));
    }
    lo = std::max(lo, top);
    L.axis = {a.x, a.y, a.z};
    L.coneCos = 0.5f * (lo + hi);
    L.coneSoft = std::max(0.5f * (hi - lo), 0.002f);
    L.outside = 0.0f;
    L.shadeY = underY + kShadePlaneAboveUnderside;
}

} // namespace sw::geo

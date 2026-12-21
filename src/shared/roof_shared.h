// roof_shared.h - the fields that shape the roofs and the walked floors, written once and compiled twice: by C++
// (src/geometry/block_roof.cpp builds the geometry from them, tools/rooftest.cpp checks it) and by HLSL
// (shaders/roof_floor.hlsli shades the same surfaces from the same numbers). Coordinator-owned contract
// (2026-12-19, phase 2b "roofs and walked floors"); the fields themselves are the shading/geometry work.
//
// Footfall: how much a point of a stair or landing is walked on, 0..1. People keep to the line from the path to the
//   door, so wear concentrates in a band about a shoe-and-a-half wide on the door axis, and on each tread it is
//   strongest at the front, where the ball of the foot lands going up and the heel lands going down. The geometry uses
//   it for the dished tread and the worn, chipped nosing; the shader uses it for the polish, the exposed aggregate and
//   the tracked-in dirt. One function, so the worn edge and the worn colour cannot disagree.
// NosingImpact: the ends of a nosing, where shovels, prams and the cheek walls' frost heave hit the arris (0..1).
#ifndef STALWART_ROOF_SHARED_H
#define STALWART_ROOF_SHARED_H

#ifdef __cplusplus
#include <cmath>
namespace sw {
#define RF_FN inline
inline float RfExp(float x) { return std::exp(x); }
inline float RfAbs(float x) { return std::fabs(x); }
inline float RfSqrt(float x) { return std::sqrt(x); }
#else
#define RF_FN
float RfExp(float x) { return exp(x); }
float RfAbs(float x) { return abs(x); }
float RfSqrt(float x) { return sqrt(x); }
#endif

RF_FN float RfSat(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
RF_FN float RfSmooth(float a, float b, float x)
{
    float t = RfSat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// Walked band across a flight, 0..1 at the door axis. A narrow core (one person on the axis, sigma 0.28 m) over a wide
// skirt (people passing each other, sigma 0.60 m), falling to nothing in the last 0.12 m before the end of the step.
// across: metres from the door axis along the step; halfWidth: half the step's length.
RF_FN float FootfallAcross(float across, float halfWidth)
{
    float a = across / 0.28f, b = across / 0.60f;
    float band = 0.72f * RfExp(-0.5f * a * a) + 0.28f * RfExp(-0.5f * b * b);
    return band * (1.0f - RfSmooth(halfWidth - 0.12f, halfWidth, RfAbs(across)));
}

// Along a tread or landing: strongest at the nosing, 45 % of that over the rest of the going.
// toNosing: metres back from the nosing line (0 at the arris); going: the tread's depth.
RF_FN float FootfallAlong(float toNosing, float going)
{
    if (toNosing < 0.0f || toNosing > going) return 0.0f;
    return 0.45f + 0.55f * RfExp(-toNosing / 0.12f);
}

// traffic: 1 for a block entrance used by ~70 flats for decades, about 0.15 for a loggia floor.
RF_FN float Footfall(float across, float halfWidth, float toNosing, float going, float traffic)
{
    return RfSat(traffic * FootfallAcross(across, halfWidth) * FootfallAlong(toNosing, going));
}

RF_FN float NosingImpact(float across, float halfWidth)
{
    return RfSmooth(halfWidth - 0.22f, halfWidth - 0.02f, RfAbs(across));
}

// Tread attributes carried in the vertex's panel fields (MAT_TREAD only; it is never a facade surface):
//   panelPos.x = across (m from the door axis), panelPos.y = toNosing (m back from the nosing line, 0 on the riser),
//   panelSize  = (halfWidth, going), extra.y = depth below the tread's top plane (m, the riser's height below the arris),
//   windowRect = (traffic, element index from the bottom, kind, element count); kind 0: concrete with a bare nosing,
//   1: concrete under a steel angle, 2: the steel angle itself, 3: the handrail and its posts (traffic 0; panelPos.x =
//   metres along the pipe).
#define TREAD_DISH_MAX 0.006f  // deepest hollow worn into a tread at Footfall 1 (m)

// How much of the snow a tread keeps (the snow shader's cover scale): trodden off the walked line, where what is left
// is compacted grey slush (the snow shader greys it by 1 - keep) rather than an edge; the ends of the steps keep
// theirs. Saturates at Footfall 0.3: a landing's middle (Footfall about 0.45) is walked over by every resident.
RF_FN float TreadSnowKeep(float across, float halfWidth, float toNosing, float going, float traffic)
{
    float trod = Footfall(across, halfWidth, toNosing < 0.0f ? 0.0f : toNosing, going, traffic);
    return 1.0f - 0.95f * RfSmooth(0.0f, 0.3f, trod);
}

// ---- Snow from its causes (roofs today; built so the ground can call it with its own causes later)
// The scene's one prevailing winter wind: south-westerly, blowing FROM azimuth 225 deg (+z north, +x east, as the sun's
// azimuth). Moscow sodar 2004-2014 (Russ. Meteorol. Hydrol. 2015, doi 10.3103/S1068373915100015): a stable SW mode, easterly in
// Siberian-high spells. Drift, scour and later chimney smoke all read these two numbers.
#define SCENE_WIND_TO_X 0.70711f   // the direction the wind blows TOWARD (north-east), unit, in the xz plane
#define SCENE_WIND_TO_Z 0.70711f
#define SNOW_FALL_DEPTH_M 0.25f    // settled depth on open level ground at snow amount 1 (m); scene.cfg [weather] snow scales it

// Relative depth (1 = the open-ground fall) from what moves snow, each cause 0..1:
//   shelter  - the lee of an obstruction or the foot of a windward face, where the wind drops what it carries
//   exposure - open, wind-swept surface the wind scours down to a thin crust
//   melt     - heat leaking from a stack, a warm wall or a roof light
//   wear     - feet, wheels, a shovel
// The causes are inputs, the physics is here: the roof bakes its own (block_roof.cpp), the ground could pass the
// building lee, paths and trees.
RF_FN float SnowDepthFromCauses(float shelter, float exposure, float melt, float wear)
{
    float d = (1.0f + 1.8f * RfSat(shelter)) * (1.0f - 0.92f * RfSat(exposure));
    return d * (1.0f - RfSat(melt)) * (1.0f - 0.9f * RfSat(wear));
}

// Cover (0..1) from settled depth (m) and the surface's grain (0..1: sastrugi, the scan's relief): under ~1 cm the
// snow lies in a patchy crust between the bumps, grey where it is thin (the snow shader's slush); 5 cm hides it.
RF_FN float SnowCoverFromDepth(float depthM, float grain)
{
    return RfSmooth(0.012f, 0.050f, depthM * (0.55f + 0.9f * RfSat(grain)));
}

// The parapet's share of the roof snow, exact at any point. Distance to a straight parapet is analytic in the roof's
// own frame (x along the block, z across it), so the shader evaluates this per pixel from the interpolated position
// and the per-roof constants, and only the smooth room and stack terms are baked on the grid (block_roof.cpp).
// Over an upwind parapet the flow separates and reattaches a few parapet heights in: a small eddy drift at its foot,
// then a scoured band; against a downwind parapet the wind drops a windward drift (SP 20.13330.2016 annex B, ASCE 7
// 7.7-7.8: drift width w = 4 hd). rect = (x0, x1, z0, z1); wind = the local direction it blows toward; hp = height.
struct RoofParapet { float shelter; float scour; };
RF_FN RoofParapet RoofParapetAt(float x, float z, float x0, float x1, float z0, float z1, float wx, float wz, float hp)
{
    RoofParapet p;
    p.shelter = 0.0f;
    p.scour = 0.0f;
    hp = hp > 0.2f ? hp : 0.2f;
    float d[4] = {x - x0, x1 - x, z - z0, z1 - z};
    float facing[4] = {-wx, wx, -wz, wz};   // < 0: the wind comes in over this edge
    for (int i = 0; i < 4; ++i)
    {
        float di = d[i] > 0.0f ? d[i] : 0.0f;
        float f = facing[i];
        if (f < 0.0f)
        {
            float tail = di - 2.0f * hp;
            p.shelter = p.shelter > -f * RfExp(-di / (0.6f * hp)) ? p.shelter : -f * RfExp(-di / (0.6f * hp));
            float s = -f * RfSmooth(0.4f * hp, 1.4f * hp, di) * RfExp(-(tail > 0.0f ? tail : 0.0f) / (2.0f * hp));
            p.scour = p.scour > s ? p.scour : s;
        }
        else
        {
            float s = 0.7f * f * RfExp(-di / (1.2f * hp));
            p.shelter = p.shelter > s ? p.shelter : s;
        }
    }
    return p;
}

// Relative depth from the parapet's terms and the baked room / stack terms (shelter, and keep = what melt and wear
// leave): the one combination both the bake reference and the shader use.
RF_FN float RoofRelDepth(RoofParapet p, float bakedShelter, float keep)
{
    float shelter = RfSat(p.shelter > bakedShelter ? p.shelter : bakedShelter);
    float exposure = RfSat(0.3f + 0.9f * p.scour - 1.5f * shelter);
    return SnowDepthFromCauses(shelter, exposure, 1.0f - RfSat(keep), 0.0f);
}

// Relative depth on a sheet-metal ledge (parapet cap, machine-room lid, stack hood) of size (sx, sz) at (px, pz) from its
// corner, wind (wx, wz) in the same axes: a loose cover that runs out to bare metal at every edge, over 4 cm where it
// slumps off a lee edge and up to 0.45 m where the wind separates over a windward one.
RF_FN float RoofLedgeRelDepth(float px, float pz, float sx, float sz, float wx, float wz)
{
    float span = sx < sz ? sx : sz;
    float reach = 0.3f * span < 0.45f ? 0.3f * span : 0.45f;
    float d[4] = {px, sx - px, pz, sz - pz};
    float facing[4] = {-wx, wx, -wz, wz};   // < 0: the wind comes in over this edge
    float rel = 0.9f;
    for (int i = 0; i < 4; ++i)
        rel *= RfSmooth(0.0f, 0.04f + reach * RfSat(-facing[i]), d[i]);
    return rel;
}

// snow_02's luminance (relative to its mean) with the dark outliers softly floored at 0.85. The scan has cracks and
// twig hollows printed in it (4 % of it under 0.75) that repeat with the tile; the grain above the floor stays.
RF_FN float SnowScanSoftFloor(float lum)
{
    float d = lum - 0.85f;
    return 0.5f * (lum + 0.85f + RfSqrt(d * d + 0.01f));
}

// Relative depth left under cover that catches part of the fall before it lands (0..1: a canopy slab or a balcony 1,
// bare birch crowns about 0.2-0.3). It is not a fifth cause in SnowDepthFromCauses: shelter, exposure, melt and wear
// move snow that has landed, cover stops it landing. The ground bake (street_snow.cpp) and the roof's canopies call it.
RF_FN float SnowDepthUnderCover(float relDepth, float cover)
{
    return relDepth * (1.0f - RfSat(cover));
}

// snow_02's luminance (relative to its mean) with the dark outliers softly floored at 0.85. The scan has cracks and
// twig hollows printed in it (4 % of it under 0.75) that repeat with the tile; the grain above the floor stays.
RF_FN float SnowScanSoftFloor(float lum)
{
    float d = lum - 0.85f;
    return 0.5f * (lum + 0.85f + RfSqrt(d * d + 0.01f));
}

#ifdef __cplusplus
} // namespace sw
#endif
#endif

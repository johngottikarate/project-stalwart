// bark_shared.h - what a tree's surface is, written once and compiled twice: by C++ (src/geometry/scenery_trees.cpp grows
// the stems, tools/treetest.cpp checks them) and by HLSL (shaders/bark.hlsli shades them). Scenery track.
//
// ONE GRAIN RULE. Old bark furrows run along the stem. The bark scan (TEXSET_BARK) was photographed leaning: its
// furrows run BARK_GRAIN_DEG off the image's vertical (structure tensor of the 2k height map, treetest re-measures the
// relief table, albedotest the scan). A turned tile does not wrap round a trunk, whatever its scale. A SHEARED one does:
// the scan repeats along every lattice vector (m, n) of its tile, so the map
//       scan uv = offset + turn * (m, n) + t * k * (up along the scan's grain)          turn 0..1 round the stem, t metres
// repeats exactly after one turn AND keeps the furrows parallel to the axis. The price is a shear of a few degrees
// between (m, n) and the grain's normal: BarkPickLattice takes the vector with the least shear and scale error. There is no
// seam to hide. Everything reads this one map: the geometry's furrow relief (height), the shading normal
// (BarkSurfaceSlope, its transpose), the colour, and where snow catches.
//
// VERTEX CONTRACT, MAT_BARK (none of these fields has another meaning on this material):
//   uv          = (turn * 2 pi * refRadius, t): metres round the stem at the reference radius, metres along it
//   panelPos    = (local radius of the stem (m), fork pocket 0..1: how much a crotch shelters this point)
//   panelSize   = (BARK_* species code, refRadius (m))
//   windowRect  = (m, n, k, depth): the lattice vector, tiles per metre along the stem, metres of stem per tile (depth scale)
//   tangent     = round the stem (+turn), bitangent = along it (+t); normal = the smooth stem without the furrows
// All zero (BARK_STALK) is any other bark in the scene: dead stalks, a wreath, a shrub (facade_life, scenery_life,
// scenery_statue). They get smooth brown young bark.
#ifndef STALWART_BARK_SHARED_H
#define STALWART_BARK_SHARED_H

#include "texset_shared.h"
#include "roof_shared.h"     // SCENE_WIND_TO_X/Z: the scene's one wind; RfSmooth, RfSat

#ifdef __cplusplus
namespace sw {
using float4 = DirectX::XMFLOAT4;
TEX_FN float BarkSin(float x) { return std::sin(x); }
TEX_FN float BarkCos(float x) { return std::cos(x); }
TEX_FN float BarkSqrt(float x) { return std::sqrt(x); }
#else
float BarkSin(float x) { return sin(x); }
float BarkCos(float x) { return cos(x); }
float BarkSqrt(float x) { return sqrt(x); }
#endif

// Species codes (Vertex.panelSize.x). Poplar and pollard share a bark; the pollard's shoots are the poplar's.
#define BARK_STALK    0
#define BARK_BIRCH    1
#define BARK_LINDEN   2
#define BARK_POPLAR   3
#define BARK_POLLARD  4
#define BARK_SPECIES  5

// ---- the scan, measured (albedotest re-measures all of it when the asset cache is there) ---------------------------
#define BARK_GRAIN_DEG   32.5f     // furrows from the image's vertical, leaning toward +u going down
#define BARK_GRAIN_SIN   0.53730f
#define BARK_GRAIN_COS   0.84339f
#define BARK_SCAN_MEAN_R 0.05638f  // linear mean of the diffuse map
#define BARK_SCAN_MEAN_G 0.03775f
#define BARK_SCAN_MEAN_B 0.02467f
#define BARK_SCAN_LUM    0.04077f
#define BARK_SCAN_HMEAN  0.4361f   // mean of the height map (0..1)
#define BARK_SCAN_HEIGHT 0.048f    // metres of relief per unit height at 1 m per tile (height gradient against the normal map)

// ---- albedo (linear), per species: old furrowed bark, smooth limbs, twigs --------------------------------------------
// Furrowed: 0.07-0.20. The dark end is the nadir reflectance factor of furrowed pine and spruce stems (0.07 at the
// lowest wavelength; Juola et al. 2020, Silva Fennica 54(4) 10331); linden sits in the brighter visible group and aspen in
// the darker one (Juola et al. 2022, doi 10.1002/ece3.8718). The upper end stays under birch's lowest value (0.22).
#define BARK_FURROW_LO 0.07f
#define BARK_FURROW_HI 0.20f
#define BARK_SMOOTH_LO 0.08f       // young bark and shoots: my estimate between dark twigs and pale poplar limbs
#define BARK_SMOOTH_HI 0.24f
#define BARK_BIRCH_LO  0.22f       // Juola et al. 2020: birch, all wavelengths
#define BARK_BIRCH_HI  0.55f

TEX_FN float3 BarkFurrowAlbedo(int species)
{
    if (species == BARK_BIRCH)  return float3(0.098f, 0.090f, 0.080f);   // the black foot: cork over old white bark
    if (species == BARK_LINDEN) return float3(0.142f, 0.127f, 0.108f);   // grey-brown
    return float3(0.124f, 0.116f, 0.102f);                               // poplar, pollard: grey
}
// Smooth bark of a limb (thick) or a twig (thin); birch's white stem bark is [material.bark] itself.
TEX_FN float3 BarkSmoothAlbedo(int species, bool twig)
{
    if (species == BARK_BIRCH)   return float3(0.128f, 0.088f, 0.070f);  // young birch shoots are red-brown, not white
    if (species == BARK_LINDEN)  return twig ? float3(0.128f, 0.092f, 0.074f) : float3(0.158f, 0.144f, 0.122f);
    if (species == BARK_POPLAR)  return twig ? float3(0.150f, 0.132f, 0.096f) : float3(0.214f, 0.210f, 0.176f);
    if (species == BARK_POLLARD) return twig ? float3(0.172f, 0.146f, 0.098f) : float3(0.196f, 0.190f, 0.158f);
    return float3(0.128f, 0.100f, 0.074f);                               // dead stalks
}

// ---- the grain rule ------------------------------------------------------------------------------------------------
// Scan uv (v down the image) of a point: turn 0..1 round the stem, t metres along it. lattice = Vertex.windowRect.
TEX_FN float2 BarkScanUv(float turn, float t, float4 lattice, float seed)
{
    const float along = t * lattice.z;
    const uint h = TexHash(TexAsUint(seed) ^ 0xba4c5eedu);   // each tree its own crop of the scan
    return float2(float(h & 0xffffu) * (1.0f / 65536.0f) + turn * lattice.x - along * BARK_GRAIN_SIN,
                  float(h >> 16u) * (1.0f / 65536.0f) + turn * lattice.y - along * BARK_GRAIN_COS);
}

// The slope (dh/dx round the stem, dh/dy along it, negated: normal.xy / normal.z) of the stem's furrows, from a normal
// map sample's slope q = n.xy / n.z in image axes (+u, up). The transpose of the map above, times the depth scale, so
// it is the exact normal of the relief the geometry displaces. radius: local radius of the stem (m).
TEX_FN float2 BarkSurfaceSlope(float2 q, float radius, float4 lattice)
{
    const float around = lattice.w / (6.2831853f * (radius > 0.005f ? radius : 0.005f));
    const float along = lattice.w * lattice.z;
    return float2(around * (lattice.x * q.x - lattice.y * q.y), along * (BARK_GRAIN_COS * q.y - BARK_GRAIN_SIN * q.x));
}

// How far the stem's bark has furrowed, 0 smooth .. 1 old: bark cracks as the stem outgrows it, so it follows the radius.
TEX_FN float BarkFurrowAge(int species, float radius)
{
    if (species == BARK_STALK || species == BARK_BIRCH) return 0.0f;     // birch: BarkBirchFoot
    return RfSmooth(0.010f, species == BARK_LINDEN ? 0.058f : 0.052f, radius);   // half furrowed at 6-7 cm across
}
// Birch: the black, furrowed foot. Its height differs per tree (0.5-1.5 m); it is all foot under a third of that.
TEX_FN float BarkBirchFootHeight(float seed) { return 0.5f + 1.0f * float(TexHash(TexAsUint(seed) ^ 0xb12cu) & 255u) / 255.0f; }
TEX_FN float BarkBirchFoot(float seed, float height, float radius)
{
    const float top = BarkBirchFootHeight(seed);
    return (1.0f - RfSmooth(0.30f * top, 1.15f * top, height)) * RfSmooth(0.04f, 0.09f, radius);
}
// ---- snow from its causes --------------------------------------------------------------------------------------------
// Smooth 3D value noise 0..1 on an integer hash, so the geometry (which thickens the snow) and the shader (which
// colours it) agree on where a patch is.
TEX_FN float BarkLattice3(int x, int y, int z)
{
    return float(TexHash(uint(x) * 0x9E3779B1u ^ TexHash(uint(y) * 0x85EBCA77u ^ TexHash(uint(z) * 0xC2B2AE3Du))) >> 8u) * (1.0f / 16777216.0f);
}
TEX_FN float BarkMix(float a, float b, float t) { return a + (b - a) * t; }
TEX_FN float BarkNoise(float x, float y, float z)
{
    const float fx = TexFloor(x), fy = TexFloor(y), fz = TexFloor(z);
    const int ix = int(fx), iy = int(fy), iz = int(fz);
    const float ux = RfSmooth(0.0f, 1.0f, x - fx), uy = RfSmooth(0.0f, 1.0f, y - fy), uz = RfSmooth(0.0f, 1.0f, z - fz);
    const float a = BarkMix(BarkMix(BarkLattice3(ix, iy, iz), BarkLattice3(ix + 1, iy, iz), ux),
                            BarkMix(BarkLattice3(ix, iy + 1, iz), BarkLattice3(ix + 1, iy + 1, iz), ux), uy);
    const float b = BarkMix(BarkMix(BarkLattice3(ix, iy, iz + 1), BarkLattice3(ix + 1, iy, iz + 1), ux),
                            BarkMix(BarkLattice3(ix, iy + 1, iz + 1), BarkLattice3(ix + 1, iy + 1, iz + 1), ux), uy);
    return BarkMix(a, b, uz);
}

// Birch's foot does not end at one height: tongues of it, a hand wide, run up the stem. p: world position.
TEX_FN float BarkFurrowMask(int species, float seed, float height, float radius, float3 p)
{
    if (species != BARK_BIRCH) return BarkFurrowAge(species, radius);
    const float tongue = BarkNoise(p.x * 11.0f, p.y * 1.6f + 31.0f, p.z * 11.0f) - 0.5f;
    return BarkBirchFoot(seed, height + 0.9f * BarkBirchFootHeight(seed) * tongue, radius);
}

// CAP: snow lying on the upper side of a limb (it slides off where the bark is steeper than about 50 degrees) and in the
// pocket of a fork. 0..1. n: smooth normal, p: world position, amount: [weather] snow (g.snowAmount). Not on root tips: the wet
// ground melts it there first, and the ground's own snow runs up against the foot.
TEX_FN float BarkSnowCap(float3 n, float pocket, float radius, float height, float3 p, float amount)
{
    const float lie = RfSmooth(0.45f, 0.85f, n.y) * RfSmooth(0.004f, 0.022f, radius) * RfSmooth(0.05f, 0.28f, height);
    const float fork = RfSat(pocket) * RfSmooth(0.02f, 0.35f, n.y);
    const float cause = lie > fork ? lie : fork;
    if (cause <= 0.0f || amount <= 0.0f) return 0.0f;
    const float bare = 1.0f - 1.1f * RfSat(amount);
    const float uneven = BarkNoise(p.x * 5.0f, p.y * 2.2f, p.z * 5.0f) - 0.5f;
    return RfSat(cause * 3.0f) * RfSmooth(bare - 0.24f, bare + 0.24f, cause + 0.45f * uneven);
}
// How open to the wind a tree stands, 0.12..1: most take the full dusting, about one in six is sheltered and nearly bare.
TEX_FN float BarkSnowExposure(float seed)
{
    const float h = float(TexHash(TexAsUint(seed) ^ 0x5e17e5u) & 1023u) / 1023.0f;
    return h < 0.17f ? 0.12f : 0.62f + 0.38f * h;
}
// BAND: wind-driven wet snow stuck to the side of a standing stem that faces the wind (SCENE_WIND_TO). A dusting: 1 within 25
// degrees of the wind, 0 from 50 degrees on (its edges wander a little), and it breaks off along the stem: under half the length
// above 2 m, more below, most in the lowest 40 cm where drifting snow travels. It is a fill level, not a cover: BarkSnowFill
// raises it against the bark's own height, so even in the middle the ridges stay bare and toward the edges only furrows hold snow.
TEX_FN float BarkSnowBand(float3 n, float radius, float height, float3 p, float seed, float amount)
{
    if (amount <= 0.0f) return 0.0f;
    const float across = BarkSqrt(n.x * n.x + n.z * n.z);
    if (across < 0.2f) return 0.0f;
    const float facing = -(n.x * SCENE_WIND_TO_X + n.z * SCENE_WIND_TO_Z) / across;
    const float wander = 0.10f * (BarkNoise(p.x * 2.0f + 5.0f, p.y * 3.1f, p.z * 2.0f) - 0.5f);
    const float side = RfSmooth(0.643f, 0.906f, facing + wander);
    if (side <= 0.0f) return 0.0f;
    const float gap = 0.53f - 0.20f * (1.0f - RfSmooth(1.2f, 2.2f, height)) - 0.25f * (1.0f - RfSmooth(0.15f, 0.55f, height));
    const float along = 0.75f * BarkNoise(37.0f * seed, height * 1.7f, 3.0f) + 0.25f * BarkNoise(37.0f * seed, height * 6.0f, 9.0f);
    return side * RfSmooth(gap - 0.05f, gap + 0.09f, along) * BarkSnowExposure(seed) * RfSmooth(0.45f, 0.75f, across) *
           RfSmooth(0.030f, 0.080f, radius) * RfSat(4.0f * amount);
}
// Cover 0..1 of the band where the bark stands h (0..1, scan height units) high.
TEX_FN float BarkSnowFill(float band, float h)
{
    const float level = 0.13f + 0.33f * band;    // the scan's height: 2 % lies under 0.20, its mean is 0.44, 98 % under 0.77
    return RfSat(band * 6.0f) * RfSmooth(-0.06f, 0.06f, level - h);
}
// Thickness (m) of the snow the geometry adds: a cushion on limbs and in forks. The band is a dusting and has none.
TEX_FN float BarkSnowDepth(float3 n, float pocket, float radius, float height, float3 p, float amount)
{
    const float d = BarkSnowCap(n, pocket, radius, height, p, amount) * (0.018f + 0.016f * RfSat(pocket));
    return d < 0.35f * radius ? d : 0.35f * radius;
}

#ifdef __cplusplus
// ---- geometry side only ---------------------------------------------------------------------------------------------
// The lattice for a stem of circumference C (m): the tile vector whose shear and scale error are smallest. Returns
// Vertex.windowRect. depth (metres of stem per tile) is C / |(m, n)|, and k = 1 / depth keeps the scan isotropic.
inline float4 BarkPickLattice(float circumference, float* shearDeg = nullptr)
{
    static constexpr int kV[][2] = {{1, -1}, {2, -1}, {3, -2}, {3, -1}, {4, -3}};
    float best = 1e30f;
    float4 out{1, -1, 1, 1};
    for (const auto& v : kV)
    {
        const float len = std::sqrt(float(v[0] * v[0] + v[1] * v[1]));
        const float shear = std::atan2(float(-v[1]), float(v[0])) - BARK_GRAIN_DEG * 0.0174532925f;
        const float depth = circumference / len;
        const float cost = std::fabs(std::log(depth)) + 1.5f * std::fabs(shear);
        if (cost < best)
        {
            best = cost;
            const float d = depth < 0.02f ? 0.02f : depth;
            out = {float(v[0]), float(v[1]), 1.0f / d, d};
            if (shearDeg) *shearDeg = shear * 57.2957795f;
        }
    }
    return out;
}

// Sides a ring needs so its polygon stays within a pixel of the circle. The polygon has the circle's mean width, so it is
// off by half the chord's sagitta r (1 - cos(pi / n)), outward at the corners and inward between them. Against one pixel
// (900 lines, 60 degrees: 1.28 mm per metre) at the closest a walker's eye gets: 2 m, or the height above it.
inline float BarkSagittaLimit(float height)
{
    const float up = height - 1.7f;
    return 0.00128f * (up > 2.0f ? up : 2.0f);
}
inline int BarkSides(float radius, float height)
{
    const float c = 1.0f - 2.0f * BarkSagittaLimit(height) / (radius > 1e-4f ? radius : 1e-4f);
    if (c <= 0.5f) return 3;                                 // pi / 3
    const int n = static_cast<int>(std::ceil(3.14159265f / std::acos(c)));
    return n < 3 ? 3 : n;
}
} // namespace sw
#endif
#endif

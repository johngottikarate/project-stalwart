// texset_shared.h - scanned texture sets: descriptor slots, maps, per-object scan variation and the height blend.
// Written once and compiled twice: by HLSL (shaders/texsets.hlsli, every material that samples a scan) and by C++ (the
// engine's loader and descriptor setup, tools/texsettest.cpp). Coordinator-owned contract (2026-12-18, Milestone 2:
// "everything to the asphalt's standard"). Design note: docs/design/texsets.md.
//
// The pieces:
//   - Slots: set s, map k lives at descriptor slot TexSetSlot(s, k) = SLOT_TEXSET_BASE + 4 s + k, for s < TEXSET_MAX.
//     Maps: albedo (sRGB), normal (OpenGL: +green = +bitangent), arm (ambient occlusion, roughness, metal) and height
//     (BC4_UNORM, 0.5 = the scan's mean plane where the scan ships no height). A set the engine did not load keeps the
//     null SRV every slot starts with, so an out-of-range set reads 0 instead of another set's texels.
//   - ScanUv: per-object variation of a scan from the seed every vertex already carries (Vertex.seed). Eight
//     orientations (four quarter turns, each optionally mirrored) and an offset, so neighbouring panels, cars and snow
//     banks do not show the same crop. ScanNormal turns a normal-map sample by the matching tangent-frame transform.
//   - HeightBlend: the weight of layer B over layer A from their scanned heights and a painted or procedural mask,
//     exact at mask 0 and 1, so snow fills the scan's hollows first and the panel's ridges show last.
#ifndef STALWART_TEXSET_SHARED_H
#define STALWART_TEXSET_SHARED_H

// ---- descriptor slots -----------------------------------------------------------------------------------------------
// Slots 8..19 held the first four sets (3 maps each) until 2026-12-18. 8..18 are reserved and unused now: nothing reads
// them and they keep the null SRV, so a stale shader that still indexes them reads 0 rather than a wrong texture.
#define SLOT_TEXSET_LEGACY_BEGIN 8u   // reserved, unused (was SLOT_TEXSET_BASE)
#define SLOT_TEXSET_LEGACY_END   19u  // exclusive (19 is SLOT_AA_GLOW)
#define SLOT_TEXSET_BASE   32u   // set s, map k: SLOT_TEXSET_BASE + TEXSET_MAPS * s + k (TexSetSlot)
#define TEXSET_MAX         32u   // the most sets [textures] may list (set0 .. set31)
#define TEXSET_MAPS        4u
#define TEXMAP_ALBEDO      0u    // BC7_UNORM_SRGB (R8G8B8A8_UNORM_SRGB where BC7 misses 38.5 dB), from <set>_diff_2k.png
#define TEXSET_STEREOGRAPHIC_NORMALS 1 // paired BC5 encoder and shader projection
#define TEXMAP_NORMAL      1u    // BC5_UNORM stereographic normal, from <set>_nor_gl_2k.png
#define TEXMAP_ARM         2u    // BC7_UNORM (R8G8B8A8_UNORM where roughness misses 40 dB), from <set>_arm_2k.png: r ambient occlusion, g roughness, b metal
#define TEXMAP_HEIGHT      3u    // BC4_UNORM from <set>_disp_2k.png; R16 flat 0.5 placeholder if absent
#define SLOT_TEXSET_END    (SLOT_TEXSET_BASE + TEXSET_MAPS * TEXSET_MAX)   // 160: shader_shared.h SLOT_COUNT

// Set ids: the [textures] setN keys in data/scene.cfg, in order. MaterialGPU.texSet holds one of these or -1.
#define TEXSET_PRECAST     0   // precast_concrete_wall    1.59 m tile
#define TEXSET_CONCRETE    1   // concrete_wall_008        2.71 m tile
#define TEXSET_RUST        2   // rusty_metal_02           1.00 m tile
#define TEXSET_ASPHALT     3   // asphalt_02               3.00 m tile
// Milestone 2 sets (2026-12-18), each with a height map. Required at load since 2026-12-19 (TEXSET_COUNT): the cars'
// paint reads set 10 and their road spray set 6, and a missing set would read the null SRV's 0, i.e. black paint.
#define TEXSET_SNOW_02     4   // snow_02: fresh, wind-rippled snow
#define TEXSET_SNOW_03     5   // snow_03: trodden, older snow
#define TEXSET_ASPHALT_SNOW 6  // asphalt_snow: packed snow over asphalt, the road's edge and the yard in winter
#define TEXSET_CONCRETE_PANELS 7 // concrete_panels: cast panels with joints
#define TEXSET_PRECONCRETE 8   // preconcrete_wall_001: precast wall panel, formwork marks
#define TEXSET_CONCRETE_006 9  // concrete_wall_006: stained, weathered cast concrete
#define TEXSET_RUSTY_PAINT 10  // rusty_painted_metal: chipped paint over rust (car bodies, bins, gates)
#define TEXSET_SHUTTER     11  // painted_metal_shutter: ribbed painted steel (garages, kiosks)
#define TEXSET_METAL_PLATE 12  // metal_plate: worn steel plate (manholes, steps, bumpers)
#define TEXSET_CORRUGATED  13  // rusty_corrugated_iron: rusted corrugated sheet (sheds, fences)
// Building-part sets (2026-12-19), from review/qa/building_inventory.md. Required at load like the others.
#define TEXSET_PAINTED_WOOD 14  // wood_peeling_paint_weathered: flaking enamel over softwood (frames, sashes, doors)
#define TEXSET_PVC         15  // weathered_pvc_tank: off-white moulded PVC (replacement windows, casings)
#define TEXSET_PLYWOOD     16  // plywood: raw plywood (boarded panes)
#define TEXSET_BITUMEN     17  // tarred_gravel: bitumen roofing with gravel (roofs, canopy tops)
#define TEXSET_WORN_FLOOR  18  // concrete_floor_worn_001: walked-on concrete (treads, landings, loggias)
#define TEXSET_DIRT        19  // dirt: loose soil (flower boxes, bare ground)
#define TEXSET_CLOTH       20  // cotton_jersey: cotton knit (laundry, curtains)
#define TEXSET_GLASS_GRIME 21  // SurfaceImperfections008: glass dust and smears; the mask is the height map (TexSetHeight)
#define TEXSET_BARK        22  // bark_willow: furrowed old bark, 1.00 m tile. Its grain leans about 35 degrees: turn it upright
#define TEXSET_COUNT       23  // the sets every build ships with: [textures] set0..set22 are all required at load

// ScanUvFrame flags: which variations a surface may take.
#define SCAN_ROTATE  1u   // quarter turns. Leave off for scans with a direction (rain streaks, formwork boards).
#define SCAN_MIRROR  2u   // mirror u. Keeps "down" down, so gravity-streaked wall scans may still use it.
#define SCAN_OFFSET  4u   // a random crop offset
#define SCAN_ALL     7u
#define SCAN_UPRIGHT 6u   // mirror + offset: walls

#ifdef __cplusplus
#include <DirectXMath.h>
#include <cmath>
#include <cstdint>
#include <cstring>
namespace sw {
using float2 = DirectX::XMFLOAT2;   // the same aliases as shader_shared.h (a repeated alias of one type is allowed)
using float3 = DirectX::XMFLOAT3;
using uint = uint32_t;
#define TEX_FN inline
#define TEX_CFN constexpr inline
TEX_FN uint TexAsUint(float f) { uint u; std::memcpy(&u, &f, sizeof u); return u; }
TEX_FN float TexFloor(float x) { return std::floor(x); }
#else
#define TEX_FN
#define TEX_CFN
uint TexAsUint(float f) { return asuint(f); }
float TexFloor(float x) { return floor(x); }
#endif

TEX_CFN uint TexSetSlot(uint set, uint map) { return SLOT_TEXSET_BASE + TEXSET_MAPS * set + map; }

// ---- per-object scan variation --------------------------------------------------------------------------------------
// The variation is an integer hash of the seed's bits, so the CPU test and the GPU agree exactly; seeds that differ in
// any bit give unrelated orientations. Salt separates the orientation from the two offset axes.
TEX_CFN uint TexHash(uint x)
{   // lowbias32 (Chris Wellons' hash prospector): full avalanche, no multiplications that DXC could reorder
    x ^= x >> 16u; x *= 0x7feb352du;
    x ^= x >> 15u; x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

// One orientation of a scan: uv' = M uv + offset, M = [[m00, m01], [m10, m11]] in texture uv (v down the image).
struct ScanFrame
{
    float m00; float m01; float m10; float m11;
    float ox;  float oy;
    uint  orientation;   // 0..7: bits 0-1 the quarter turn, bit 2 mirror u first
    uint  pad;
};

// The frame of orientation o (0..7) with offset (ox, oy).
TEX_FN ScanFrame ScanFrameOf(uint o, float ox, float oy)
{
    // quarter turn k: cos, sin in {0, 1, -1}
    uint k = o & 3u;
    float c = k == 0u ? 1.0f : (k == 2u ? -1.0f : 0.0f);
    float s = k == 1u ? 1.0f : (k == 3u ? -1.0f : 0.0f);
    float f = (o & 4u) != 0u ? -1.0f : 1.0f;   // mirror u before the turn: M = R * diag(f, 1)
    ScanFrame r;
    r.m00 = c * f; r.m01 = -s;
    r.m10 = s * f; r.m11 = c;
    r.ox = ox; r.oy = oy;
    r.orientation = o;
    r.pad = 0u;
    return r;
}

// The frame a surface with this seed gets. flags: SCAN_* (SCAN_ALL for snow and ground, SCAN_UPRIGHT for walls).
TEX_FN ScanFrame ScanUvFrame(float seed, uint flags)
{
    uint h = TexHash(TexAsUint(seed) ^ 0x5ca1ab1eu);
    uint o = 0u;
    if ((flags & SCAN_ROTATE) != 0u) o |= h >> 30u;              // top two bits: the quarter turn
    if ((flags & SCAN_MIRROR) != 0u) o |= ((h >> 29u) & 1u) << 2u; // the next bit: the mirror
    float ox = 0.0f, oy = 0.0f;
    if ((flags & SCAN_OFFSET) != 0u)
    {
        uint g = TexHash(h ^ 0x0ff5e7u);
        ox = float(g & 0xffffu) * (1.0f / 65536.0f);
        oy = float(g >> 16u) * (1.0f / 65536.0f);
    }
    return ScanFrameOf(o, ox, oy);
}

TEX_FN float2 ScanApply(ScanFrame f, float2 uv)
{
    return float2(f.m00 * uv.x + f.m01 * uv.y + f.ox, f.m10 * uv.x + f.m11 * uv.y + f.oy);
}

// The tangent-space normal of a sample taken at ScanApply(f, uv), returned in the surface's own frame (x along the
// tangent, y along the bitangent, as scene.hlsl builds it). The normal map's xy lives in image axes (+u, -v), i.e.
// e = S uv with S = diag(1, -1); there the uv map is Me = S M S, and a height field's gradient pulls back through the
// transpose: n_surface.xy = Me^T n_map.xy. Me is orthogonal, so length and z are unchanged.
TEX_FN float3 ScanNormal(ScanFrame f, float3 n)
{
    return float3(f.m00 * n.x - f.m10 * n.y, -f.m01 * n.x + f.m11 * n.y, n.z);
}

// The common call: every variation on.
TEX_FN float2 ScanUv(float2 uv, float seed) { return ScanApply(ScanUvFrame(seed, SCAN_ALL), uv); }

// ---- height blend ---------------------------------------------------------------------------------------------------
// Weight of layer B over layer A (0: all A, 1: all B). hA, hB: the layers' heights 0..1 (the scans' height maps);
// mask: how much B is wanted here (0..1, e.g. snow cover); contrast: sharpness of the edge, >= 0.5 (8: crisp).
// The height difference decides where the mask is undecided and fades out toward mask 0 and 1, so the limits are exact
// (mask 0 gives 0 and mask 1 gives 1 for any heights), the weight never falls as the mask rises (|hB - hA| <= 1), and
// swapping the layers mirrors it: HeightBlend(hA, hB, m, c) = 1 - HeightBlend(hB, hA, 1 - m, c).
TEX_FN float TexSat(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
TEX_FN float HeightBlend(float hA, float hB, float mask, float contrast)
{
    float m = TexSat(mask);
    float c = contrast < 0.5f ? 0.5f : contrast;
    float d = (2.0f * m - 1.0f) + 2.0f * (m < 1.0f - m ? m : 1.0f - m) * (TexSat(hB) - TexSat(hA));
    return TexSat(0.5f + c * d);
}

#ifdef __cplusplus
static_assert(TexSetSlot(0, 0) == SLOT_TEXSET_BASE, "set 0 starts at the base");
static_assert(TexSetSlot(TEXSET_MAX - 1, TEXSET_MAPS - 1) + 1 == SLOT_TEXSET_END, "the last map ends the range");
static_assert(SLOT_TEXSET_BASE >= SLOT_TEXSET_LEGACY_END, "the texture sets sit above the reserved legacy slots");
static_assert(TEXSET_ASPHALT < TEXSET_COUNT && TEXSET_CORRUGATED < TEXSET_MAX, "set ids inside the table");
static_assert(TEXSET_BARK + 1 == TEXSET_COUNT && TEXSET_COUNT <= TEXSET_MAX, "the bark set ends the required list");
} // namespace sw
#endif

#endif

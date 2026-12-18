// ppr_shared.h - mirrored puddles (pixel-projected reflections, docs/design/puddles-ppr.md), written once and compiled
// twice: by HLSL (shaders/reflect_plane.hlsl ProjectCS / ResolveCS, the water tag in scene.hlsl) and by C++ (the
// engine's grid setup, tools/pprtest.cpp). Pure functions of their arguments only, so the projection, the resolve and
// the CPU test cannot disagree about a key, a representative pixel or a tag. Coordinator-owned contract (2026-12-18).
//
// The pieces:
//   - HDR alpha tags: what the opaque pass writes into SceneHDR.a for the resolve (1 neutral, -1 emitter,
//     2 + weight water receiver). The transparent pass runs after the resolve and never reads destination alpha.
//   - The winner key: an 11-bit reflected-depth rank over a 21-bit row-major half-resolution block index. The
//     projection stores it with InterlockedMin, so the nearest mirrored source wins and a lower block index breaks a
//     tie. 0xffffffff (PPR_KEY_EMPTY) is the cleared value and can never be produced (rank 2047 is reserved).
//   - The 2x2 representative rule: the projection visits one pixel per 2x2 source footprint, chosen from depth
//     alone, so the resolve recovers the same full-resolution pixel from the immutable depth of the stored block.
//   - Plane geometry: the horizontal mirror y -> 2h - y, the finite-disc test and the receiver test.
#ifndef STALWART_PPR_SHARED_H
#define STALWART_PPR_SHARED_H

#ifdef __cplusplus
#include "shader_shared.h"
#include <cmath>
namespace sw {
#define PPR_CFN constexpr inline   // integer and plain float arithmetic: also usable in static_assert
#define PPR_FN inline
inline float PprLog2(float x) { return std::log2(x); }
#else
#define PPR_CFN
#define PPR_FN
float PprLog2(float x) { return log2(x); }
#endif

// ---- HDR alpha tags (SceneHDR.a, written by the opaque pass only while the frame's PprFrame is enabled) -----------
#define PPR_TAG_NEUTRAL   1.0f    // every other opaque pixel and the sky: what they already write today
#define PPR_TAG_EMITTER  (-1.0f)  // a lit bulb or lens (the EmitterRadiance pixels): never a reflection source
#define PPR_TAG_RECEIVER  2.0f    // the active standing water writes PPR_TAG_RECEIVER + weight, weight in [0, 1]
// FP16 stores 2 + w in steps of 2^-9, so the weight has 512 levels. A weight that rounds to 0 still marks a receiver.

PPR_CFN float PprSaturate(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
PPR_CFN float PprEncodeReceiver(float weight) { return PPR_TAG_RECEIVER + PprSaturate(weight); }
// Decision thresholds sit halfway between the codes, so blending or rounding near a code cannot change its class.
PPR_CFN bool  PprTagIsReceiver(float a) { return a >= 1.5f; }
PPR_CFN bool  PprTagIsEmitter(float a) { return a < 0.0f; }
PPR_CFN float PprReceiverWeight(float a) { return PprTagIsReceiver(a) ? PprSaturate(a - PPR_TAG_RECEIVER) : 0.0f; }

// ---- winner map grid -------------------------------------------------------------------------------------------
#define PPR_SCALE        2u          // map texel = 2x2 full-resolution pixels (the only scale the 2x2 rule supports)
#define PPR_RANK_BITS    11u
#define PPR_BLOCK_BITS   21u
#define PPR_MAX_BLOCKS   2097152u    // 2^21: the most map texels a frame may have (3840x2160 needs 2,073,600)
#define PPR_BLOCK_MASK   0x1fffffu
#define PPR_RANK_RESERVED 2047u      // never stored, so no valid key equals PPR_KEY_EMPTY
#define PPR_RANK_MAX     2046u       // farthest usable rank
#define PPR_KEY_EMPTY    0xffffffffu // the map's clear value: no source
#define PPR_GROUP_X      8u          // compute thread-group size of ProjectCS and ResolveCS
#define PPR_GROUP_Y      8u

// Map size along one axis: ceiling division, so an odd frame size keeps its last row and column.
PPR_CFN uint PprGridDim(uint fullDim, uint scale) { return scale == 0u ? 0u : (fullDim + scale - 1u) / scale; }
// True when a frame of w x h pixels fits the key. Otherwise the engine leaves the feature off (sky + analytic path).
PPR_CFN bool PprGridSupported(uint w, uint h, uint scale)
{
    return scale == PPR_SCALE && PprGridDim(w, scale) > 0u && PprGridDim(h, scale) > 0u &&
           PprGridDim(w, scale) <= PPR_MAX_BLOCKS / PprGridDim(h, scale);
}
PPR_CFN uint PprBlockIndex(uint bx, uint by, uint gridW) { return by * gridW + bx; }   // row-major
PPR_CFN uint PprBlockX(uint block, uint gridW) { return block % gridW; }
PPR_CFN uint PprBlockY(uint block, uint gridW) { return block / gridW; }

// ---- the winner key ---------------------------------------------------------------------------------------------
// rank above PPR_RANK_MAX saturates to it (the farthest bucket). A block index that does not fit returns
// PPR_KEY_EMPTY, which InterlockedMin ignores: a coordinate is never truncated into another block.
PPR_CFN uint PprPackKey(uint rank, uint block)
{
    return block >= PPR_MAX_BLOCKS ? PPR_KEY_EMPTY : ((rank > PPR_RANK_MAX ? PPR_RANK_MAX : rank) << PPR_BLOCK_BITS) | block;
}
PPR_CFN bool PprKeyValid(uint key) { return key != PPR_KEY_EMPTY; }
PPR_CFN uint PprKeyRank(uint key) { return key >> PPR_BLOCK_BITS; }
PPR_CFN uint PprKeyBlock(uint key) { return key & PPR_BLOCK_MASK; }

// Reflected depth rank: monotonic in the mirrored point's view depth (its clip w; DirectXMath LH perspective puts the
// view z there), logarithmic between PPR_RANK_NEAR_M and PPR_RANK_FAR_M. 10 octaves over 2047 ranks: one rank is a
// 0.34 % step in distance (1.7 cm at 5 m, the porch from the approach). Nearer than the near bound is rank 0, farther
// than the far bound PPR_RANK_MAX. The caller has already rejected nonpositive or non-finite w.
#define PPR_RANK_NEAR_M  0.25f
#define PPR_RANK_FAR_M   256.0f
#define PPR_RANK_OCTAVES 10.0f       // log2(PPR_RANK_FAR_M / PPR_RANK_NEAR_M)
PPR_FN uint PprDepthRank(float viewDepth)
{
    if (!(viewDepth > PPR_RANK_NEAR_M)) return 0u;
    float r = PprLog2(viewDepth / PPR_RANK_NEAR_M) * ((float)(PPR_RANK_MAX + 1u) / PPR_RANK_OCTAVES);
    return r >= (float)PPR_RANK_MAX ? PPR_RANK_MAX : (uint)r;
}
// View depth from a standard-Z depth-buffer value (0 near, 1 far) of a perspective projection with these planes.
PPR_CFN float PprViewDepthFromDeviceZ(float deviceZ, float nearZ, float farZ)
{
    return nearZ * farZ / (farZ - deviceZ * (farZ - nearZ));
}

// ---- the 2x2 representative rule ---------------------------------------------------------------------------------
// Footprint order: 0 = (2bx, 2by), 1 = (2bx + 1, 2by), 2 = (2bx, 2by + 1), 3 = (2bx + 1, 2by + 1).
#define PPR_NO_REPRESENTATIVE 4u
PPR_CFN uint PprRepDX(uint i) { return i & 1u; }
PPR_CFN uint PprRepDY(uint i) { return i >> 1u; }
// Footprint pixels that lie inside a w x h frame (odd sizes cut the last column or row of blocks).
PPR_CFN uint PprFootprintMask(uint bx, uint by, uint w, uint h)
{
    uint x0 = bx * 2u, y0 = by * 2u;
    uint m = 0u;
    if (x0 < w && y0 < h) m |= 1u;
    if (x0 + 1u < w && y0 < h) m |= 2u;
    if (x0 < w && y0 + 1u < h) m |= 4u;
    if (x0 + 1u < w && y0 + 1u < h) m |= 8u;
    return m;
}
// A pixel can be a reflection source from its depth alone: not sky (device z 1) and above the water plane by bias.
// The water itself lies on the plane, so this also excludes every receiver. Emitters are excluded after the pick by
// their tag; the pick never looks at colour or alpha, so the resolve can repeat it from the immutable depth.
#define PPR_SOURCE_BIAS_M 0.03f
PPR_CFN bool PprSourceValid(float deviceZ, float worldY, float planeY, float bias)
{
    return deviceZ < 1.0f && worldY > planeY + bias;
}
// The representative of a footprint: the valid pixel with the smallest device depth (nearest), the lowest footprint
// index on a tie. validMask bit i = pixel i passed PprSourceValid and PprFootprintMask. PPR_NO_REPRESENTATIVE if none.
PPR_CFN uint PprPickRepresentative(float z0, float z1, float z2, float z3, uint validMask)
{
    uint best = PPR_NO_REPRESENTATIVE;
    float bz = 2.0f;
    if ((validMask & 1u) != 0u) { best = 0u; bz = z0; }
    if ((validMask & 2u) != 0u && (best == PPR_NO_REPRESENTATIVE || z1 < bz)) { best = 1u; bz = z1; }
    if ((validMask & 4u) != 0u && (best == PPR_NO_REPRESENTATIVE || z2 < bz)) { best = 2u; bz = z2; }
    if ((validMask & 8u) != 0u && (best == PPR_NO_REPRESENTATIVE || z3 < bz)) { best = 3u; }
    return best;
}

// ---- plane geometry ----------------------------------------------------------------------------------------------
// Mirror through the horizontal plane y = planeY (x and z unchanged). An involution up to float rounding.
PPR_CFN float PprReflectY(float y, float planeY) { return 2.0f * planeY - y; }
// Does the segment from the camera (above the plane) to the mirrored point (below it) cross the plane inside the disc?
// A mirrored point whose sightline meets the water outside the finite disc can never appear in it.
PPR_CFN bool PprSegmentHitsDisc(float camX, float camY, float camZ, float px, float py, float pz,
                                float discX, float planeY, float discZ, float radius)
{
    if (!(camY > planeY) || !(py < planeY)) return false;
    float t = (camY - planeY) / (camY - py);
    float hx = camX + t * (px - camX) - discX;
    float hz = camZ + t * (pz - camZ) - discZ;
    return hx * hx + hz * hz <= radius * radius;
}
// Is a reconstructed world point a receiver of this disc: on its plane within tol and inside its radius?
// The disc data, not a material convention, decides where reflection may appear.
PPR_CFN bool PprOnDisc(float x, float y, float z, float discX, float planeY, float discZ, float radius, float tol)
{
    float dy = y - planeY, dx = x - discX, dz = z - discZ;
    return dy <= tol && -dy <= tol && dx * dx + dz * dz <= radius * radius;
}
// Confidence fade over the last PPR_EDGE_FADE of source UV on each side (0 at the image edge, 1 inside).
#define PPR_EDGE_FADE 0.05f
PPR_CFN float PprEdgeFade(float u, float v)
{
    float e = u < 1.0f - u ? u : 1.0f - u;
    float f = v < 1.0f - v ? v : 1.0f - v;
    return PprSaturate((e < f ? e : f) / PPR_EDGE_FADE);
}

#ifdef __cplusplus
// Compile-time checks of the integer contract (tools/pprtest.cpp tests the rest against a scalar reference).
static_assert(PPR_RANK_BITS + PPR_BLOCK_BITS == 32u, "the key is one uint");
static_assert(PPR_MAX_BLOCKS == (1u << PPR_BLOCK_BITS) && PPR_BLOCK_MASK == PPR_MAX_BLOCKS - 1u, "block field");
static_assert(PPR_RANK_RESERVED == (1u << PPR_RANK_BITS) - 1u && PPR_RANK_MAX + 1u == PPR_RANK_RESERVED, "rank field");
static_assert(PprPackKey(PPR_RANK_MAX, PPR_MAX_BLOCKS - 1u) == 0xffdfffffu, "largest key stays below the sentinel");
static_assert(PprPackKey(0u, PPR_MAX_BLOCKS) == PPR_KEY_EMPTY, "an out-of-range block is rejected, not truncated");
static_assert(PprPackKey(PPR_RANK_RESERVED, 5u) == PprPackKey(PPR_RANK_MAX, 5u), "the reserved rank is never stored");
static_assert(PprGridDim(3840u, PPR_SCALE) == 1920u && PprGridDim(2160u, PPR_SCALE) == 1080u, "4K grid");
static_assert(PprGridDim(1601u, PPR_SCALE) == 801u, "odd sizes round up");
static_assert(PprGridSupported(3840u, 2160u, PPR_SCALE) && PprGridSupported(1600u, 900u, PPR_SCALE), "review sizes");
static_assert(!PprGridSupported(4096u, 2160u, PPR_SCALE) && !PprGridSupported(1600u, 900u, 4u), "outside the key");
static_assert(PprKeyBlock(PprPackKey(1234u, PprBlockIndex(1919u, 1079u, 1920u))) == 2073599u, "4K corner block");
static_assert(PprKeyRank(PprPackKey(1234u, 2073599u)) == 1234u, "rank round trip");
static_assert(PprPackKey(7u, 900u) < PprPackKey(8u, 0u) && PprPackKey(7u, 3u) < PprPackKey(7u, 4u), "key order");
static_assert(PprPickRepresentative(0.5f, 0.5f, 0.5f, 0.5f, 15u) == 0u, "ties go to the lowest footprint index");
static_assert(PprPickRepresentative(0.5f, 0.4f, 0.4f, 0.6f, 15u) == 1u, "nearest valid pixel");
static_assert(PprPickRepresentative(0.1f, 0.4f, 0.3f, 0.6f, 14u) == 2u, "invalid pixels never win");
static_assert(PprPickRepresentative(0.1f, 0.1f, 0.1f, 0.1f, 0u) == PPR_NO_REPRESENTATIVE, "no valid pixel");
static_assert(PprFootprintMask(800u, 449u, 1601u, 899u) == 1u, "odd width and height keep only the corner pixel");
static_assert(PprTagIsReceiver(PprEncodeReceiver(0.0f)) && PprReceiverWeight(PPR_TAG_NEUTRAL) == 0.0f, "tags");
static_assert(!PprTagIsReceiver(PPR_TAG_NEUTRAL) && PprTagIsEmitter(PPR_TAG_EMITTER) && !PprTagIsEmitter(0.5f), "tags");
static_assert(PprReflectY(PprReflectY(1.25f, 0.5f), 0.5f) == 1.25f, "mirror involution (exact for this value)");
} // namespace sw
#endif

#endif

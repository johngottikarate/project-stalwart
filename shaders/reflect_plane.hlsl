// reflect_plane.hlsl - mirrored puddles: pixel-projected reflection in one horizontal water disc
// (docs/design/puddles-ppr.md, "Passes" 2 and 3; Cichocki, SIGGRAPH 2017). Two compute entry points at cs_6_6, built
// by CMakeLists.txt to build*/shaders/reflect_plane.ProjectCS.cso and reflect_plane.ResolveCS.cso. They bind through
// the existing root signature (b0 FrameConstants, b1 DrawConstants) and ResourceDescriptorHeap: SLOT_SCENE_DEPTH,
// SLOT_SCENE_HDR (projection), SLOT_SCENE_HDR_UAV (resolve), SLOT_PPR_INDEX_UAV / _SRV. Every key, tag, rank and the
// 2x2 representative rule come from ppr_shared.h; the sky the water already shows comes from StillWaterSky
// (weathering.hlsli), the same function the opaque pass used, so a swap adds no energy and a miss changes nothing.
// The renderer dispatches only while g.ppr.pprGrid.w = 1 (renderer.cpp RecordPpr).
#include "common.hlsli"
#include "weathering.hlsli"   // StillWaterSky; includes ppr_shared.h

// Hole repair in the resolve (design, pass 3): an empty map cell takes a key from its 3x3 neighbours. When the
// neighbours' reflected depths are close (within PPR_FILL_RANK_GAP ranks, 0.34 % each: about 7 % of the distance)
// the nearest wins as in the projection; across a larger gap (a pole in front of a wall) the farther one wins, so a
// hole never thickens a thin foreground object. A repaired pixel counts with PPR_FILL_CONFIDENCE.
#define PPR_FILL_RANK_GAP   20u
#define PPR_FILL_CONFIDENCE 0.8f

// World position of pixel px (pixel-centre NDC) at standard-Z device depth deviceZ.
float3 PprWorldPos(uint2 px, float deviceZ)
{
    float2 ndc = float2((px.x + 0.5) / g.screenSize.x * 2.0 - 1.0, 1.0 - (px.y + 0.5) / g.screenSize.y * 2.0);
    float4 h = mul(float4(ndc, deviceZ, 1.0), g.invViewProj);
    return h.xyz / h.w;
}

// The representative source pixel of map block b, from the immutable depth alone (PprSourceValid,
// PprFootprintMask, PprPickRepresentative). Both passes call this, so the resolve recovers exactly the pixel the
// projection mirrored without storing it.
bool PprRepresentative(uint2 b, float planeY, out uint2 px, out float3 wpos)
{
    Texture2D<float> depth = ResourceDescriptorHeap[SLOT_SCENE_DEPTH];
    uint w = (uint)g.screenSize.x, h = (uint)g.screenSize.y;
    uint inFrame = PprFootprintMask(b.x, b.y, w, h);
    float z[4];
    float3 p[4];
    uint valid = 0u;
    [unroll] for (uint i = 0u; i < 4u; ++i)
    {
        uint2 q = b * PPR_SCALE + uint2(PprRepDX(i), PprRepDY(i));
        z[i] = 1.0;
        p[i] = 0.0;
        if ((inFrame & (1u << i)) != 0u)
        {
            z[i] = depth.Load(int3(q, 0));
            p[i] = PprWorldPos(q, z[i]);
            if (PprSourceValid(z[i], p[i].y, planeY, PPR_SOURCE_BIAS_M)) valid |= 1u << i;
        }
    }
    uint r = PprPickRepresentative(z[0], z[1], z[2], z[3], valid);
    px = b * PPR_SCALE + uint2(PprRepDX(r & 3u), PprRepDY(r & 3u));
    wpos = p[r & 3u];
    return r != PPR_NO_REPRESENTATIVE;
}

// Pass 2: one thread per winner-map texel. Picks the footprint's representative from depth, drops lit emitters
// (the analytic lamp lobe already shows them), mirrors it through the plane, rejects what cannot land on the disc,
// and InterlockedMin's PprPackKey(rank, block) at the destination, so the nearest mirrored source wins and the lower
// block index breaks a tie, whatever the thread order.
[numthreads(PPR_GROUP_X, PPR_GROUP_Y, 1)]
void ProjectCS(uint3 id : SV_DispatchThreadID)
{
    if (g.ppr.pprGrid.w == 0u || id.x >= g.ppr.pprGrid.x || id.y >= g.ppr.pprGrid.y) return;
    float4 disc = g.ppr.planeDisc;
    uint2 src;
    float3 P;
    if (!PprRepresentative(id.xy, disc.y, src, P)) return;
    Texture2D<float4> hdr = ResourceDescriptorHeap[SLOT_SCENE_HDR];
    if (PprTagIsEmitter(hdr.Load(int3(src, 0)).a)) return;

    float3 M = float3(P.x, PprReflectY(P.y, disc.y), P.z);
    float3 cam = g.cameraPos;
    if (!PprSegmentHitsDisc(cam.x, cam.y, cam.z, M.x, M.y, M.z, disc.x, disc.y, disc.z, disc.w)) return;
    float4 c = mul(float4(M, 1.0), g.viewProj);
    if (!(c.w > 0.0)) return;
    float2 ndc = c.xy / c.w;
    float2 dst = float2((ndc.x * 0.5 + 0.5) * g.screenSize.x, (0.5 - 0.5 * ndc.y) * g.screenSize.y);
    uint4 rb = g.ppr.resolveBounds;
    if (!(dst.x >= (float)rb.x && dst.y >= (float)rb.y && dst.x < (float)rb.z && dst.y < (float)rb.w)) return;

    RWTexture2D<uint> map = ResourceDescriptorHeap[SLOT_PPR_INDEX_UAV];
    uint key = PprPackKey(PprDepthRank(c.w), PprBlockIndex(id.x, id.y, g.ppr.pprGrid.x));
    InterlockedMin(map[uint2(dst) / PPR_SCALE], key);
}

// Pass 3: one thread per full-resolution pixel of g.ppr.resolveBounds. Only receivers on the disc change:
// HDR.rgb += confidence * weight * (reflected - StillWaterSky(V)). A receiver is checked twice: its tag (written by
// the opaque pass on the active water only) and its depth, which must put it on the plane inside the disc. Sources
// lie above the plane by PPR_SOURCE_BIAS_M, so no thread reads a pixel another thread writes (design, "In-place
// safety"); the map is read through its SRV after the projection's transition.
[numthreads(PPR_GROUP_X, PPR_GROUP_Y, 1)]
void ResolveCS(uint3 id : SV_DispatchThreadID)
{
    if (g.ppr.pprGrid.w == 0u) return;
    uint2 p = g.ppr.resolveBounds.xy + id.xy;
    if (p.x >= g.ppr.resolveBounds.z || p.y >= g.ppr.resolveBounds.w) return;

    RWTexture2D<float4> hdr = ResourceDescriptorHeap[SLOT_SCENE_HDR_UAV];
    float4 c = hdr[p];
    if (!PprTagIsReceiver(c.a)) return;
    float weight = PprReceiverWeight(c.a);

    Texture2D<float> depth = ResourceDescriptorHeap[SLOT_SCENE_DEPTH];
    float3 wp = PprWorldPos(p, depth.Load(int3(p, 0)));
    float4 disc = g.ppr.planeDisc;
    float dist = length(wp - g.cameraPos);
    // Depth-derived level tolerance: D32 standard Z with near 0.1 m loses about dist^2 x 6e-6 m per ulp.
    float tol = 0.01 + 2e-5 * dist * dist;
    if (!PprOnDisc(wp.x, wp.y, wp.z, disc.x, disc.y, disc.z, disc.w + 0.01, tol)) return;

    // The map cell, or the hole repair over its 3x3 neighbours.
    Texture2D<uint> map = ResourceDescriptorHeap[SLOT_PPR_INDEX_SRV];
    uint2 grid = g.ppr.pprGrid.xy;
    uint2 b = p / PPR_SCALE;
    uint key = map.Load(int3(b, 0));
    float conf = 1.0;
    bool filled = false;
    if (!PprKeyValid(key))
    {
        uint nearKey = PPR_KEY_EMPTY, farKey = 0u;
        [unroll] for (int dy = -1; dy <= 1; ++dy)
            [unroll] for (int dx = -1; dx <= 1; ++dx)
            {
                int2 q = int2(b) + int2(dx, dy);
                if ((dx == 0 && dy == 0) || q.x < 0 || q.y < 0 || q.x >= (int)grid.x || q.y >= (int)grid.y) continue;
                uint k = map.Load(int3(q, 0));
                if (!PprKeyValid(k)) continue;
                nearKey = min(nearKey, k);
                farKey = max(farKey, k);
            }
        if (PprKeyValid(nearKey))
        {
            key = PprKeyRank(farKey) - PprKeyRank(nearKey) <= PPR_FILL_RANK_GAP ? nearKey : farKey;
            conf = PPR_FILL_CONFIDENCE;
            filled = true;
        }
    }

    float3 sky = StillWaterSky(normalize(g.cameraPos - wp));
    float3 reflected = sky;
    if (PprKeyValid(key))
    {
        uint block = PprKeyBlock(key);
        uint2 src;
        float3 P;
        if (PprRepresentative(uint2(PprBlockX(block, grid.x), PprBlockY(block, grid.x)), disc.y, src, P))
        {
            reflected = hdr[src].rgb;
            conf *= PprEdgeFade((src.x + 0.5) / g.screenSize.x, (src.y + 0.5) / g.screenSize.y);
        }
        else
            conf = 0.0;
    }
    else
        conf = 0.0;

    if (g.debugView == DEBUG_PPR_CONFIDENCE)
    {   // green: own cell, yellow: repaired from a neighbour, red: no source (sky kept); brightness = confidence
        float3 code = conf <= 0.0 ? float3(1, 0, 0) : (filled ? float3(1, 0.8, 0) : float3(0, 1, 0));
        hdr[p] = float4(code * (0.25 + 0.75 * conf) * 0.5 / max(g.exposure, 1e-4), c.a);
        return;
    }
    hdr[p] = float4(max(c.rgb + conf * weight * (reflected - sky), 0.0), c.a);
}

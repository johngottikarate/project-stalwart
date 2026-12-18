// reflect_plane.hlsl - mirrored puddles: pixel-projected reflection in one horizontal water disc
// (docs/design/puddles-ppr.md, "Passes" 2 and 3). Two compute entry points at cs_6_6, built by CMakeLists.txt to
// build*/shaders/reflect_plane.ProjectCS.cso and reflect_plane.ResolveCS.cso. They bind through the existing root
// signature (b0 FrameConstants, b1 DrawConstants) and ResourceDescriptorHeap: SLOT_SCENE_DEPTH, SLOT_SCENE_HDR_UAV,
// SLOT_PPR_INDEX_UAV / _SRV. Every key, tag and the 2x2 representative rule come from ppr_shared.h.
//
// Contract stubs (2026-12-18): the engine track writes both passes and dispatches them. Until then nothing creates
// a pipeline for them, and a frame with g.ppr.pprGrid.w = 0 (always, for now) returns at once.
#include "common.hlsli"
#include "ppr_shared.h"

// Pass 2: one thread per winner-map texel. Picks the footprint's representative from depth, mirrors it through
// the plane, rejects what cannot land on the disc, and InterlockedMin's PprPackKey(rank, block) at the destination.
[numthreads(PPR_GROUP_X, PPR_GROUP_Y, 1)]
void ProjectCS(uint3 id : SV_DispatchThreadID)
{
    if (g.ppr.pprGrid.w == 0u || id.x >= g.ppr.pprGrid.x || id.y >= g.ppr.pprGrid.y) return;
}

// Pass 3: one thread per full-resolution pixel of g.ppr.resolveBounds. Only receivers on the disc (PprOnDisc and a
// receiver tag) change, by HDR.rgb += confidence * weight * (reflected - sky); every other pixel is left untouched.
[numthreads(PPR_GROUP_X, PPR_GROUP_Y, 1)]
void ResolveCS(uint3 id : SV_DispatchThreadID)
{
    if (g.ppr.pprGrid.w == 0u) return;
    uint2 p = g.ppr.resolveBounds.xy + id.xy;
    if (p.x >= g.ppr.resolveBounds.z || p.y >= g.ppr.resolveBounds.w) return;
}

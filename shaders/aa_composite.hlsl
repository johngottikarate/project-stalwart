// aa_composite.hlsl - pass 11: the multisampled transparent layer over SceneHDR (engine track; [render] msaa > 1).
// The scene's multisampled colour target is used twice in a frame. Once resolved (aa_resolve.hlsl) it is cleared to 0 and
// takes the premultiplied glass, tested against the multisampled depth. Here the layer is averaged and composited by the
// pipeline's blend (ONE, INV_SRC_ALPHA), so a pane ends as smoothly at its frame as the frame does, after the mirrored
// puddles as before and without a third target. Alpha writes are masked: SceneHDR keeps its puddle tags.
// The glow behind the pane (SLOT_AA_GLOW) gets the same blend with nothing added, so it dims by the same transmittance.
#include "common.hlsli"

struct AaVSOut
{
    float4 pos : SV_Position;
};

AaVSOut VSMain(uint id : SV_VertexID)
{
    AaVSOut o;
    o.pos = FullscreenPos(id, 0.0);
    return o;
}

struct AaPSOut
{
    float4 color : SV_Target0;
    float4 glow  : SV_Target1;
};

AaPSOut PSMain(AaVSOut i)
{
    Texture2DMS<float4> color = ResourceDescriptorHeap[SLOT_SCENE_HDR_MS];
    const int2 px = int2(i.pos.xy);
    const uint n = dc.a;   // samples per pixel
    float4 layer = 0.0;
    for (uint s = 0; s < n; ++s) layer += color.Load(px, s);
    if (!any(layer > 0.0)) discard;   // no glass here: SceneHDR stays bit-exact
    AaPSOut o;
    o.color = layer / float(n);
    o.glow = float4(0.0, 0.0, 0.0, o.color.a);
    return o;
}

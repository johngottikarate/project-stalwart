// aa_resolve.hlsl - multisampled scene -> SceneHDR + SceneDepth + the glow bloom adds back (engine track; [render] msaa > 1).
//   pass 10: the opaque scene and sky. Colour by AaSampleWeight, the puddle tag and depth by AaTag* (aa_shared.h).
//            Everything after it (mirrored puddles, bloom, post) reads one-sample targets as before.
// The transparent layer has its own shader (aa_composite.hlsl, pass 11).
#include "common.hlsli"
#include "aa_shared.h"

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
    float4 glow  : SV_Target1;   // R11G11B10_FLOAT, SLOT_AA_GLOW
    float  depth : SV_Depth;
};

AaPSOut PSMain(AaVSOut i)
{
    Texture2DMS<float4> color = ResourceDescriptorHeap[SLOT_SCENE_HDR_MS];
    const int2 px = int2(i.pos.xy);
    const uint n = dc.a;   // samples per pixel
    AaPSOut o;

    Texture2DMS<float> depth = ResourceDescriptorHeap[SLOT_SCENE_DEPTH_MS];
    AaTag tag = AaTagBegin();
    float3 sum = 0.0, plain = 0.0;
    float weights = 0.0;
    for (uint s = 0; s < n; ++s)
    {
        const float4 c = color.Load(px, s);
        tag = AaTagAdd(tag, c.a, depth.Load(px, s));
        const float w = AaSampleWeight(Luma(c.rgb) * g.exposure);
        sum += c.rgb * w;
        plain += c.rgb;
        weights += w;
    }
    const float3 shown = sum / weights;
    plain /= float(n);
    o.color = float4(shown, AaTagResolve(tag, n));
    o.glow = float4(AaGlow(plain.r, shown.r), AaGlow(plain.g, shown.g), AaGlow(plain.b, shown.b), 0.0);
    o.depth = AaDepthResolve(tag);
    return o;
}

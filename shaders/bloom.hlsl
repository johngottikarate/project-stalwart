// bloom.hlsl - smooth, overlapping downsample for both bloom scales.
// Pass 4 downsamples the whole exposed HDR picture (no bright-pass threshold: the reference blend
// in post_bloom.h scatters all light, and the HDR range already makes bright pixels dominate);
// pass 5 widens its spread.
#include "common.hlsli"
#include "post_bloom.h"

struct BloomVSOut
{
    float4 pos : SV_Position;
};

BloomVSOut VSMain(uint id : SV_VertexID)
{
    BloomVSOut o;
    o.pos = FullscreenPos(id, 0.0);
    return o;
}

float4 PSMain(BloomVSOut i) : SV_Target
{
    const bool first = dc.pass == 4;
    Texture2D<float4> src = ResourceDescriptorHeap[first ? SLOT_SCENE_HDR : SLOT_BLOOM_QUARTER];
    uint sw, sh;
    src.GetDimensions(sw, sh);
    const bool addGlow = first && dc.a > 1;   // multisampled: the light aa_resolve.hlsl kept out of the picture
    const float2 srcSize = float2(sw, sh);
    const float2 dstSize = max(float2(sw / 4u, sh / 4u), 1.0);
    const float2 center = i.pos.xy / dstSize;

    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            // Keep adjacent footprints overlapping and center the resampling grid
            // across the whole frame, including sizes not divisible by sixteen.
            float2 uv = center + float2(x, y) * (1.75 / srcSize);
            float3 c = src.SampleLevel(sClamp, uv, 0).rgb;
            if (addGlow)
            {
                Texture2D<float4> glow = ResourceDescriptorHeap[SLOT_AA_GLOW];
                c += glow.SampleLevel(sClamp, uv, 0).rgb;
            }
            float w = float((2 - abs(x)) * (2 - abs(y)));
            if (first)
            {
                // Optional firefly weight per bilinear 2x2 group, as in the reference; off by
                // default because it also damps small lamps (POST_BLOOM_FIREFLY in post_bloom.h).
                c *= g.exposure;
                w /= 1.0 + POST_BLOOM_FIREFLY * Luma(c);
            }
            sum += c * w;
            wsum += w;
        }
    }
    return float4(sum / wsum, 1.0);
}

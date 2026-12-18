// bloom.hlsl - smooth, overlapping downsample for both bloom scales.
// Pass 4 extracts bright regions after exposure; pass 5 widens their spread.
#include "common.hlsli"

static const float BLOOM_THRESHOLD = 0.9;   // after exposure
static const float BLOOM_KNEE      = 0.6;
static const float FIREFLY_WEIGHT  = 0.25;  // 0 = plain average, 1 = full brightness-weighted average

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

float3 BrightPart(float3 c)
{
    float l = Luma(c);
    float soft = clamp(l - BLOOM_THRESHOLD + BLOOM_KNEE, 0.0, 2.0 * BLOOM_KNEE);
    soft = soft * soft / (4.0 * BLOOM_KNEE + 1e-5);
    float w = max(soft, l - BLOOM_THRESHOLD) / max(l, 1e-4);
    return c * w;
}

float4 PSMain(BloomVSOut i) : SV_Target
{
    const bool first = dc.pass == 4;
    Texture2D<float4> src = ResourceDescriptorHeap[first ? SLOT_SCENE_HDR : SLOT_BLOOM_QUARTER];
    uint sw, sh;
    src.GetDimensions(sw, sh);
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
            float w = float((2 - abs(x)) * (2 - abs(y)));
            if (first)
            {
                c = BrightPart(c * g.exposure);
                w /= 1.0 + FIREFLY_WEIGHT * Luma(c);
            }
            sum += c * w;
            wsum += w;
        }
    }
    return float4(sum / wsum, 1.0);
}

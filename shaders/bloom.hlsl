// bloom.hlsl - bloom downsample, so the glare in post.hlsl reads smooth, fully covered images.
//   pass 4: HDR frame -> 1/4 size. Keeps only the bright part (after exposure) and averages every
//           source pixel, weighted down by brightness, so one very bright pixel can't flash alone.
//   pass 5: 1/4 -> 1/16 size, plain box average.
// Each output texel averages the 4x4 source block under it with four bilinear taps (each tap sits
// on a pixel corner and so averages a 2x2 block), so a lit window can never fall between samples.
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
    const float2 base = floor(i.pos.xy) * 4.0;

    float3 sum = 0;
    float wsum = 0;
    [unroll] for (int y = 0; y < 2; ++y)
    {
        [unroll] for (int x = 0; x < 2; ++x)
        {
            float2 uv = (base + float2(1 + 2 * x, 1 + 2 * y)) / srcSize;
            float3 c = src.SampleLevel(sClamp, uv, 0).rgb;
            float w = 1.0;
            if (first)
            {
                c = BrightPart(c * g.exposure);
                w = 1.0 / (1.0 + FIREFLY_WEIGHT * Luma(c));
            }
            sum += c * w;
            wsum += w;
        }
    }
    return float4(sum / wsum, 1.0);
}

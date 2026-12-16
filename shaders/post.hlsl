// post.hlsl - exposure, single-pass glare/bloom, filmic tonemap, cold desaturated grade,
// vignette and animated film grain. Writes sRGB-ENCODED values to an R8G8B8A8_UNORM target.
#include "common.hlsli"
#include "noise.hlsli"

// ---- tunables -------------------------------------------------------------------------
static const float  BLOOM_THRESHOLD = 0.9;    // after exposure
static const float  BLOOM_KNEE      = 0.6;
static const float  BLOOM_STRENGTH  = 0.16;
static const float  BLOOM_R_INNER   = 0.010;  // radius as a fraction of screen height
static const float  BLOOM_R_OUTER   = 0.050;
static const int    BLOOM_N_INNER   = 12;
static const int    BLOOM_N_OUTER   = 28;
static const float  TONEMAP_SCALE   = 0.85;
static const float  SATURATION      = 0.80;
static const float3 SHADOW_TINT     = float3(0.90, 1.00, 1.07);   // blue-teal
static const float3 HIGHLIGHT_TINT  = float3(1.06, 1.00, 0.91);   // slightly warm
static const float3 BLACK_LIFT      = float3(0.004, 0.007, 0.010); // foggy teal floor

struct PostVSOut
{
    float4 pos : SV_Position;
};

PostVSOut VSMain(uint id : SV_VertexID)
{
    PostVSOut o;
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

// Filmic curve (widely used rational fit of the ACES reference tone scale).
float3 Tonemap(float3 x)
{
    x *= TONEMAP_SCALE;
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float3 LinearToSRGB(float3 c)
{
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    return select(c <= 0.0031308, lo, hi);
}

float4 PSMain(PostVSOut i) : SV_Target
{
    Texture2D<float4> hdr = ResourceDescriptorHeap[SLOT_SCENE_HDR];
    float2 px = i.pos.xy;
    float2 uv = px / g.screenSize;
    float3 c = hdr.Load(int3(px, 0)).rgb * g.exposure;

    // ---- glare: two golden-angle spirals of bright-pass taps, rotated per pixel ----
    float rot = PixelNoise(px + 37.0) * TWO_PI;
    float2 aspect = float2(g.screenSize.y / g.screenSize.x, 1.0);
    float3 inner = BrightPart(c);
    float wi = 1.0;
    [unroll] for (int k = 0; k < BLOOM_N_INNER; ++k)
    {
        float r = sqrt((k + 0.5) / BLOOM_N_INNER);
        float a = k * 2.39996323 + rot;
        float2 o = float2(cos(a), sin(a)) * r * BLOOM_R_INNER * aspect;
        float w = exp(-3.0 * r * r);
        inner += BrightPart(hdr.SampleLevel(sClamp, uv + o, 0).rgb * g.exposure) * w;
        wi += w;
    }
    float3 outer = 0;
    float wo = 0;
    [unroll] for (int j = 0; j < BLOOM_N_OUTER; ++j)
    {
        float r = sqrt((j + 0.5) / BLOOM_N_OUTER);
        float a = j * 2.39996323 - rot;
        float2 o = float2(cos(a), sin(a)) * r * BLOOM_R_OUTER * aspect;
        float w = exp(-2.5 * r * r);
        outer += BrightPart(hdr.SampleLevel(sClamp, uv + o, 0).rgb * g.exposure) * w;
        wo += w;
    }
    float3 bloom = inner / wi * 0.55 + outer / max(wo, 1e-4) * 0.45;
    c += bloom * BLOOM_STRENGTH * 4.0;

    // ---- tonemap and grade ----
    c = Tonemap(c);
    float l = Luma(c);
    c = lerp(l.xxx, c, SATURATION);
    float3 tint = lerp(SHADOW_TINT, HIGHLIGHT_TINT, smoothstep(0.02, 0.55, l));
    c *= tint / Luma(tint);
    c = c * (1.0 - Luma(BLACK_LIFT)) + BLACK_LIFT;

    // ---- vignette ----
    float2 q = (uv - 0.5) * float2(g.screenSize.x / g.screenSize.y, 1.0);
    float vr = length(q) / length(float2(g.screenSize.x / g.screenSize.y, 1.0) * 0.5);
    c *= 1.0 - g.vignette * smoothstep(0.35, 1.05, vr) * 0.9;

    // ---- encode + grain (in display space, triangular distribution, strongest in mids) ----
    float3 s = LinearToSRGB(c);
    uint fi = uint(g.frameIndex);
    int2 ip = int2(px);
    float n = Hash3i(int3(ip, int(fi))) + Hash3i(int3(ip + 7919, int(fi * 3u + 1u))) - 1.0;
    float ls = Luma(s);
    float amt = g.grainStrength * (0.55 + 0.45 * (1.0 - abs(2.0 * ls - 1.0)));
    s += n * amt;
    return float4(saturate(s), 1.0);
}

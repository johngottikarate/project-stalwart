// post.hlsl - exposure, multi-scale bloom, filmic tonemap, cold desaturated grade,
// vignette and animated film grain. Writes sRGB-ENCODED values to an R8G8B8A8_UNORM target.
#include "common.hlsli"
#include "noise.hlsli"

// ---- tunables -------------------------------------------------------------------------
// bright-pass threshold and knee live in bloom.hlsl
static const float  BLOOM_STRENGTH  = 0.16;
static const float  BLOOM_ROLLOFF   = 0.10;
static const float  BLOOM_HEADROOM  = 0.18;
static const float  TONEMAP_SCALE   = 0.85;
static const float3 NIGHT_TINT     = float3(0.77, 1.02, 1.34);
static const float3 SHADOW_LIFT    = float3(0.002, 0.003, 0.004);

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

float3 GradeNight(float3 color)
{
    // Use the authored sky intensity as the dusk cue. The display-linear
    // luminance and chroma gates keep the effect local to dim, cool surfaces.
    const float night = 1.0 - smoothstep(0.12, 0.65, g.skyIntensity);
    const float luma = Luma(color);
    const float peak = max(color.r, max(color.g, color.b));
    const float dark = 1.0 - smoothstep(0.035, 0.30, luma);
    const float bright = smoothstep(0.24, 0.65, peak);
    const float lampChroma = saturate((color.r - color.b) / max(0.04, luma));
    const float warm = smoothstep(0.08, 0.40, lampChroma);
    const float shift = night * dark * (1.0 - bright) * (1.0 - warm);
    const float3 blueGray = luma * (NIGHT_TINT / Luma(NIGHT_TINT));

    // Luminance-matched desaturation retains separation between dark surfaces.
    // A shallow toe lift keeps the deepest shadows legible.
    return lerp(color, blueGray, shift * 0.28) + SHADOW_LIFT * shift * (1.0 - smoothstep(0.0, 0.09, luma));
}

// Cubic B-spline weights are positive, so adjacent samples can be combined into
// a single hardware bilinear fetch per pair. The 2D filter uses four fetches.
float3 SampleBloom(Texture2D<float4> source, float2 uv)
{
    uint width, height;
    source.GetDimensions(width, height);
    const float2 size = float2(width, height);
    const float2 texel = uv * size - 0.5;
    const float2 cell = floor(texel);
    const float2 f = texel - cell;
    const float2 f2 = f * f;
    const float2 f3 = f2 * f;
    const float2 oneMinusF = 1.0 - f;
    const float2 w0 = oneMinusF * oneMinusF * oneMinusF / 6.0;
    const float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    const float2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    const float2 w3 = f3 / 6.0;
    const float2 lower = w0 + w1;
    const float2 upper = w2 + w3;
    const float2 a = (cell - 0.5 + w1 / lower) / size;
    const float2 b = (cell + 1.5 + w3 / upper) / size;
    return source.SampleLevel(sClamp, a, 0).rgb * (lower.x * lower.y)
         + source.SampleLevel(sClamp, float2(b.x, a.y), 0).rgb * (upper.x * lower.y)
         + source.SampleLevel(sClamp, float2(a.x, b.y), 0).rgb * (lower.x * upper.y)
         + source.SampleLevel(sClamp, b, 0).rgb * (upper.x * upper.y);
}

float4 PSMain(PostVSOut i) : SV_Target
{
    Texture2D<float4> hdr = ResourceDescriptorHeap[SLOT_SCENE_HDR];
    float2 px = i.pos.xy;
    float2 uv = px / g.screenSize;
    float3 c = hdr.Load(int3(px, 0)).rgb * g.exposure;

    // Both downsamples and the reconstruction have connected support. A pinpoint
    // light produces one halo whose core and falloff remain smooth as it moves.
    if (g.debugView != DEBUG_NO_BLOOM)
    {
        Texture2D<float4> quarter = ResourceDescriptorHeap[SLOT_BLOOM_QUARTER];
        Texture2D<float4> sixteenth = ResourceDescriptorHeap[SLOT_BLOOM_SIXTEENTH];
        float3 bloom = (SampleBloom(quarter, uv) * 0.55 + SampleBloom(sixteenth, uv) * 0.45) * (BLOOM_STRENGTH * 4.0);
        // Preserve faint halos and retain fixture detail where a hard emitter would
        // drive the reconstructed glare through the tone mapper's bright shoulder.
        float bloomLuma = Luma(bloom);
        if (bloomLuma > BLOOM_ROLLOFF)
        {
            float excess = bloomLuma - BLOOM_ROLLOFF;
            float rolled = BLOOM_ROLLOFF + BLOOM_HEADROOM * excess / (BLOOM_HEADROOM + excess);
            bloom *= rolled / bloomLuma;
        }
        if (g.debugView == DEBUG_BLOOM_ONLY)
            return float4(LinearToSRGB(Tonemap(bloom)), 1.0);
        c += bloom;
    }

    // ---- tonemap and grade ----
    c = GradeNight(Tonemap(c));

    // ---- vignette ----
    float2 q = (uv - 0.5) * float2(g.screenSize.x / g.screenSize.y, 1.0);
    float vr = length(q) / length(float2(g.screenSize.x / g.screenSize.y, 1.0) * 0.5);
    c *= 1.0 - g.vignette * smoothstep(0.35, 1.05, vr) * 0.9;

    // ---- encode + grain (in display space, triangular distribution, strongest in mids) ----
    float3 s = LinearToSRGB(c);
    // Advance grain on the same clock as the scene so pausing or seeking is reproducible.
    uint fi = uint(floor(max(g.time, 0.0) * 60.0));
    int2 ip = int2(px);
    float n = Hash3i(int3(ip, int(fi))) + Hash3i(int3(ip + 7919, int(fi * 3u + 1u))) - 1.0;
    float ls = Luma(s);
    float amt = g.grainStrength * (0.55 + 0.45 * (1.0 - abs(2.0 * ls - 1.0)));
    s += n * amt;
    return float4(saturate(s), 1.0);
}

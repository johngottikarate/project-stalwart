// aatest.cpp - anti-aliasing without a GPU: the resolve rules (src/shared/aa_shared.h) and the reference picture
// (src/engine/aa_reference.h). Engine track; run through tools/run_tests.py.
//   1. weights    a lamp-edge pixel resolves near the mean of what its samples look like, a plain mean does not
//   2. tags       a puddle pixel cut by dry samples owes exactly its water share; classes never blend; the depth is the
//                 water's when there is water, else the nearest
//   3. jitter     offsets stay inside the pixel, are centred and cover it evenly
//   4. camera     JitterViewProj moves every point by the offset in pixels, and the inverse still inverts
//   5. reference  a half-covered pixel averages in light, not in code values; a constant frame comes back exactly
// Every rule has a planted mistake that must fail (the "mutation" lines).
#include "engine/aa_reference.h"
#include "shared/aa_shared.h"

#include <cstdio>
#include <string>

using namespace sw;
using namespace DirectX;

namespace {

int g_checks = 0, g_fail = 0;

void Check(bool ok, const char* what, double got = 0.0)
{
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("  FAIL %s (%.6f)\n", what, got);
}

bool Near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// The display response of post.hlsl for a grey (Tonemap and its scale), enough to ask how bright a value looks.
double Shown(double x)
{
    x *= 0.85;
    return std::clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// The resolve of n grey samples with weight 1 / (1 + k x); k < 0: the shader's own AaSampleWeight.
double ResolveGrey(const double* v, int n, double k)
{
    double sum = 0.0, weights = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double w = k < 0.0 ? AaSampleWeight(static_cast<float>(v[i])) : 1.0 / (1.0 + k * v[i]);
        sum += v[i] * w;
        weights += w;
    }
    return sum / weights;
}

struct Miss { double mean, worst; };

// How far the resolved pixel looks from the mean of what its samples look like, over 1 to 3 bright samples of 4.
Miss ToneMiss(double k)
{
    Miss m = {0.0, 0.0};
    int n = 0;
    for (double bright : {0.5, 1.0, 2.0, 5.0, 10.0, 40.0, 200.0})
        for (double dark : {0.0, 0.005, 0.02, 0.08, 0.2})
            for (int count = 1; count <= 3; ++count, ++n)
            {
                double v[4], want = 0.0;
                for (int i = 0; i < 4; ++i)
                {
                    v[i] = i < count ? bright : dark;
                    want += Shown(v[i]) / 4.0;
                }
                const double e = std::fabs(Shown(ResolveGrey(v, 4, k)) - want);
                m.mean += e;
                m.worst = std::max(m.worst, e);
            }
    m.mean /= n;
    return m;
}

AaTag Tags(const float* alpha, const float* z, int n)
{
    AaTag t = AaTagBegin();
    for (int i = 0; i < n; ++i) t = AaTagAdd(t, alpha[i], z[i]);
    return t;
}

void Weights()
{
    const Miss ours = ToneMiss(-1.0), karis = ToneMiss(1.0), plain = ToneMiss(0.0);
    Check(ours.mean < 0.055 && ours.worst < 0.125, "a mixed pixel looks like the mean of its samples", ours.mean);
    Check(karis.mean > 2.0 * ours.mean, "the weight is fitted to post.hlsl's curve (k = 1 misses twice as far)", karis.mean);
    Check(plain.mean > 0.25, "mutation: a plain mean must miss", plain.mean);
    const double flat[4] = {0.3, 0.3, 0.3, 0.3};
    Check(Near(ResolveGrey(flat, 4, -1.0), 0.3, 1e-6), "a flat pixel keeps its value", ResolveGrey(flat, 4, -1.0));
    // Glow: a lamp covering one sample of four. What the picture shows plus what bloom gets back is all of its light.
    {
        const double lamp[4] = {50.0, 0.05, 0.05, 0.05};
        double plainMean = 0.0;
        for (double v : lamp) plainMean += v / 4.0;
        const double shown = ResolveGrey(lamp, 4, AA_TONE_K);
        const double glow = AaGlow(static_cast<float>(plainMean), static_cast<float>(shown));
        Check(Near(shown + glow, plainMean, 1e-4), "bloom gets all of a small lamp's light", shown + glow);
        Check(shown < 0.1 * plainMean, "mutation: without the glow target bloom must lose the lamp", shown / plainMean);
        Check(AaGlow(0.3f, 0.3f) == 0.0f && AaGlow(0.2f, 0.3f) == 0.0f, "a flat pixel or a gaining channel adds no glow");
    }
    Check(AaSampleWeight(0.0f) == 1.0f && AaSampleWeight(-1.0f) == 1.0f && AaSampleWeight(1e6f) > 0.0f, "weights stay in (0, 1]");
}

void TagRules()
{
    const float w = PprEncodeReceiver(0.8f);
    {   // a post in front of the puddle covers half the pixel
        const float a[4] = {w, w, PPR_TAG_NEUTRAL, PPR_TAG_NEUTRAL}, z[4] = {0.99f, 0.991f, 0.95f, 0.95f};
        const AaTag t = Tags(a, z, 4);
        const float tag = AaTagResolve(t, 4);
        Check(PprTagIsReceiver(tag) && Near(PprReceiverWeight(tag), 0.4, 1e-5), "half water owes half the reflection", PprReceiverWeight(tag));
        Check(AaDepthResolve(t) == 0.99f, "a water pixel keeps the water's depth, not the post's", AaDepthResolve(t));
        const float mean = (a[0] + a[1] + a[2] + a[3]) / 4.0f;   // 1.9: reads as a receiver of weight 0
        Check(!Near(PprReceiverWeight(mean), 0.4, 0.05), "mutation: averaging the tags must lose the weight", PprReceiverWeight(mean));
    }
    {
        const float a[4] = {PPR_TAG_EMITTER, 1.0f, 1.0f, 1.0f}, z[4] = {0.5f, 0.9f, 0.4f, 0.9f};
        const AaTag t = Tags(a, z, 4);
        Check(PprTagIsEmitter(AaTagResolve(t, 4)), "one bulb sample keeps the pixel out of reflections");
        Check(AaDepthResolve(t) == 0.4f, "without water the nearest depth wins", AaDepthResolve(t));
        const float mean = (a[0] + a[1] + a[2] + a[3]) / 4.0f;   // 0.5: neither class
        Check(!PprTagIsEmitter(mean), "mutation: averaging the tags must lose the bulb", mean);
    }
    {
        const float a[4] = {1.0f, 1.0f, 1.0f, 1.0f}, z[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        const AaTag t = Tags(a, z, 4);
        Check(AaTagResolve(t, 4) == PPR_TAG_NEUTRAL && AaDepthResolve(t) == 1.0f, "sky stays neutral at the far plane");
    }
    for (uint32_t n = 1; n <= AA_MAX_SAMPLES; n *= 2)
    {   // a pixel wholly in the water: the same tag as without anti-aliasing
        float a[AA_MAX_SAMPLES], z[AA_MAX_SAMPLES];
        for (uint32_t i = 0; i < n; ++i) { a[i] = w; z[i] = 0.99f; }
        Check(Near(AaTagResolve(Tags(a, z, static_cast<int>(n)), n), w, 1e-5), "full water keeps its tag at every sample count");
    }
}

void Jitter()
{
    const uint32_t n = 64;
    double sx = 0.0, sy = 0.0;
    int cell[16] = {};
    bool inside = true;
    for (uint32_t i = 0; i < n; ++i)
    {
        const float2 j = AaJitter(i);
        inside = inside && j.x >= -0.5f && j.x < 0.5f && j.y >= -0.5f && j.y < 0.5f;
        sx += j.x;
        sy += j.y;
        ++cell[static_cast<int>((j.y + 0.5f) * 4.0f) * 4 + static_cast<int>((j.x + 0.5f) * 4.0f)];
    }
    Check(inside, "offsets stay inside the pixel");
    Check(std::fabs(sx / n) < 0.02 && std::fabs(sy / n) < 0.02, "offsets are centred on the pixel", std::max(std::fabs(sx), std::fabs(sy)) / n);
    const auto [lo, hi] = std::minmax_element(std::begin(cell), std::end(cell));
    Check(*lo >= 2 && *hi <= 6, "64 offsets fill all 16 quarters-by-quarters of the pixel", *lo);
}

FrameConstants Camera(uint32_t w, uint32_t h)
{
    FrameConstants fc = {};
    fc.screenSize = {static_cast<float>(w), static_cast<float>(h)};
    const XMMATRIX vp = XMMatrixMultiply(
        XMMatrixLookAtLH(XMVectorSet(3.0f, 1.7f, -20.0f, 0.0f), XMVectorSet(1.0f, 6.0f, 4.0f, 0.0f), XMVectorSet(0, 1, 0, 0)),
        XMMatrixPerspectiveFovLH(XMConvertToRadians(50.0f), static_cast<float>(w) / static_cast<float>(h), 0.1f, 1500.0f));
    XMVECTOR det;
    XMStoreFloat4x4(&fc.viewProj, vp);
    XMStoreFloat4x4(&fc.invViewProj, XMMatrixInverse(&det, vp));
    return fc;
}

float2 Pixel(const FrameConstants& fc, XMFLOAT3 p)
{
    XMFLOAT3 c;
    XMStoreFloat3(&c, XMVector3TransformCoord(XMLoadFloat3(&p), XMLoadFloat4x4(&fc.viewProj)));
    return {(c.x * 0.5f + 0.5f) * fc.screenSize.x, (0.5f - 0.5f * c.y) * fc.screenSize.y};
}

void CameraShift()
{
    const FrameConstants still = Camera(1600, 900);
    const XMFLOAT3 points[3] = {{1.0f, 2.0f, -12.0f}, {-4.0f, 9.0f, 10.0f}, {30.0f, 0.0f, 120.0f}};
    const float2 offset = {0.375f, -0.25f};
    FrameConstants fc = still;
    JitterViewProj(fc, offset);
    double worst = 0.0;
    for (const XMFLOAT3& p : points)
    {
        const float2 a = Pixel(still, p), b = Pixel(fc, p);
        worst = std::max({worst, std::fabs(b.x - a.x - offset.x) * 1.0, std::fabs(b.y - a.y - offset.y) * 1.0});
    }
    Check(worst < 2e-3, "near and far points all move by the offset", worst);
    XMFLOAT4X4 id;
    XMStoreFloat4x4(&id, XMMatrixMultiply(XMLoadFloat4x4(&fc.viewProj), XMLoadFloat4x4(&fc.invViewProj)));
    double err = 0.0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) err = std::max(err, std::fabs(id.m[r][c] - (r == c ? 1.0f : 0.0f)) * 1.0);
    Check(err < 2e-2, "the inverse belongs to the shifted camera", err);
    FrameConstants flipped = still;
    JitterViewProj(flipped, {offset.x, -offset.y});
    const float2 a = Pixel(still, points[0]), b = Pixel(flipped, points[0]);
    Check(std::fabs(b.y - a.y - offset.y) > 0.1, "mutation: a flipped y offset must be seen", b.y - a.y);
}

void Reference()
{
    const uint32_t w = 3, h = 2;
    const size_t pitch = 256;
    std::vector<uint8_t> black(pitch * h, 0), white(pitch * h, 255), grey(pitch * h, 93);
    AaReference half(w, h);
    half.Add(black.data(), pitch);
    half.Add(white.data(), pitch);
    std::vector<uint8_t> out(pitch * h, 0);
    half.Resolve(out, pitch);
    Check(out[0] == 188 && out[pitch + 4 * 2 + 1] == 188, "half black, half white is half the light (188), on every row", out[0]);
    Check(out[0] != 128, "mutation: averaging code values would give 128", out[0]);
    AaReference same(w, h);
    for (int i = 0; i < 64; ++i) same.Add(grey.data(), pitch);
    same.Resolve(out, pitch);
    Check(out[0] == 93 && same.Frames() == 64, "a still picture comes back exactly", out[0]);
}

} // namespace

int main()
{
    Weights();
    TagRules();
    Jitter();
    CameraShift();
    Reference();
    std::printf("aatest: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}

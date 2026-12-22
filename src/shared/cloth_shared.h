// cloth_shared.h - what a piece of cloth is and how it is dyed, written once and compiled twice: by HLSL
// (shaders/life.hlsli) and by C++ (tools/spectest.cpp, which checks the population on the scene's own mesh).
//
//   ClothKindOf   which thing a MAT_CLOTH surface is: laundry, rope, rug, refuse, tarpaulin, paper, paint, flower
//   ClothDyeOf    a household's textile from one seed: ground colour, ink, woven pattern, how wet it still is
//   ClothWeave    the pattern at a point in metres, box-filtered over the pixel, so it never shimmers
//   ClothPegU     where the pegs hold a piece; ClothFold: the folds that hang from them. The mesh (geometry/hung_cloth.cpp)
//                 takes the broad folds and the shader the fine ones from the same pegs, so shape and shading agree
//   ClothRug      a Turkmen (Tekke) carpet: guls on a red field, plus borders where the rug's size is known
// Everything is a pure function of (seed, u, v), so the two faces of a sheet, which share their uv, always match, and
// any other textile (curtains, flags, upholstery) can call ClothDyeOf and ClothWeave with its own seed.
//
// Albedo is linear. Sources and confidence: docs/agent-reports/specular.md "Cloth".
#ifndef STALWART_CLOTH_SHARED_H
#define STALWART_CLOTH_SHARED_H
#include "texset_shared.h"   // TexHash, TexAsUint, float2/float3
#ifdef __cplusplus
#include "shader_shared.h"   // VF_*
namespace sw {
#define CL_FN inline
#define CL_PRECISE
inline float ClAbs(float x) { return std::fabs(x); }
inline float ClSqrt(float x) { return std::sqrt(x); }
inline float ClCos(float x) { return std::cos(x); }
inline float ClExp(float x) { return std::exp(x); }
inline float ClAtan2(float y, float x) { return std::atan2(y, x); }
#else
#define CL_FN
#define CL_PRECISE precise   // no fused multiply-add: the CPU must find the same hash
float ClAbs(float x) { return abs(x); }
float ClSqrt(float x) { return sqrt(x); }
float ClCos(float x) { return cos(x); }
float ClExp(float x) { return exp(x); }
float ClAtan2(float y, float x) { return atan2(y, x); }
#endif

#define CLOTH_LAUNDRY 0u
#define CLOTH_ROPE    1u
#define CLOTH_RUG     2u
#define CLOTH_REFUSE  3u   // bags, sacking, cardboard, rubber: whatever lies about
#define CLOTH_TARP    4u   // car covers
#define CLOTH_PAPER   5u   // notices
#define CLOTH_PAINTED 6u   // painted rubber and boards: tyre planters, signs
#define CLOTH_FLOWER  7u   // faded red ribbon and paper flowers
#define CLOTH_PEG     8u   // wooden clothes pegs
#define CLOTH_KINDS   9u

CL_FN float ClMin(float a, float b) { return a < b ? a : b; }
CL_FN float ClMax(float a, float b) { return a > b ? a : b; }
CL_FN float ClMix(float a, float b, float t) { return a + (b - a) * t; }
CL_FN float ClSmooth(float a, float b, float x)
{
    float t = TexSat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
CL_FN float3 ClMix3(float3 a, float3 b, float t) { return float3(ClMix(a.x, b.x, t), ClMix(a.y, b.y, t), ClMix(a.z, b.z, t)); }
CL_FN float3 ClScale(float3 a, float k) { return float3(a.x * k, a.y * k, a.z * k); }
CL_FN float ClLuma(float3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }
// An independent 0..1 number per salt from the seed's bits: seeds one ulp apart give unrelated cloth.
CL_FN float ClHash(float seed, uint salt) { return float(TexHash(TexAsUint(seed) ^ TexHash(salt + 0xc107u)) >> 8u) * (1.0f / 16777216.0f); }

// ---- kinds ----------------------------------------------------------------------------------------------------------
// The clear way to say what a thing is: seed = ClothSeed(kind, u) with u in 0..1, which is 1 + kind + u.
CL_FN float ClothSeed(uint kind, float u) { return 1.0f + float(kind) + 0.999f * TexSat(u); }

// Older generators give a plain 0..1 seed. The facade's cloth follows ranges ([0, 0.85) laundry, [0.85, 0.92) rope,
// [0.92, 1) rug) and is the only cloth above CLOTH_FACADE_Y with VF_NO_SNOW; the courtyard's seeds mean nothing, so
// there the kind comes from how the surface hangs. spectest checks both on the scene's mesh.
#define CLOTH_FACADE_Y 2.45f
#define CLOTH_HANG_Y   0.95f
#define CLOTH_LINE_Y   1.9f

// scenery_statue.cpp searches for wreath seeds whose hash exceeds 0.9 and expects them red.
CL_FN bool ClothLegacyRed(float seed)
{
    CL_PRECISE float m = seed * 17.0f;
    CL_PRECISE float s = m + 0.3f;
    return TexHash(TexAsUint(s) * 747796405u + 2891336453u) >> 8u > 15099494u;   // 0.9 * 2^24
}

// height: world y (m); up: the normal's y.
CL_FN uint ClothKindOf(float seed, uint flags, float height, float up)
{
    if (seed >= 1.0f)
    {
        uint k = uint(seed) - 1u;
        return k < CLOTH_KINDS ? k : CLOTH_REFUSE;
    }
    if ((flags & VF_VEHICLE) != 0u) return CLOTH_TARP;
    if ((flags & VF_NO_SNOW) != 0u && height > CLOTH_FACADE_Y)
        return seed < 0.85f ? CLOTH_LAUNDRY : (seed < 0.92f ? CLOTH_ROPE : CLOTH_RUG);
    if (height > CLOTH_LINE_Y || (height > CLOTH_HANG_Y && ClAbs(up) < 0.6f)) return CLOTH_LAUNDRY;
    return ClothLegacyRed(seed) ? CLOTH_FLOWER : CLOTH_REFUSE;
}

// ---- box filters ----------------------------------------------------------------------------------------------------
// The same filters as interior_detail.hlsli, here for both compilers. fp: the pixel's width on the surface (m).
CL_FN float ClCover(float sd, float fp) { return TexSat(0.5f - sd / ClMax(fp, 1e-4f)); }
CL_FN float ClPeriodic(float x, float period, float hw, float fp)
{
    float q = x / period + 0.5f;
    float d = (q - TexFloor(q) - 0.5f) * period;
    float h = 0.5f * ClMax(fp, 1e-4f);
    float band = TexSat((ClMin(hw, d + h) - ClMax(-hw, d - h)) / (2.0f * h));
    return ClMix(band, 2.0f * hw / period, ClSmooth(0.35f * period, 0.9f * period, fp));
}
CL_FN float ClBand(float x, float centre, float hw, float fp)
{
    float h = 0.5f * ClMax(fp, 1e-4f), d = x - centre;
    return TexSat((ClMin(hw, d + h) - ClMax(-hw, d - h)) / (2.0f * h));
}

// ---- dye ------------------------------------------------------------------------------------------------------------
#define WEAVE_PLAIN  0u
#define WEAVE_STRIPE 1u   // lengthwise stripes: ticking, pyjamas, shirts
#define WEAVE_CHECK  2u   // gingham: warp and weft stripes, three tones where they cross
#define WEAVE_BANDS  3u   // towels: coloured bands across both ends
#define WEAVE_WAFFLE 4u   // white waffle towels, 7 mm cells

struct ClothDye
{
    float3 ground;   // linear albedo of the dry cloth
    float3 ink;      // the woven pattern's second colour
    uint   weave;    // WEAVE_*
    float  period;   // stripe repeat (m)
    float  duty;     // stripe width / repeat
    float  wet;      // 0 dry .. 1 just hung out
    uint   white;    // 1: white or off-white ground
};

// White cotton: L* 85 as woven, 90.6 to 92.4 bleached, i.e. Y 0.66 and 0.78 to 0.81. Age greys and yellows it.
#define CLOTH_WHITE_Y_MIN 0.50f
#define CLOTH_Y_MIN 0.02f
#define CLOTH_Y_MAX 0.81f
#define CLOTH_WHITE_SHARE 0.60f

// widthM: the piece's width where known, else 0. Anything as wide as a sheet is bed linen, nearly always white.
CL_FN ClothDye ClothDyeOf(float seed, float widthM)
{
    ClothDye d;
    float pick = ClHash(seed, 1u), age = ClHash(seed, 2u), tone = ClHash(seed, 3u), inkPick = ClHash(seed, 5u);
    float style = ClHash(seed, 4u);
    if (widthM > 0.9f) pick *= 0.66f;
    d.white = pick < CLOTH_WHITE_SHARE ? 1u : 0u;
    float3 navy = float3(0.045f, 0.065f, 0.13f), blue = float3(0.13f, 0.22f, 0.40f), red = float3(0.34f, 0.075f, 0.065f);
    if (pick < 0.44f)
    {   // boiled and blued, going yellow in the cupboard or grey in the wash
        float3 fresh = float3(0.755f, 0.765f, 0.775f), yellow = float3(0.71f, 0.665f, 0.565f), grey = float3(0.60f, 0.595f, 0.58f);
        d.ground = ClMix3(ClMix3(fresh, yellow, tone * tone), grey, age * age);
    }
    else if (pick < CLOTH_WHITE_SHARE)      // unbleached calico and linen
        d.ground = ClMix3(float3(0.62f, 0.555f, 0.44f), float3(0.70f, 0.66f, 0.57f), tone);
    else
    {   // dyed: from the shop's depth toward what years of washing leave
        float3 deep = float3(0.10f, 0.19f, 0.36f), washed = float3(0.36f, 0.45f, 0.55f);                                  // blue
        if (pick > 0.735f) { deep = float3(0.16f, 0.16f, 0.165f); washed = float3(0.40f, 0.40f, 0.39f); }                 // grey
        if (pick > 0.80f)  { deep = float3(0.028f, 0.040f, 0.080f); washed = float3(0.13f, 0.16f, 0.22f); }               // navy
        if (pick > 0.87f)  { deep = float3(0.24f, 0.045f, 0.040f); washed = float3(0.42f, 0.22f, 0.19f); }                // red
        if (pick > 0.91f)  { deep = float3(0.34f, 0.20f, 0.065f); washed = float3(0.50f, 0.40f, 0.25f); }                 // ochre
        if (pick > 0.945f) { deep = float3(0.065f, 0.12f, 0.070f); washed = float3(0.29f, 0.35f, 0.26f); }                // green
        if (pick > 0.975f) { deep = float3(0.12f, 0.075f, 0.050f); washed = float3(0.33f, 0.26f, 0.20f); }                // brown
        d.ground = ClMix3(deep, washed, ClMix(0.25f, 1.0f, age));
    }
    d.ground = ClScale(d.ground, ClMix(0.95f, 1.03f, ClHash(seed, 6u)));

    d.weave = WEAVE_PLAIN;
    d.period = 0.012f; d.duty = 0.4f;
    if (d.white != 0u)
    {
        d.ink = ClMix3(inkPick < 0.55f ? blue : (inkPick < 0.85f ? red : navy), d.ground, 0.15f + 0.45f * age);
        if (style > 0.60f) { d.weave = WEAVE_STRIPE; d.period = ClMix(0.014f, 0.045f, tone); d.duty = 0.22f; }
        if (style > 0.72f) { d.weave = WEAVE_CHECK;  d.period = ClMix(0.012f, 0.040f, tone); d.duty = 0.5f; }
        if (style > 0.80f) { d.weave = WEAVE_BANDS;  d.period = 0.0f; d.duty = 0.0f; }
        if (style > 0.90f) { d.weave = WEAVE_WAFFLE; d.period = 0.007f; d.duty = 0.3f; }
    }
    else
    {
        d.ink = ClMix3(d.ground, float3(0.66f, 0.64f, 0.58f), 0.55f);
        if (style > 0.52f) { d.weave = WEAVE_CHECK;  d.period = ClMix(0.016f, 0.075f, tone); d.duty = 0.45f; }
        if (style > 0.74f) { d.weave = WEAVE_STRIPE; d.period = ClMix(0.010f, 0.035f, tone); d.duty = 0.25f; }
        if (style > 0.90f) { d.weave = WEAVE_BANDS;  d.period = 0.0f; d.duty = 0.0f; }
    }
    d.wet = ClHash(seed, 7u);
    return d;
}

// The dry cloth's colour at u metres across and v metres down from the line. fpu, fpv: the pixel's width along each.
// lengthM: the piece's length where known, else 0 (then only the end at the line is known).
CL_FN float3 ClothWeave(ClothDye d, float u, float v, float fpu, float fpv, float lengthM)
{
    float ink = 0.0f;
    if (d.weave == WEAVE_STRIPE)
        ink = ClPeriodic(u, d.period, 0.5f * d.duty * d.period, fpu);
    else if (d.weave == WEAVE_CHECK)
        ink = 0.5f * (ClPeriodic(u, d.period, 0.5f * d.duty * d.period, fpu) + ClPeriodic(v, d.period, 0.5f * d.duty * d.period, fpv));
    else if (d.weave == WEAVE_BANDS)
    {
        float e = lengthM > 0.0f ? ClMin(v, lengthM - v) : v;
        ink = ClBand(e, 0.075f, 0.012f, fpv) + ClBand(e, 0.105f, 0.004f, fpv) + ClBand(e, 0.045f, 0.004f, fpv);
    }
    float3 c = ClMix3(d.ground, d.ink, TexSat(ink));
    if (d.weave == WEAVE_WAFFLE)   // the wells between the raised threads lie in their own shade
        c = ClScale(c, 1.0f - 0.16f * (1.0f - ClPeriodic(u, 0.007f, 0.0012f, fpu)) * (1.0f - ClPeriodic(v, 0.007f, 0.0012f, fpv)));
    // Hems: the cloth is folded over and stitched 18 mm in.
    float hem = ClBand(v, 0.018f, 0.0007f, fpv);
    if (lengthM > 0.0f) hem += ClBand(v, lengthM - 0.018f, 0.0007f, fpv);
    return ClScale(c, 1.0f - 0.25f * TexSat(hem));
}

// ---- pegs and folds --------------------------------------------------------------------------------------------------
// The cloth between two pegs is longer than the gap on the line. That slack (extra length / gap) is the one cause of
// the shape: it sets how far the top edge sags and how deep the folds are. A wave of length L that takes up the slack e
// has the amplitude L sqrt(e) / pi.
CL_FN uint ClothPegs(float width) { return width < 0.16f ? 1u : (width < 0.62f ? 2u : (width < 1.05f ? 3u : 4u)); }
CL_FN float ClothPegU(float width, uint k)   // metres across the piece; the outer pegs sit 15 mm in from the corners
{
    uint n = ClothPegs(width);
    return n == 1u ? 0.5f * width : ClMix(0.015f, width - 0.015f, float(k) / float(n - 1u));
}
CL_FN float ClothSlack(float seed) { return ClMix(0.030f, 0.105f, ClHash(seed, 41u)); }

// Depth (m) of the folds at u across and v below the line. lobes: folds in the full turn round a peg (the mesh takes
// CLOTH_FOLD_BROAD, the shader CLOTH_FOLD_FINE); reach: how far from the peg they last (m). They fan out from every
// peg, widen with distance as the cloth between them does, and fade toward the hem.
#define CLOTH_FOLD_BROAD 6.0f
#define CLOTH_FOLD_FINE  17.0f
CL_FN float ClothFold(float seed, float width, float u, float v, float lobes, float reach)
{
    float root = ClSqrt(ClothSlack(seed)), sum = 0.0f;
    uint n = ClothPegs(width), salt = uint(lobes);
    for (uint k = 0u; k < n; ++k)
    {
        float du = u - ClothPegU(width, k);
        float rr = ClSqrt(du * du + v * v);
        float turn = ClAtan2(du, v + 0.01f);   // 0 straight down, a quarter turn along the line
        sum += 2.0f * rr * root / lobes * ClExp(-rr / reach) * ClCos(lobes * turn + 6.2831853f * ClHash(seed, salt + k));
    }
    return sum;
}
// The slow swell the folds run out into: about one wave per peg gap, still there at the hem, which so waves in depth.
CL_FN float ClothSwell(float seed, float width, float u, float v)
{
    uint n = ClothPegs(width);
    float wave = n == 1u ? 2.0f * width : 0.85f * width / float(n - 1u);
    if (wave > 0.34f) wave = 0.5f * wave;
    float a = 0.55f * wave * ClSqrt(ClothSlack(seed)) / 3.14159f;
    return a * ClCos(6.2831853f * (u / wave + ClHash(seed, 43u) + 0.25f * v)) * ClSmooth(0.02f, 0.35f, v);
}

// ---- water ----------------------------------------------------------------------------------------------------------
// Hung washing drains: the top dries first and the water stands in the lowest part. v: metres below the line; front:
// 0..1 noise that breaks the edge. Returns the water content 0..1.
CL_FN float ClothDamp(ClothDye d, float v, float front)
{
    float edge = ClMix(1.0f, -0.05f, d.wet) + 0.22f * (front - 0.5f);
    return ClMix(0.45f, 1.0f, d.wet) * ClSmooth(edge - 0.05f, edge + 0.35f, v);
}
// Water between the fibres cuts the scattering, so the cloth darkens and lets more light through.
#define CLOTH_WET_ALBEDO 0.62f
// Share of the reflected colour that also passes through: thin cotton reflects about 0.75 and passes about 0.18.
#define CLOTH_THROUGH_DRY 0.24f
#define CLOTH_THROUGH_WET 0.38f

// ---- rug ------------------------------------------------------------------------------------------------------------
// Tekke carpet: rows of octagonal guls whose quarters alternate cream and orange, small crosses between them, on a
// madder field. sizeU, sizeV > 0: the rug's size, which centres the field and adds a navy guard and a cream border of
// lozenges; 0: the field alone runs on, as it does where a rug is folded over a rail.
CL_FN float3 ClothRug(float seed, float u, float v, float sizeU, float sizeV, float fp)
{
    float h = ClHash(seed, 11u), age = ClHash(seed, 12u);
    float3 field = ClMix3(float3(0.130f, 0.018f, 0.017f), float3(0.105f, 0.030f, 0.019f), h);
    field = ClMix3(field, float3(0.19f, 0.070f, 0.052f), 0.6f * age);
    float3 dark = float3(0.022f, 0.022f, 0.035f), cream = ClMix3(float3(0.46f, 0.38f, 0.26f), float3(0.32f, 0.26f, 0.185f), age);
    float3 orange = ClMix3(float3(0.25f, 0.090f, 0.032f), float3(0.22f, 0.11f, 0.055f), age);
    bool sized = sizeU > 0.3f && sizeV > 0.3f;

    // The lattice: guls 0.24 x 0.17 m apart, minor crosses at the half steps.
    float cu = 0.24f, cv = 0.17f;
    float gu = (sized ? u - 0.5f * sizeU : u) / cu, gv = (sized ? v - 0.5f * sizeV : v) / cv;
    float pu = (gu - TexFloor(gu + 0.5f)) * cu, pv = (gv - TexFloor(gv + 0.5f)) * cv;
    float au = ClAbs(pu), av = ClAbs(pv);
    float oct = ClMax(ClMax(au - 0.088f, av - 0.056f), (au * 0.55f + av - 0.078f) * 0.876f);
    float inner = ClMax(ClMax(au - 0.034f, av - 0.024f), (au * 0.7f + av - 0.036f) * 0.819f);
    float quarter = ClMix(1.0f - ClCover(pu, fp), ClCover(pu, fp), ClCover(pv, fp));   // 1 in two opposite quarters
    float mu = 0.5f * cu - au, mv = 0.5f * cv - av;
    float cross1 = ClMin(ClMax(mu - 0.030f, mv - 0.0045f), ClMax(mu - 0.0045f, mv - 0.026f));
    float lozenge = (mu * 0.7f + mv - 0.026f) * 0.819f;
    float3 c = field;
    c = ClMix3(c, dark, ClCover(ClMin(au, av) - 0.0015f, fp));   // the thin lines that join the guls, a Tekke habit
    c = ClMix3(c, dark, ClCover(ClAbs(lozenge) - 0.003f, fp));
    c = ClMix3(c, cream, 0.8f * ClCover(cross1, fp));
    c = ClMix3(c, dark, ClCover(oct, fp));
    c = ClMix3(c, ClMix3(orange, cream, quarter), ClCover(oct + 0.006f, fp));
    c = ClMix3(c, dark, ClCover(inner - 0.005f, fp));
    c = ClMix3(c, field, ClCover(inner, fp));
    c = ClMix3(c, cream, ClCover(ClMin(ClMax(au - 0.018f, av - 0.003f), ClMax(au - 0.003f, av - 0.014f)), fp));
    // Once a gul is only a few pixels wide the edges alias against each other: fade to the field's mean.
    float3 mean = float3(0.589f * field.x + 0.130f * dark.x + 0.154f * cream.x + 0.127f * orange.x,   // each colour's area
                         0.589f * field.y + 0.130f * dark.y + 0.154f * cream.y + 0.127f * orange.y,
                         0.589f * field.z + 0.130f * dark.z + 0.154f * cream.z + 0.127f * orange.z);
    c = ClMix3(c, mean, ClSmooth(0.03f, 0.10f, fp));

    if (sized)
    {
        float eu = ClMin(u, sizeU - u), ev = ClMin(v, sizeV - v);
        float e = ClMin(eu, ev), along = eu < ev ? v - 0.5f * sizeV : u - 0.5f * sizeU;
        float run = (eu < ev ? sizeV : sizeU) - 0.170f;            // corner to corner along the border's middle
        float step = run / (2.0f * TexFloor(run / 0.150f + 0.5f));   // an even count puts a lozenge in each corner
        float q = along / step;
        float a = ClAbs(q - TexFloor(q + 0.5f)) * step, b = ClAbs(e - 0.085f);
        float loz = (a + b - 0.027f) * 0.707f;
        float3 border = ClMix3(cream, dark, ClCover(loz, fp));
        border = ClMix3(border, field, ClCover(loz + 0.005f, fp));
        border = ClMix3(border, orange, ClCover(loz + 0.013f, fp));
        border = ClMix3(border, ClMix3(cream, field, 0.4f), ClSmooth(0.025f, 0.07f, fp));
        c = ClMix3(c, dark, ClCover(e - 0.140f, fp));
        c = ClMix3(c, field, ClCover(e - 0.131f, fp));
        c = ClMix3(c, border, ClCover(e - 0.120f, fp));
        c = ClMix3(c, field, ClCover(e - 0.050f, fp));
        c = ClMix3(c, dark, ClCover(e - 0.040f, fp));
        c = ClMix3(c, field, ClCover(e - 0.031f, fp));
    }
    return c;
}

// ---- everything that is not washing ---------------------------------------------------------------------------------
CL_FN float3 ClothPlain(uint kind, float seed)
{
    float a = ClHash(seed, 21u), b = ClHash(seed, 22u);
    if (kind == CLOTH_ROPE)   // cotton or sisal line gone grey, a few in dark steel wire
        return a < 0.8f ? ClMix3(float3(0.40f, 0.385f, 0.345f), float3(0.24f, 0.235f, 0.22f), b) : float3(0.12f, 0.12f, 0.12f);
    if (kind == CLOTH_TARP)   // proofed canvas: khaki, grey, weathered green
        return ClMix3(a < 0.4f ? float3(0.150f, 0.135f, 0.085f) : (a < 0.7f ? float3(0.175f, 0.175f, 0.165f) : float3(0.085f, 0.110f, 0.075f)),
                      float3(0.24f, 0.235f, 0.21f), 0.45f * b);
    if (kind == CLOTH_PEG)    // beech or birch, silvered outdoors
        return ClMix3(float3(0.40f, 0.285f, 0.165f), float3(0.245f, 0.225f, 0.195f), 0.35f + 0.6f * b);
    if (kind == CLOTH_PAPER) return ClMix3(float3(0.66f, 0.64f, 0.58f), float3(0.52f, 0.45f, 0.32f), b);
    if (kind == CLOTH_FLOWER) return ClMix3(float3(0.30f, 0.030f, 0.028f), float3(0.38f, 0.10f, 0.085f), b);
    if (kind == CLOTH_PAINTED)
        return a < 0.35f ? float3(0.50f, 0.49f, 0.45f) : (a < 0.6f ? float3(0.10f, 0.20f, 0.30f)
             : (a < 0.8f ? float3(0.10f, 0.19f, 0.10f) : float3(0.36f, 0.25f, 0.06f)));
    // refuse: grey polythene, sacking, kraft board, blackened rubber
    return ClMix3(a < 0.35f ? float3(0.145f, 0.145f, 0.150f) : (a < 0.6f ? float3(0.22f, 0.180f, 0.125f)
                : (a < 0.85f ? float3(0.24f, 0.165f, 0.095f) : float3(0.040f, 0.040f, 0.042f))),
                  float3(0.19f, 0.185f, 0.175f), 0.4f * b);
}

#ifdef __cplusplus
} // namespace sw
#endif
#endif

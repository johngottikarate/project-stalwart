// weathering.hlsli - reveal-threshold aging (one clock, g.age, against per-location thresholds),
// snow and wetness. Each effect computes a spatial threshold from noise + panel structure and
// becomes visible where age exceeds it, so raising age grows stains in correlated patches.
#ifndef STALWART_WEATHERING_HLSLI
#define STALWART_WEATHERING_HLSLI

// The selector and runoff support are also compiled by albedotest.
#ifdef __cplusplus
#include "shared/texset_shared.h"
namespace sw {
#define WALL_FN inline
#else
#include "lighting.hlsli"
#define WALL_FN
#endif

WALL_FN float PanelExposure(float seed)
{
    return float(TexHash(TexAsUint(seed) ^ 0x454cbe19u) & 255u) / 255.0f;
}

WALL_FN uint PanelScanSet(float exposure)
{
    // Save the more eroded scan for the most exposed old panels.
    return exposure > 0.86f ? TEXSET_PRECONCRETE : TEXSET_CONCRETE_006;
}

WALL_FN float PanelTone(float exposure, float age)
{
    // Distinct batches and exposure histories, centred on the measured face.
    return 1.0f + (exposure - 0.5f) * (0.18f + 0.14f * age);
}

WALL_FN float3 PanelScanMean(uint set)
{
    return set == TEXSET_PRECONCRETE ? float3(0.474941f, 0.341153f, 0.233269f)
                                    : float3(0.107922f, 0.083524f, 0.062028f);
}

WALL_FN float PanelScanContrast(uint set)
{
    return set == TEXSET_PRECONCRETE ? 0.34f : 0.52f;
}

WALL_FN ScanFrame PanelScanFrame(float seed, float across, float base, float width, float height)
{
    ScanFrame frame = ScanUvFrame(seed, SCAN_UPRIGHT);
    // The authored 3 x 2.8 m bays alternate mirror parity. Neighbours in that
    // lattice cannot share scan + orientation even if they choose the same scan.
    if (width > 2.99 && width < 3.01 && height > 2.79 && height < 2.81)
    {
        int bay = int(TexFloor((across + 0.5f * width) / 3.0f));
        int storey = int(TexFloor((base + 1.60f) / 2.8f));
        frame = ScanFrameOf(uint((bay + storey) & 1) * 4u, frame.ox, frame.oy);
    }
    return frame;
}

WALL_FN float PanelRunoff(float below, float reach)
{
    if (below <= 0.0f || below >= reach) return 0.0f;
    // Fade across the first 2 cm under the lip instead of making a hard strip.
    float enter = below < 0.02f ? below * 50.0f : 1.0f;
    float remain = 1.0f - below / reach;
    return enter * remain;
}

#undef WALL_FN
#ifdef __cplusplus
} // namespace sw
#else
#include "ppr_shared.h"   // mirrored puddles: HDR alpha tags and the disc test (coordinator contract)

// ---- tunables -------------------------------------------------------------------------
static const float ROOF_Y_MAIN        = 26.4;  // [block.main]: plinth 1.2 + 9 x 2.8 (see contract request)
static const float ROOF_Y_FAR         = 34.8;  // [block.far]:  plinth 1.2 + 12 x 2.8
static const float FAR_BLOCK_SPLIT_Z  = 47.5;  // z between the two blocks
static const float PUDDLE_COVER       = 0.42;  // fraction of the threshold range opened by wetness

struct PixelIn
{
    float3 wpos;
    float3 Ng;        // geometric normal
    float3 T;
    float3 B;
    float2 uv;        // metres
    float2 panelPos;
    float2 panelSize;
    float2 extra;
    float4 windowRect;
    float  panelHeight;
    float  seed;
    uint   flags;
    uint   material;
    float  ao;
};

// age reveal: 0 below threshold, 1 once age has passed it by `width`.
float Reveal(float threshold, float width)
{
    return smoothstep(threshold, threshold + width, g.age);
}

// Bump a shading normal from a height gradient given in metres along T/B.
float3 BumpNormal(float3 N, float3 T, float3 B, float2 dhduv, float strength)
{
    return normalize(N - strength * (dhduv.x * T + dhduv.y * B));
}

// ---- facade (VF_FACADE) ----------------------------------------------------------------
void ShadePanelScan(inout PixelIn pin, float tileMeters, out float3 alb, out float3 normal, out float3 arm)
{
    float across = dot(pin.wpos, pin.T) - pin.panelPos.x;
    float base = pin.wpos.y - pin.panelPos.y;
    ScanFrame frame = PanelScanFrame(pin.seed, across, base, pin.panelSize.x, pin.panelSize.y);
    float exposure = PanelExposure(pin.seed);
    uint set = PanelScanSet(exposure);
    float2 uv = ScanApply(frame, float2(pin.uv.x, -pin.uv.y) / max(tileMeters, 0.01));
    // Keep the existing panel tint calibrated to set 1. Centre each alternate
    // scan on that source mean, with a narrower contrast on cracked set 8.
    float3 scanMean = PanelScanMean(set);
    float contrast = PanelScanContrast(set);
    float3 scan = lerp(scanMean, TexSetAlbedo(set, uv), contrast);
    // Use only luminance detail from the scan. The material tint restores the
    // measured grey, while deposits supply the local colour.
    float grain = dot(scan / scanMean, float3(0.218, 0.714, 0.068));
    alb = float3(0.26738, 0.23665, 0.16052) * grain * PanelTone(exposure, g.age);
    normal = ScanNormal(frame, TexSetNormalMap(set, uv));
    normal.xy *= set == TEXSET_PRECONCRETE ? 0.20 : 0.26;
    arm = TexSetArm(set, uv);
    arm.g = lerp(0.82, arm.g, 0.48);
    arm.b = 0.0;
    float3 eye = pin.wpos - g.cameraPos;
    float nearHeight = 1.0 - smoothstep(144.0, 400.0, dot(eye, eye));
    float2 dx = ddx(uv), dy = ddy(uv);
    // Single-pixel pore relief has already filtered out at street distance.
    [branch] if (nearHeight > 0.0)
        pin.panelHeight = lerp(0.5, TexSetHeightMap(set).SampleGrad(sWrap, uv, dx, dy), nearHeight);
}

// Widths are in metres and each lane begins at an actual ledge or corner.
float FacadeLane(float offset, float below, float width, float reach)
{
    float spread = width * (0.65 + 0.35 * saturate(below));
    return (1.0 - smoothstep(spread * 0.27, spread, abs(offset))) * PanelRunoff(below, reach);
}

void ShadeFacadeMastic(PixelIn pin, out float3 alb, out float3 normal, out float3 arm)
{
    ScanFrame frame = ScanUvFrame(pin.seed, SCAN_UPRIGHT);
    float2 uv = ScanApply(frame, float2(pin.uv.x, -pin.uv.y) / 2.71);
    float3 scan = TexSetAlbedo(TEXSET_PRECONCRETE, uv) / PanelScanMean(TEXSET_PRECONCRETE);
    float grain = dot(scan, float3(0.218, 0.714, 0.068));
    float height = TexSetHeightMap(TEXSET_PRECONCRETE).Sample(sWrap, uv);
    float crack = 1.0 - smoothstep(0.22, 0.46, height);
    // Alternate batches of patch compound along the joint. Scan height breaks
    // up the patch edge and lets fissures remain dark beneath a thin repair.
    float2 patchUv = float2(pin.uv.x + pin.uv.y, pin.seed * 19.0);
    float repaired = HeightBlend(height, 0.54, saturate((VNoise(patchUv * 2.0) - 0.63) * 4.0), 0.5);
    alb = (0.72 + 0.28 * grain) * (1.0 - 0.42 * crack) * (1.0 + 0.30 * repaired);
    normal = ScanNormal(frame, TexSetNormalMap(TEXSET_PRECONCRETE, uv));
    normal.xy *= 0.28;
    arm = TexSetArm(TEXSET_PRECONCRETE, uv);
    arm.g = lerp(0.98, arm.g, 0.36);
    arm.b = 0;
}

void WeatherFacade(PixelIn pin, inout float3 albedo, inout float rough, inout float3 N)
{
    float2 p = pin.panelPos;
    float2 size = max(pin.panelSize, 0.2);
    float4 opening = pin.windowRect;
    float wet = saturate(g.wetness);
    float old = Reveal(0.12, 0.74);
    float side = min(p.x, size.x - p.x);
    float seamWidth = lerp(0.092, 0.027, saturate(p.y / size.y));
    float seam = max(1.0 - smoothstep(0.012, seamWidth, side),
                     0.72 * (1.0 - smoothstep(0.014, 0.105, p.y)));

    float exposure = PanelExposure(pin.seed);
    float windowRunoff = 0.0;
    if (opening.z > opening.x + 0.05 && opening.y > 0.10)
    {
        float below = opening.y - p.y;
        float span = opening.z - opening.x;
        float left = FacadeLane(p.x - opening.x, below, lerp(0.065, 0.15, exposure), 2.50);
        float right = FacadeLane(p.x - opening.z, below, lerp(0.065, 0.15, 1.0 - exposure), 2.20);
        float drip = FacadeLane(p.x - opening.x - span * lerp(0.24, 0.76, exposure),
                                below, 0.086, lerp(1.25, 2.45, exposure));
        float sill = smoothstep(opening.x - 0.025, opening.x + 0.05, p.x) *
                     (1.0 - smoothstep(opening.z - 0.05, opening.z + 0.025, p.x));
        windowRunoff = max(max(left, right), max(0.83 * drip, 0.43 * sill * PanelRunoff(below, 1.22)));
        // LoggiaCell records the actual slab above in the top of its opening.
        if (span > size.x * 0.83)
        {
            float underSlab = opening.w - p.y;
            float slabEnds = max(FacadeLane(p.x - opening.x, underSlab, 0.15, 2.5),
                                 FacadeLane(p.x - opening.z, underSlab, 0.12, 2.2));
            windowRunoff = max(windowRunoff, slabEnds);
        }
    }

    float roofY = pin.wpos.z > FAR_BLOCK_SPLIT_Z ? ROOF_Y_FAR : ROOF_Y_MAIN;
    float across = dot(pin.wpos, pin.T);
    float roofBay = floor(across / 1.45);
    float roofDrip = lerp(0.18, 0.82, PanelExposure(roofBay));
    float parapet = FacadeLane((frac(across / 1.45) - roofDrip) * 1.45, roofY - pin.wpos.y, 0.17, 3.8);
    float tide = lerp(0.18, 0.64, saturate(old * 0.75 + wet * 0.25));
    float rising = 1.0 - smoothstep(tide - 0.09, tide + 0.10, pin.extra.x);
    float salt = smoothstep(tide - 0.03, tide + 0.01, pin.extra.x) *
                 (1.0 - smoothstep(tide + 0.02, tide + 0.11, pin.extra.x));

    const float STREAK_STRENGTH = 0.55;
    const float RUNOFF_STRENGTH = 0.40;
    float history = 0.75 + 0.25 * saturate(old * 0.8 + wet * 0.2);
    float streakLoss = windowRunoff * STREAK_STRENGTH;
    float roofLoss = parapet * RUNOFF_STRENGTH;
    float seamLoss = 0.42 * seam;
    float dampLoss = 0.26 * rising;
    float loss = max(max(streakLoss, roofLoss), max(seamLoss, dampLoss)) * history;
#ifdef STALWART_PANEL_SCAN_HOOK
    float baseHeight = pin.panelHeight;
#else
    float baseHeight = 0.5;
#endif
    // Apply the same peak loss at distance; at close range, the deposit
    // first occupies low points in the scanned surface.
    float deposit = HeightBlend(baseHeight, 0.5, saturate(loss / STREAK_STRENGTH), 0.52);
    albedo *= 1.0 - STREAK_STRENGTH * deposit * float3(0.99, 1.01, 1.03);
    albedo *= lerp(1.0, 1.055, salt * old * (1.0 - wet));
    rough = lerp(rough, lerp(0.91, 0.66, wet), deposit * 0.42);
}

// Milder generic grime for cast concrete and non-facade panel surfaces.
void WeatherGenericConcrete(PixelIn pin, inout float3 albedo, inout float rough)
{
    float2 uv = pin.uv;
    float vert = 1.0 - abs(pin.Ng.y);
    float colN = VNoise(float2(uv.x * 3.1, 1.3));
    float sn = VNoise(float2(uv.x * 17.0, uv.y * 0.35));
    float streak = vert * smoothstep(0.45, 0.85, sn) * Reveal(0.3 + 0.4 * (1.0 - colN), 0.3);
    albedo *= lerp(float3(1, 1, 1), float3(0.68, 0.66, 0.63), streak * 0.5);
    float blotch = Fbm(pin.wpos.xz * 0.35 + pin.wpos.y * 0.2, 3);
    albedo *= lerp(0.86, 1.04, blotch);
    float hgt = pin.wpos.y;
    float dampM = (1.0 - smoothstep(0.15, 0.7, hgt)) * Reveal(0.25 + 0.3 * VNoise(uv * 1.3), 0.3) * vert;
    albedo *= lerp(1.0, 0.7, dampM);
    rough *= lerp(1.0, 0.85, dampM);
}

// ---- painted wooden window frame -------------------------------------------------------
void ShadeFrame(PixelIn pin, float3 texAlbedo, inout float3 albedo, inout float rough, inout float metal)
{
    float pick = HashF(pin.seed + 0.123);
    float3 paint = pick < 0.5 ? float3(0.60, 0.59, 0.55)      // faded white enamel
                 : pick < 0.82 ? float3(0.20, 0.12, 0.075)    // brown varnish/paint
                 : float3(0.30, 0.28, 0.25);                  // bare grey weathered wood
    float3 bare = float3(0.27, 0.245, 0.21);
    float grain = clamp(Luma(texAlbedo) / 0.18, 0.55, 1.5);
    float n = Fbm(pin.uv * float2(9.0, 9.0) + pin.seed * 40.0, 4);
    float peel = smoothstep(0.0, 0.03, n - (1.0 - 0.55 * g.age)) * (pick < 0.82 ? 1.0 : 0.0);
    float3 base = pick < 0.82 ? paint : bare * lerp(0.9, 1.15, HashF(pin.seed + 0.9));
    albedo = lerp(base * lerp(0.9, 1.1, grain), bare * grain, peel);
    // grime in the lower rail
    albedo *= lerp(0.85, 1.0, saturate(pin.uv.y * 0.5 + VNoise(pin.uv * 13.0)));
    rough = lerp(pick < 0.82 ? 0.55 : 0.85, 0.9, peel);
    metal = 0.0;
}

// ---- bark (MAT_BARK) ------------------------------------------------------------------
// Procedural stem bark on the material's flat measured albedo ([material.bark] albedo, birch 0.22-0.55, Juola et al.
// 2020). uv is metres: x around the stem (MeshBuilder::Tube arc length), y along it. Two cell layers whose coverage is
// known in closed form, so the pattern's mean is a constant and dividing by it keeps the configured albedo exact:
//   lenticels: thin dark dashes across the stem, one chance in two per 6 x 2.2 cm cell, length 0.3-0.9 of the cell,
//              4 mm tall: mean coverage 0.5 * 0.6 * 0.18 = 0.054 at BARK_LENTICEL;
//   rhytidome: dark, ragged, wider-than-tall scars (branch scars, cracks), one chance in BARK_PATCH_CHANCE per
//              22 x 30 cm cell, half-axes 0.25-0.45 x 0.12-0.30 of the cell, edge broken by value noise: mean factor
//              0.9683 (Monte Carlo of exactly this code, 600k samples; 0.9691 without the noise, in closed form).
// Each layer fades to its own mean once its feature is under a pixel, so distant trees keep the same brightness.
static const float BARK_LENTICEL     = 0.25;   // albedo factor inside a lenticel
static const float BARK_PATCH        = 0.30;   // albedo factor inside a dark scar
static const float BARK_PATCH_CHANCE = 0.30;
static const float BARK_LENTICEL_MEAN = 1.0 - 0.054 * (1.0 - BARK_LENTICEL);  // 0.9595
static const float BARK_PATCH_MEAN    = 0.9683;   // see above

void ShadeBark(PixelIn pin, inout float3 albedo, inout float rough, float3 V)
{
    // pixel footprint in metres (60 degree vertical field of view; stretched at grazing angles)
    float foot = length(pin.wpos - g.cameraPos) * 1.15 / max(g.screenSize.y, 1.0) / max(abs(dot(pin.Ng, V)), 0.25);

    float2 q = pin.uv / float2(0.06, 0.022);
    int2 c = int2(floor(q));
    float2 f = q - floor(q);
    float halfLen = lerp(0.15, 0.45, Hash2i(c + int2(5, 911)));
    float2 ctr = float2(lerp(halfLen, 1.0 - halfLen, Hash2i(c + int2(77, 3))), lerp(0.2, 0.8, Hash2i(c + int2(13, 57))));
    float dl = max(abs(f.x - ctr.x) / halfLen, abs(f.y - ctr.y) / 0.09);
    float len = (Hash2i(c + int2(311, 17)) < 0.5 ? 1.0 : 0.0) * (1.0 - smoothstep(0.85, 1.15, dl));
    float lent = lerp(lerp(1.0, BARK_LENTICEL, len), BARK_LENTICEL_MEAN, saturate((foot - 0.002) / 0.006));

    float2 r = pin.uv / float2(0.22, 0.30) + 0.37;
    int2 d = int2(floor(r));
    float2 h = r - floor(r);
    float2 ax = float2(lerp(0.25, 0.45, Hash2i(d + int2(41, 7))), lerp(0.12, 0.30, Hash2i(d + int2(3, 133))));
    float2 mid = float2(lerp(ax.x, 1.0 - ax.x, Hash2i(d + int2(19, 29))), lerp(ax.y, 1.0 - ax.y, Hash2i(d + int2(61, 2))));
    float dd = abs(h.x - mid.x) / ax.x + abs(h.y - mid.y) / ax.y + 0.6 * (VNoise(h * float2(9.0, 5.0) + float2(d) * 3.1) - 0.5);
    float scar = (Hash2i(d + int2(7, 401)) < BARK_PATCH_CHANCE ? 1.0 : 0.0) * (1.0 - smoothstep(0.9, 1.1, dd));
    float scarF = lerp(lerp(1.0, BARK_PATCH, scar), BARK_PATCH_MEAN, saturate((foot - 0.02) / 0.05));

    // papery sheen variation along the stem and per tree; both average to 1
    float sheet = lerp(0.92, 1.08, VNoise(pin.uv * float2(4.0, 1.5)));
    float tree = lerp(0.88, 1.12, HashF(pin.seed + 0.71));
    albedo *= sheet * tree * (lent / BARK_LENTICEL_MEAN) * (scarF / BARK_PATCH_MEAN);
    rough = lerp(rough, 1.0, saturate(len + scar));
}

// ---- snow: shaders/snow.hlsli (ApplySnow) ------------------------------------------------
#include "snow.hlsli"

// ---- wetness ---------------------------------------------------------------------------
float Porosity(uint mat)
{
    if (mat == MAT_RUST_METAL || mat == MAT_FRAME) return 0.35;
    if (mat == MAT_SEALANT || mat == MAT_PAINTED_METAL || mat == MAT_GLASS) return 0.0;
    return 1.0;
}

// Two interfaces once it is wet (Jensen et al. 1999, "Rendering of wet materials"): water in the pores darkens a porous
// surface and smooths its grain a little, and the water film on top is a second, smooth interface (f0 0.02) with its
// own flatter normal. The film is the sharp lobe that mirrors a street lamp as a streak; the grain under it keeps the
// broad lobe, so damp asphalt shows both a tight reflection and a wide glow around it.
static const float WET_FILM_ROUGH_DAMP = 0.22;  // film that only wets the grain (walls, thin damp patches)
static const float WET_FILM_ROUGH_FULL = 0.09;  // continuous film on flat ground at full wetness
static const float WATER_ROUGH         = 0.02;  // standing water, ripples come from the normal
void ApplyWetness(PixelIn pin, inout Surface s, float snow, float cavity)
{
    if (g.wetness <= 0.0) return;
    float up = smoothstep(0.3, 0.9, pin.Ng.y);
    float wet = g.wetness * lerp(0.25, 1.0, up) * (1.0 - snow);
    float por = Porosity(pin.material);
    s.albedo *= lerp(1.0, 0.62, wet * por);
    s.rough = lerp(s.rough, s.rough * lerp(0.92, 0.8, up), wet * por);

    // the film: continuous on flat ground and on sealed paint (water sheets and beads), patchy on walls
    float film = wet * lerp(0.45, 1.0, up) * lerp(1.0, 0.8, por);
    float filmRough = lerp(WET_FILM_ROUGH_DAMP, WET_FILM_ROUGH_FULL, saturate(wet * up));
    float3 filmN = normalize(lerp(s.N, pin.Ng, 0.5 * up));   // water levels the bumps it covers
    s.coatRough = lerp(s.coatRough, filmRough, film * (1.0 - s.coat));
    s.coatF0 = lerp(s.coatF0, 0.02, film * (1.0 - s.coat));
    s.coatN = normalize(lerp(s.coat > 0.0 ? s.coatN : filmN, filmN, film));
    s.coat = max(s.coat, film);

    if (pin.material == MAT_ASPHALT || pin.material == MAT_DIRT)
    {
        float2 xz = pin.wpos.xz;
        float pn = Fbm(xz * 0.11 + 2.0, 3) * 0.72 + Fbm(xz * 0.85, 2) * 0.2 + cavity * 0.16;
        float thr = 1.0 - g.wetness * PUDDLE_COVER;
        float edge = smoothstep(thr - 0.05, thr, pn);
        float puddle = smoothstep(thr, thr + 0.025, pn) * (1.0 - snow);
        // damp ring around the water: darker, the film closes up
        s.albedo *= lerp(1.0, 0.8, edge * (1.0 - snow));
        s.coatRough = lerp(s.coatRough, WET_FILM_ROUGH_FULL, edge);
        // standing water: the asphalt under it is dark and its own reflection is lost in the water (f0 to 0)
        s.albedo = lerp(s.albedo, s.albedo * 0.35, puddle);
        s.f0 = lerp(s.f0, 0.0, puddle);
        float rip = VNoise(xz * 9.0 + g.time * 0.3) - 0.5;
        float3 nWater = normalize(pin.Ng + float3(rip, 0, -rip) * 0.015);
        s.coat = lerp(s.coat, 1.0, puddle);
        s.coatRough = lerp(s.coatRough, WATER_ROUGH, puddle);
        s.coatN = normalize(lerp(s.coatN, nWater, puddle));
    }
}

// ---- per-material specular (specular track; sources in docs/agent-reports/specular.md) ----------------------------
static const float GLAZE_F0      = 0.045;  // glazed ceramic and vitreous enamel: glass, n about 1.53
static const float GLAZE_HAZE_F0 = 0.012;  // the body's broad haze under the glaze (orange peel, crazing)
static const float GLAZE_HAZE_ROUGH = 0.45;
static const float ICE_F0        = 0.018;  // n 1.31

// Sets the specular model of a surface after its material shading: glaze as a sharp coat over a broad haze, sheen for
// cloth, the edge tint of metals, water and ice. Called by scene.hlsl before snow and wetness (which add the film).
void MaterialSpecular(PixelIn pin, inout Surface s, float3 V)
{
    uint m = pin.material;
    if (m == MAT_TILE || m == MAT_ENAMEL)
    {   // glazed where the material shading left it smooth; grout and enamel chips (rough) are bare body
        float glaze = saturate((0.5 - s.rough) / 0.3);
        s.coat = glaze;
        s.coatF0 = GLAZE_F0;
        s.coatRough = max(s.rough, 0.03);
        s.coatN = s.N;
        s.f0 = lerp(s.f0, GLAZE_HAZE_F0, glaze);
        s.rough = lerp(s.rough, GLAZE_HAZE_ROUGH, glaze);
    }
    else if (m == MAT_FABRIC || m == MAT_CLOTH)
    {   // fibres: grazing sheen, no microfacet highlight. Pile (carpet) is the most velvet-like.
        int pat = int(floor(saturate(pin.seed) * 16.0));
        float w = 0.4, r = 0.5;
        if (m == MAT_FABRIC)
        {
            if (pat == 2)      { w = 0.9; r = 0.35; }   // knotted pile carpet
            else if (pat == 4) { w = 0.5; r = 0.55; }   // boucle upholstery
            else if (pat == 3) { w = 0.3; r = 0.65; }   // printed cotton
        }
        else { w = 0.35; r = 0.6; }                     // laundry, tarps
        s.sheen = w;
        s.sheenRough = r;
        s.f0 = 0.0;
    }
    else if (s.metal > 0.0)
    {   // aluminium, steel and chrome dip slightly before the grazing white; brass and bronze much less
        float3 a = s.albedo;
        float sat = max(a.r, max(a.g, a.b)) - min(a.r, min(a.g, a.b));
        s.edgeTint = lerp(float3(0.9, 0.9, 0.92), float3(0.98, 0.97, 0.95), saturate(sat * 2.5));
        s.rough = max(s.rough, 0.06);
    }
    else if (m == MAT_SNOW)
    {
        int kind = (int)round(pin.extra.y);
        if (kind == 2)
        {   // standing water in a settled dip: the water surface is the reflector
            s.coat = 1.0; s.coatF0 = 0.02; s.coatRough = WATER_ROUGH; s.coatN = s.N;
            s.f0 = 0.0; s.rough = 0.6; s.N = pin.Ng;
        }
        else if (kind == 3)
            s.f0 = ICE_F0;
    }
}

// ---- mirrored puddles: the active disc's standing water (docs/design/puddles-ppr.md) ------------------------------
// While PPR is on, the selected street water disc is still water: the authored horizontal normal, no ripple and no
// normal-variance widening, so the opaque pass, the encoded weight and the resolve evaluate the same sky.
static const float3 STILL_WATER_N = float3(0, 1, 0);
static const float  STILL_WATER_F0 = 0.02;     // the standing-water coat of MaterialSpecular (n 1.33)
// Water level tolerance of the receiver test (m). Interpolated world height on the flat disc is good to about 1e-5 m;
// the settled dip under it lies at least 1.35 cm lower (0.45 x the shallowest 3 cm dip, street_plan.cpp).
static const float  PPR_WATER_LEVEL_TOL = 0.002;

// The active disc's standing water: street water (MAT_SNOW kind 2) on g.ppr.planeDisc. False while PPR is off.
bool PprReceiver(PixelIn pin)
{
    if (g.ppr.pprGrid.w == 0u || pin.material != MAT_SNOW || (int)round(pin.extra.y) != 2) return false;
    float4 d = g.ppr.planeDisc;
    return PprOnDisc(pin.wpos.x, pin.wpos.y, pin.wpos.z, d.x, d.y, d.z, d.w, PPR_WATER_LEVEL_TOL);
}

// Makes a receiver's coat still water (after MaterialSpecular and ApplyWetness, before ShadeLit).
void StillWater(inout Surface s)
{
    s.coatN = STILL_WATER_N;
    s.specAA = 0.0;
}

// The sky the still water mirrors toward V: what the resolve subtracts where it has a reflection. It depends on V
// alone, so the resolve repeats it from the reconstructed position (same mip convention as AmbientLight).
float3 StillWaterSky(float3 V)
{
    return CoatSkyReflection(STILL_WATER_N, STILL_WATER_F0, WATER_ROUGH, 1.0, 0.0, 1.0, V, STILL_WATER_N, SkyMipCount()).env;
}

// The composite weight of a receiver: the share of StillWaterSky in the final pixel, i.e. AmbientLight's coat term
// (Fresnel x coverage x horizon x skyline x occlusion) times the camera leg's fog transmittance. It goes to 0 with
// the coat's coverage, so no reflection can appear where the water is not drawn.
float PprWaterWeight(Surface s, float3 V, float3 Ngeo, float fogTrans)
{
    CoatSky c = CoatSkyReflection(s.coatN, s.coatF0, s.coatRough, s.coat, s.specAA, s.occl, V, Ngeo, SkyMipCount());
    return c.E.x * c.k * fogTrans;
}

#endif // HLSL
#endif

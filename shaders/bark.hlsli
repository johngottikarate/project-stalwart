// bark.hlsli - tree bark and the snow on it (scenery track; contract and the grain rule: src/shared/bark_shared.h).
// Included by weathering.hlsli after snow.hlsli (SnowSample, SnowGlints). HLSL only.
//
// ShadeBark: every species is a blend of smooth bark and the furrowed bark scan (TEXSET_BARK). The blend is decided by the
//   scan's own height map (HeightBlend): as bark ages it first cracks along the furrows, so the dark cracks appear in
//   the smooth bark before the ridges do, and no straight line separates a birch's white stem from its black foot.
//   The scan is read through BarkScanUv, turned to the stem's grain; its normal goes back through the transpose of the
//   same map, so the shading relief lies on the furrows the geometry raises.
// BarkSnow: replaces ApplySnow for MAT_BARK (scene.hlsl). Caps on limbs and in forks (BarkSnowCap), and one band up the
//   windward side of each stem (BarkSnowBand), a dusting that fills the bark's furrows and leaves its ridges bare.
#ifndef STALWART_BARK_HLSLI
#define STALWART_BARK_HLSLI
#include "bark_shared.h"

// Pixel footprint (m) on the bark, stretched at grazing angles.
float BarkFootprint(PixelIn pin, float3 V)
{
    return length(pin.wpos - g.cameraPos) * 1.15 / max(g.screenSize.y, 1.0) / max(abs(dot(pin.Ng, V)), 0.25);
}

// ---- birch's white bark --------------------------------------------------------------------------------------------
// uv in metres round and along the stem, period = its circumference there (cells are whole numbers round the stem, so the
// marks do not break at the seam). Two layers with a known mean coverage; each fades to it below a pixel.
//   lenticels: thin dashes across the stem in cells of about 8 x 2.6 cm; crowded in some places, missing in others, of
//              every length and darkness, and each column of cells starts at its own height
//   diamonds : the black rhombic cracks, two chances in five per cell of about 22 x 30 cm. Returned as a furrow mask, so the
//              scan breaks their edges and fills them; not multiplied into the white
static const float BARK_LENTICEL       = 0.35;    // albedo factor inside a lenticel
static const float BARK_LENTICEL_SHARE = 0.026;   // mean cover: 0.4 chance x 0.56 length x 0.17 height x 0.7 darkness
static const float BARK_DIAMOND_CHANCE = 0.40;
static const float BARK_DIAMOND_SHARE  = 0.060;   // mean cover (0.40 x 2 x 0.35 x 0.21 of the cell)

int2 BarkWrapCell(int2 c, int cols) { return int2(((c.x % cols) + cols) % cols, c.y); }

float BirchLenticels(float2 uv, float period, float foot, float crowd)
{
    int cols = max(int(round(period / 0.08)), 1);
    float2 q = uv / float2(period / cols, 0.026);
    int col = BarkWrapCell(int2(floor(q)), cols).x;
    q.y += 7.0 * Hash2i(int2(col, 523));
    float2 f = frac(q);
    int2 c = int2(col, int(floor(q.y)));
    float halfLen = lerp(0.08, 0.48, Hash2i(c + int2(5, 911)));
    float2 ctr = float2(lerp(halfLen, 1.0 - halfLen, Hash2i(c + int2(77, 3))), lerp(0.2, 0.8, Hash2i(c + int2(13, 57))));
    float d = max(abs(f.x - ctr.x) / halfLen, abs(f.y - ctr.y) / lerp(0.05, 0.12, Hash2i(c + int2(59, 83))));
    float len = (Hash2i(c + int2(311, 17)) < crowd ? 1.0 : 0.0) * lerp(0.4, 1.0, Hash2i(c + int2(23, 401))) * (1.0 - smoothstep(0.7, 1.2, d));
    return lerp(len, BARK_LENTICEL_SHARE, saturate((foot - 0.002) / 0.006));
}

float BirchDiamonds(float2 uv, float period, float foot, float rough)
{
    int cols = max(int(round(period / 0.22)), 1);
    float2 r = uv / float2(period / cols, 0.30) + float2(0.0, 0.37);
    float2 h = frac(r);
    int2 d = BarkWrapCell(int2(floor(r)), cols);
    float2 ax = float2(lerp(0.25, 0.45, Hash2i(d + int2(41, 7))), lerp(0.12, 0.30, Hash2i(d + int2(3, 133))));
    float2 mid = float2(lerp(ax.x, 1.0 - ax.x, Hash2i(d + int2(19, 29))), lerp(ax.y, 1.0 - ax.y, Hash2i(d + int2(61, 2))));
    float dd = abs(h.x - mid.x) / ax.x + abs(h.y - mid.y) / ax.y + rough;
    float scar = (Hash2i(d + int2(7, 401)) < BARK_DIAMOND_CHANCE ? 1.0 : 0.0) * (1.0 - smoothstep(0.45, 1.25, dd));
    return lerp(scar, BARK_DIAMOND_SHARE, saturate((foot - 0.02) / 0.05));
}

// albedo arrives as the material's flat colour ([material.bark]: birch's white bark). relief: the furrowed share x the
// scan's height above its mean (0 on smooth bark), for BarkSnow.
void ShadeBark(PixelIn pin, inout float3 albedo, inout float rough, inout float occl, inout float3 N, float3 V, out float2 relief)
{
    int species = int(pin.panelSize.x + 0.5);
    float radius = pin.panelPos.x;
    float height = pin.extra.x;
    float foot = BarkFootprint(pin, V);
    relief = 0.0;
    float tree = lerp(0.88, 1.12, HashF(pin.seed + 0.71));   // per tree; averages 1
    if (species == BARK_STALK || radius <= 0.0)
    {
        albedo = BarkSmoothAlbedo(BARK_STALK, true) * tree;
        rough = 0.8;
        return;
    }
    float period = 6.2831853 * pin.panelSize.y;

    // the scan, on the stem's grain (gradients from the unwrapped uv, so the turn's end leaves no mip seam)
    float2 suv = BarkScanUv(pin.uv.x / period, pin.uv.y, pin.windowRect, pin.seed);
    float2 dx = ddx(suv), dy = ddy(suv);
    float mask = BarkFurrowMask(species, pin.seed, height, radius, pin.wpos);
    float3 young = BarkSmoothAlbedo(species, false);
    float smoothRough = 0.72;
    float white = 0.0;
    float hs = BARK_SCAN_HMEAN;
    bool scan = mask > 0.0 || (species == BARK_BIRCH && radius > 0.035);
    if (scan) hs = TexSetHeightMap(TEXSET_BARK).SampleGrad(sWrap, suv, dx, dy);

    if (species == BARK_BIRCH)
    {
        // White on the stem and the big limbs; shoots are red-brown until the white bark forms at about 3 cm thickness.
        white = smoothstep(0.012, 0.030, radius);
        float sheet = lerp(0.90, 1.10, BarkNoise(pin.wpos.x * 5.0, pin.wpos.y * 1.7, pin.wpos.z * 5.0));
        // Paper in thin sheets: bands across the stem, a finger to a hand high.
        sheet *= lerp(0.86, 1.14, BarkNoise(pin.wpos.x * 3.5, pin.wpos.y * 26.0, pin.wpos.z * 3.5));
        float crowd = 0.8 * BarkNoise(pin.wpos.x * 6.0 + 3.0, pin.wpos.y * 5.0, pin.wpos.z * 6.0);
        float len = BirchLenticels(pin.uv, period, foot, crowd) * smoothstep(0.02, 0.05, radius);
        float3 paper = albedo * sheet * lerp(1.0, BARK_LENTICEL, len) / lerp(1.0, BARK_LENTICEL, BARK_LENTICEL_SHARE);
        young = lerp(young, paper, white);
        smoothRough = lerp(0.72, 0.62, white);
        float dia = BirchDiamonds(pin.uv, period, foot, 1.6 * (hs - BARK_SCAN_HMEAN)) * smoothstep(0.035, 0.07, radius);
        mask = max(mask, 0.85 * dia);
    }
    else
    {
        // From limb to shoot: thinner is younger. A faint mottling, as wide as a hand, so a limb is not one flat tone.
        young = lerp(BarkSmoothAlbedo(species, true), young, smoothstep(0.012, 0.040, radius));
        young *= lerp(0.84, 1.16, BarkNoise(pin.wpos.x * 7.0, pin.wpos.y * 4.0, pin.wpos.z * 7.0));
    }

    float3 col = young;
    rough = smoothRough;
    if (scan && mask > 0.0)
    {
        // Cracks first: the furrowed layer wins where the scan is deep.
        // On a limb the furrows open slowly with its girth (low contrast: no line where bark begins); birch's foot is crisper.
        float f = HeightBlend(0.35, 1.0 - hs, mask, species == BARK_BIRCH ? 2.2 : 0.9);
        float3 a = TexSetMap(TEXSET_BARK, TEXMAP_ALBEDO).SampleGrad(sWrap, suv, dx, dy).rgb;
        float2 ar = TexSetMap(TEXSET_BARK, TEXMAP_ARM).SampleGrad(sWrap, suv, dx, dy).rg;
        float3 n = TexSetNormalMapGrad(TEXSET_BARK, suv, dx, dy);
        // The scan gives the variation (its colour half greyed: city bark is sooty), the species the level.
        float3 rel = a / float3(BARK_SCAN_MEAN_R, BARK_SCAN_MEAN_G, BARK_SCAN_MEAN_B);
        rel = lerp(Luma(a) / BARK_SCAN_LUM, rel, 0.55);
        float3 old = BarkFurrowAlbedo(species) * rel;
        // Green algae on the damp side away from the weak winter sun, low on the trunk.
        float damp = saturate(-pin.Ng.x * g.sunDir.x - pin.Ng.z * g.sunDir.z) * (1.0 - smoothstep(0.6, 3.0, height));
        damp *= smoothstep(0.35, 0.75, BarkNoise(pin.wpos.x * 3.0, pin.wpos.y * 1.6 + 9.0, pin.wpos.z * 3.0));
        old = lerp(old, Luma(old) * float3(0.92, 1.08, 0.62), 0.55 * damp);
        col = lerp(young, old, f);
        rough = lerp(smoothRough, saturate(0.55 + 0.5 * ar.g), f);
        occl *= lerp(1.0, ar.r, f);
        float2 slope = BarkSurfaceSlope(n.xy / max(n.z, 0.2), radius, pin.windowRect) * f;
        N = normalize(pin.Ng + pin.T * slope.x + pin.B * slope.y);
        relief = float2(f, hs);
    }
    albedo = saturate(col * tree);
}

// Snow on bark; returns the cover for ApplyWetness. relief from ShadeBark.
float BarkSnow(PixelIn pin, inout Surface s, float2 relief)
{
    float radius = pin.panelPos.x;
    if (g.snowAmount <= 0.0 || radius <= 0.0 || (pin.flags & VF_NO_SNOW) != 0u) return 0.0;
    float height = pin.extra.x;
    float cap = BarkSnowCap(pin.Ng, pin.panelPos.y, radius, height, pin.wpos, g.snowAmount);
    float band = BarkSnowBand(pin.Ng, radius, height, pin.wpos, pin.seed, g.snowAmount);
    if (cap <= 0.0 && band <= 0.0) return 0.0;
    // One projection for limbs and trunk: across the wind, and up or along it. No seam round the stem.
    float2 m = float2(pin.wpos.x * SCENE_WIND_TO_Z - pin.wpos.z * SCENE_WIND_TO_X,
                      pin.wpos.y + pin.wpos.x * SCENE_WIND_TO_X + pin.wpos.z * SCENE_WIND_TO_Z);
    SnowScan a = SnowSample(TEXSET_SNOW_02, ScanUvFrame(pin.seed + 0.31, SCAN_ALL), m, SNOW_MEAN_02);
    // The bark's height under the snow: the scan's where it is furrowed, a fine grain where it is smooth. The grain also
    // keeps the crust's edge crumbly. Flanks that face the wind fill before those in its lee.
    float fine = BarkNoise(pin.wpos.x * 70.0, pin.wpos.y * 45.0, pin.wpos.z * 70.0);
    float bark = lerp(0.25 + 0.5 * fine, relief.y + 0.10 * (fine - 0.5), relief.x);
    bark -= 0.10 * relief.x * dot(s.N - pin.Ng, float3(-SCENE_WIND_TO_X, 0.4, -SCENE_WIND_TO_Z));
    float crust = BarkSnowFill(band, bark);
    float cushion = HeightBlend(0.5, a.h, cap, 3.0);
    float snow = max(cushion, 0.86 * crust);
    if (snow <= 0.0) return 0.0;
    float deep = cushion >= crust ? smoothstep(0.25, 0.85, cap) : 0.75 * smoothstep(0.2, 0.9, band);   // 0: wet grey rim
    float3 col = a.alb * SNOW_ALB_LEDGE * float3(0.97, 0.99, 1.02) * lerp(0.68, 1.0, deep);
    s.albedo = lerp(s.albedo, saturate(col), snow);
    s.rough = lerp(s.rough, lerp(0.5, a.rough, deep), snow);
    // A cushion has its own surface; the crust is thin, and the bark's ridges and furrows still shape it.
    s.N = normalize(lerp(s.N, SnowTangentNormal(pin, a.n, 0.8), snow * lerp(0.35, 1.0, cushion)));
    s.occl = lerp(s.occl, saturate(pin.ao), snow * lerp(0.5, 1.0, cushion));
    float thin = 1.0 - deep;
    SnowGlints(pin, s, s.N, snow * (1.0 - thin));
    return snow;
}
#endif

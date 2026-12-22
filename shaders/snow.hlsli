// snow.hlsli - snow from the scans (shading track; docs/agent-reports/shading.md "Snow", tools/snowtest.cpp).
//
// Every outdoor surface goes through ApplySnow (scene.hlsl), which handles three cases:
//   - plough banks and corner piles (MAT_SNOW, extra.y = 0; street_build.cpp builds the shape): old snow from the scans,
//     snow_02 (soft, rippled) where it lies undisturbed and snow_03 (trampled, clumped) where the plough and the road
//     worked it, blended by their own height maps (HeightBlend). Grit settles in the hollows first, thrown up from the
//     road (panelPos.x) and at the foot (panelPos.y = height above the ground), where the bank sits in its own slush;
//   - the ground around a store (MAT_DIRT / MAT_ASPHALT with extra.y > 0: scenery.cpp's slush mask): slush that
//     fills the ground scan's low spots first, a darker wet band past it and crumbs on the snow scan's high points;
//   - snow lying on everything else (ledges, canopies, roofs, lawns, cars): coverage from isotropic noise and the
//     surface's own AO, then HeightBlend against the surface's own scan, so snow fills joints and hollows first.
// Sparse crystal glints sit on every snowy surface: tiny mirror facets in a world-space cell grid whose cell follows
// the pixel footprint, carried by the Surface's coat layer, so they twinkle as the camera moves and hold still on a
// still camera. Albedos: Wikipedia "Albedo" (fresh snow 0.8-0.9, melting snow about 0.4, dirty snow down to 0.2;
// Markvart, Perovich) set the targets below for snow two to three weeks old in a courtyard.
//
// Part 1 is plain scalar code that tools/snowtest.cpp also compiles as C++ (after shared/texset_shared.h, inside
// namespace sw), so the tests run the same functions the GPU does. Part 2 is HLSL only.
#ifndef STALWART_SNOW_HLSLI
#define STALWART_SNOW_HLSLI

// ================================================================== part 1: shared with tools/snowtest.cpp
#ifdef __cplusplus
#define SNOW_FN inline
SNOW_FN float SnowFloor(float x) { return std::floor(x); }
SNOW_FN float SnowCos(float x) { return std::cos(x); }
SNOW_FN float SnowSin(float x) { return std::sin(x); }
SNOW_FN float SnowSqrt(float x) { return std::sqrt(x); }
SNOW_FN float SnowLog2(float x) { return std::log2(x); }
SNOW_FN uint SnowU(float f) { return static_cast<uint>(static_cast<int>(f)); }
SNOW_FN float SnowF(uint u) { return static_cast<float>(u); }
#define SNOW_OUT float&
#else
#define SNOW_FN
float SnowFloor(float x) { return floor(x); }
float SnowCos(float x) { return cos(x); }
float SnowSin(float x) { return sin(x); }
float SnowSqrt(float x) { return sqrt(x); }
float SnowLog2(float x) { return log2(x); }
uint SnowU(float f) { return uint(int(f)); }
float SnowF(uint u) { return float(u); }
#define SNOW_OUT out float
#endif

// Linear luminance means of the scans' diffuse maps (snowtest decodes the PNGs and checks these within 2 %), so a scan
// is used for its variation and the albedo comes from the targets.
#define SNOW_MEAN_02  0.380f    // snow_02_diff_2k.png
#define SNOW_MEAN_03  0.358f    // snow_03_diff_2k.png
#define SNOW_MEAN_AS  0.204f    // asphalt_snow_diff_2k.png
#define SNOW_TILE     2.0f     // metres per repeat of the snow scans (Poly Haven: 2000 x 2000 mm)
// Albedo targets (luminance).
#define SNOW_ALB_LEDGE 0.72f   // snow on ledges and roofs: old but untouched, a little soot
#define SNOW_ALB_BANK  0.58f   // the top of a bank after weeks: sintered, sooty
#define SNOW_ALB_WORN  0.46f   // worked, packed snow on the road side (melting snow ~0.4)
#define SNOW_ALB_GRIT  0.22f   // grit and slush at the road and the foot (dirty snow, ~0.2)

// 2D simplex noise (Gustavson 2005) with a continuous random gradient direction per lattice point, so it has no
// preferred direction; value -1..1. The hash is TexHash (texset_shared.h): CPU and GPU agree exactly.
SNOW_FN float SnowGradDot(uint h, float x, float y)
{
    const float a = SnowF(h >> 8u) * (6.2831853f / 16777216.0f);
    return SnowCos(a) * x + SnowSin(a) * y;
}
SNOW_FN uint SnowHash2(uint i, uint j, uint seed) { return TexHash(i * 0x9E3779B1u ^ TexHash(j * 0x85EBCA77u ^ seed)); }
SNOW_FN float SnowSimplex(float x, float y, uint seed)
{
    const float F2 = 0.36602540378f, G2 = 0.21132486540f;
    const float sk = (x + y) * F2;
    const float i = SnowFloor(x + sk), j = SnowFloor(y + sk);
    const float t = (i + j) * G2;
    const float x0 = x - (i - t), y0 = y - (j - t);
    const float i1 = x0 > y0 ? 1.0f : 0.0f, j1 = 1.0f - i1;
    const float x1 = x0 - i1 + G2, y1 = y0 - j1 + G2;
    const float x2 = x0 - 1.0f + 2.0f * G2, y2 = y0 - 1.0f + 2.0f * G2;
    const uint ii = SnowU(i), jj = SnowU(j);
    float n = 0.0f;
    float t0 = 0.5f - x0 * x0 - y0 * y0;
    if (t0 > 0.0f) { t0 *= t0; n += t0 * t0 * SnowGradDot(SnowHash2(ii, jj, seed), x0, y0); }
    float t1 = 0.5f - x1 * x1 - y1 * y1;
    if (t1 > 0.0f) { t1 *= t1; n += t1 * t1 * SnowGradDot(SnowHash2(ii + SnowU(i1), jj + SnowU(j1), seed), x1, y1); }
    float t2 = 0.5f - x2 * x2 - y2 * y2;
    if (t2 > 0.0f) { t2 *= t2; n += t2 * t2 * SnowGradDot(SnowHash2(ii + 1u, jj + 1u, seed), x2, y2); }
    return 99.2f * n;   // about -1..1 with continuous gradient directions
}
// Three octaves, each on its own turned lattice (0.61, 1.93 and 3.37 rad), 0..1.
SNOW_FN float SnowNoise(float x, float y, uint seed)
{
    float sum = 0.0f, amp = 1.0f, norm = 0.0f, f = 1.0f;
    for (uint o = 0u; o < 3u; ++o)
    {
        const float a = 0.61f + 1.32f * SnowF(o) + 0.12f * SnowF(o * o);
        const float c = SnowCos(a), s = SnowSin(a);
        sum += amp * SnowSimplex((c * x - s * y) * f, (s * x + c * y) * f, seed + o * 0x632BE5ABu);
        norm += amp;
        amp *= 0.5f;
        f *= 2.03f;
    }
    const float v = 0.5f + 0.5f * sum / norm;
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// The slush around a store: the generator's mask (1 at the footprint, exactly 0 at its reach), its middle pushed in and
// out by noise n (0..1) without moving the ends, then decided by the heights (ground scan hG, snow scan hS) where it is
// undecided. Exactly 0 at mask 0 and 1 at mask 1, never falling as the mask rises (snowtest).
SNOW_FN float SnowSkirtShape(float mask, float n)
{
    const float m = mask < 0.0f ? 0.0f : (mask > 1.0f ? 1.0f : mask);
    return m + m * (1.0f - m) * 1.8f * (n - 0.5f);   // |1.8 (n - 0.5)| <= 0.9 < 1 keeps it monotonic
}
SNOW_FN float SnowSkirt(float mask, float n, float hG, float hS)
{
    return HeightBlend(hG, hS, SnowSkirtShape(mask, n), 5.0f);
}

// Energy-conserving wrapped diffuse (light reaching past the terminator through the snow): (N.L + w) / (1 + w)^2 for
// N.L > -w. Over the sphere it integrates to pi, as Lambert's max(N.L, 0) does (snowtest). Not wired: the light loop
// (lighting.hlsli, coordinator) has no per-surface hook yet; see the shading report's contract request.
SNOW_FN float SnowWrap(float NoL, float w)
{
    const float v = NoL + w;
    return v > 0.0f ? v / ((1.0f + w) * (1.0f + w)) : 0.0f;
}

// Crystal glints. A world-space cell grid at level L has cells of SNOW_GLINT_CELL * 2^L; level L is chosen so a cell is
// about one pixel. A cell holds a facet with probability p_L = min(1, p0 4^L) and covers p0 / p_L of the cell, so the
// expected mirror area per square metre is p0 at every level (snowtest): near, few full-coverage sparkles; far, many
// faint ones, as many crystals share a pixel. The facet tilts from the surface normal by up to SNOW_GLINT_SPREAD.
#define SNOW_GLINT_CELL   0.0025f  // 2.5 mm: a snow grain with a flat face
#define SNOW_GLINT_P0     0.06f    // share of grains with a mirror face
#define SNOW_GLINT_SPREAD 0.35f    // tangent-plane tilt of the faces (radians, roughly)
SNOW_FN float SnowGlintP(float level) { const float p = SNOW_GLINT_P0 * (level <= 0.0f ? 1.0f : SnowF(1u << (2u * SnowU(level)))); return p > 1.0f ? 1.0f : p; }
SNOW_FN uint SnowCellHash(float cx, float cy, float cz, float level)
{
    return TexHash(TexHash(TexHash(SnowU(cx) * 0x8DA6B343u ^ SnowU(level) * 0x5BD1E995u) ^ SnowU(cy) * 0xD8163841u) ^ SnowU(cz) * 0xCB1AB31Fu);
}
// Coverage of the facet in the cell with hash h at level `level` (0 if none), and its tilt (tx, ty) in the tangent plane.
SNOW_FN float SnowGlint(uint h, float level, SNOW_OUT tx, SNOW_OUT ty)
{
    const float p = SnowGlintP(level);
    const float u = SnowF(h & 0xffffu) * (1.0f / 65536.0f);
    const float r = SNOW_GLINT_SPREAD * SnowSqrt(SnowF((h >> 16u) & 0xffu) * (1.0f / 256.0f));
    const float a = SnowF(h >> 24u) * (6.2831853f / 256.0f);
    tx = r * SnowCos(a);
    ty = r * SnowSin(a);
    return u < p ? SNOW_GLINT_P0 / p : 0.0f;
}

#ifndef __cplusplus
// ================================================================== part 2: HLSL
#include "roof_shared.h"   // roofs-floors hook: TreadSnowKeep
StructuredBuffer<MaterialGPU> SnowMats() { return ResourceDescriptorHeap[SLOT_MATERIALS]; }

// Height of a surface's own scan at pin (0..1): its height map, or the occlusion channel where the set has none
// (asphalt_02: cavities are occluded); 0.5 for untextured materials.
float SnowSurfaceHeight(PixelIn pin)
{
    MaterialGPU m = SnowMats()[pin.material];
    if (m.texSet < 0) return 0.5;
    uint set = uint(m.texSet);
    float2 tuv = float2(pin.uv.x, -pin.uv.y) / max(m.tileMeters, 0.01);
    if ((pin.flags & VF_FACADE) != 0u && pin.material == MAT_PANEL)   // as scene.hlsl crops each precast slab
        tuv += float2(HashF(pin.seed + 0.13), HashF(pin.seed + 0.17));
    uint w, h;
    TexSetHeightMap(set).GetDimensions(w, h);
    return w > 1u ? TexSetHeight(set, tuv) : TexSetArm(set, tuv).r;
}

struct SnowScan { float3 alb; float3 n; float rough; float h; };
SnowScan SnowSample(uint set, ScanFrame f, float2 uvMetres, float mean)
{
    float2 tuv = ScanApply(f, float2(uvMetres.x, -uvMetres.y) / SNOW_TILE);
    SnowScan o;
    o.alb = TexSetAlbedo(set, tuv) / mean;      // relative to the scan's mean: its variation, not its brightness
    o.n = ScanNormal(f, TexSetNormalMap(set, tuv));
    o.rough = TexSetArm(set, tuv).g;
    o.h = TexSetHeight(set, tuv);
    return o;
}

// Drops what repeats with the tile. The scan's cracks and hollows are in its colour and in its relief (snow_02: tilt 1.7x
// the average there), and read as a grid across a wide surface. Keeps the scan's grain and removes everything broader than
// ~3 cm (its own mip 5, so at a distance, where the pixel's mip is coarser, nothing of the tile is left); the narrow
// cracks that survive are floored. The metre scale is the caller's. Same set, mean, frame and metres as SnowSample's.
void SnowScanDropTile(inout SnowScan a, uint set, float mean, ScanFrame f, float2 uvMetres)
{
    float2 tuv = ScanApply(f, float2(uvMetres.x, -uvMetres.y) / SNOW_TILE);
    Texture2D<float4> scan = TexSetMap(set, TEXMAP_ALBEDO);
    float mip = max(scan.CalculateLevelOfDetail(sWrap, tuv), 5.0);
    a.alb /= max(scan.SampleLevel(sWrap, tuv, mip).rgb / mean, 0.2);
    float l = max(dot(a.alb, float3(0.2126, 0.7152, 0.0722)), 0.01);
    a.alb = lerp(1.0, a.alb / l, saturate(l / 0.85)) * SnowScanSoftFloor(l);
    float3 broad = ScanNormal(f, TexSetNormalDecode(TexSetMap(set, TEXMAP_NORMAL).SampleLevel(sWrap, tuv, mip).rg));
    a.n = normalize(float3(a.n.xy - broad.xy, a.n.z));
}

float3 SnowTangentNormal(PixelIn pin, float3 n, float strength)
{
    float3 t = normalize(lerp(float3(0, 0, 1), n, strength));
    return normalize(pin.T * t.x + pin.B * t.y + pin.Ng * t.z);
}

// Pixel footprint (m) at wpos: two pixels' worth of the projection's vertical scale (scene.hlsl does the same).
float SnowFootprint(float3 wpos)
{
    float py = length(float3(g.viewProj[0][1], g.viewProj[1][1], g.viewProj[2][1]));
    float w = max(mul(float4(wpos, 1.0), g.viewProj).w, 1e-3);
    return 2.0 * w / max(py * g.screenSize.y, 1.0);
}

// Glints on the pixel's snow (s.glint = how much of it glints, set by the snow paths). Called ONCE, after them, in scene.hlsl:
// every call is inlined, and with one in each of six paths this small function was half of what WARP needs to compile the snow;
// the sixth took hosted CI past its 300 s (2026-12-22, engine.md).
void SnowGlints(PixelIn pin, inout Surface s)
{
    float3 N = s.N;
    float weight = s.glint;
    [branch] if (weight <= 0.0) return;
    float lv = max(0.0, SnowLog2(SnowFootprint(pin.wpos) / SNOW_GLINT_CELL));
    float l0 = floor(lv), fr = lv - l0;
    float best = 0.0;
    float3 bestN = N;
    [unroll] for (int k = 0; k < 2; ++k)
    {
        float level = l0 + k;
        float cell = SNOW_GLINT_CELL * exp2(level);
        float3 c = floor(pin.wpos / cell);
        float tx, ty;
        float cov = SnowGlint(SnowCellHash(c.x, c.y, c.z, level), level, tx, ty) * (k == 0 ? 1.0 - fr : fr);
        if (cov > best)
        {
            best = cov;
            bestN = normalize(N + pin.T * tx + pin.B * ty);
        }
    }
    // A facet covers the pixel by its projected area. One turned edge-on or away is not seen: as a mirror at full Fresnel it
    // hid the snow under it and showed the dark wall, a black speck.
    float3 V = normalize(g.cameraPos - pin.wpos);
    best *= weight * saturate(dot(bestN, V) / max(dot(N, V), 1e-3));
    if (best > s.coat)
    {
        s.coat = best;
        s.coatN = bestN;
        s.coatRough = 0.06;
        s.coatF0 = 0.018;   // ice, n = 1.31
    }
}

// ---- The ground's snow from its causes (src/geometry/street_snow.*: wind shelter and scour, plinth and heating-main melt,
// paths, ploughing, parked cars, canopies). SLOT_SNOW_GROUND: r = depth / 3 (x the open fall), g = wear, b = melt,
// a = wind (0.5 calm). No noise: the map's causes and the ground scan's relief are the only variation.
struct SnowGroundTexel { float rel; float wear; float melt; float wind; float2 gradRel; };
bool SnowGroundMapOn() { return g.snowMapCellsPerM > 0.0; }
SnowGroundTexel SnowGroundAt(float2 xz)
{
    Texture2D<float4> map = ResourceDescriptorHeap[SLOT_SNOW_GROUND];
    uint w, h, levels;
    map.GetDimensions(0, w, h, levels);
    float2 size = float2(w, h);
    float2 uv = (xz - float2(g.snowMapX0, g.snowMapZ0)) * g.snowMapCellsPerM / size;
    float4 c = map.Sample(sClamp, uv);
    SnowGroundTexel o;
    o.rel = c.r * 3.0;
    o.wear = c.g;
    o.melt = c.b;
    o.wind = c.a;
    // Depth slope (relative depth per metre) for the drift's own surface normal; one texel each way, finest mip.
    float2 du = float2(1.0 / size.x, 0.0), dv = float2(0.0, 1.0 / size.y);
    float rx = map.SampleLevel(sClamp, uv + du, 0).r - map.SampleLevel(sClamp, uv - du, 0).r;
    float rz = map.SampleLevel(sClamp, uv + dv, 0).r - map.SampleLevel(sClamp, uv - dv, 0).r;
    o.gradRel = float2(rx, rz) * 3.0 * g.snowMapCellsPerM * 0.5;
    return o;
}

// Plough bank or corner pile.
float SnowBank(PixelIn pin, inout Surface s)
{
    ScanFrame f = ScanUvFrame(pin.seed, SCAN_ALL);
    SnowScan a = SnowSample(TEXSET_SNOW_02, f, pin.uv, SNOW_MEAN_02);
    SnowScan b = SnowSample(TEXSET_SNOW_03, f, pin.uv + 0.37, SNOW_MEAN_03);
    float spray = saturate(pin.panelPos.x);
    float hAbove = pin.panelPos.y;
    float up = saturate(pin.Ng.y);
    float face = 1.0 - smoothstep(0.35, 0.65, up);                   // the plough-cut face and shovel ends
    float foot = 1.0 - smoothstep(0.03, 0.18, hAbove);               // in its own slush
    float drifted = 0.0;
    if (SnowGroundMapOn())                                           // ... unless the ground round it lies deep:
    {                                                                // then the later snow has run up against its foot
        SnowGroundTexel t = SnowGroundAt(pin.wpos.xz);
        float deep = smoothstep(0.03, 0.08, t.rel * SNOW_FALL_DEPTH_M * g.snowAmount * (1.0 - t.wear));
        foot *= 1.0 - deep;
        drifted = deep * (1.0 - smoothstep(0.05, 0.17, hAbove + 0.06 * (a.h - 0.5)));
    }
    float n = SnowNoise(pin.wpos.x * 1.3, pin.wpos.z * 1.3 + pin.wpos.y, 0x51u);
    // Worked snow (snow_03) on the face and toward the road, undisturbed snow (snow_02) on the back and the top.
    // snow_03 is a trampled field with mud showing through: at half its contrast it is packed snow, not soil.
    float worked = HeightBlend(a.h, b.h, saturate(0.05 + 0.6 * face + 0.35 * spray + 0.3 * (n - 0.5)), 3.0);
    b.alb = lerp(1.0, b.alb, 0.5);
    a.alb = lerp(1.0, a.alb, 0.75);   // snow_02's twigs and specks, a little fainter on a bank top
    SnowScan m;
    m.alb = lerp(a.alb, b.alb, worked);
    m.n = lerp(a.n, b.n, worked);
    m.rough = lerp(a.rough, b.rough, worked);
    m.h = lerp(a.h, b.h, worked);
    // Grit: the road's spray and the foot, settling in the hollows first (low scan height).
    float road = saturate(3.0 * spray);
    foot *= road;   // no slush and no grit on the side away from the road
    float gritMask = saturate(0.55 * spray + 0.7 * foot + 0.25 * (n - 0.5));
    float grit = HeightBlend(m.h, 1.0 - m.h, gritMask, 3.0);
    // Away from the road a bank is the same snow as the ground it lies on; the plough's grey belongs to the road side.
    float lum = lerp(lerp(lerp(SNOW_ALB_LEDGE, SNOW_ALB_BANK, road), SNOW_ALB_WORN, worked), SNOW_ALB_GRIT, grit);
    // Age: two or three weeks of soot from the district's heating settle on the exposed top as a grey film, uneven at
    // the metre scale (each load and each thaw-freeze differs), so the bank is never one even white.
    float age = SnowNoise(pin.wpos.x * 0.45 + 3.1, pin.wpos.z * 0.45 + pin.wpos.y * 0.3, 0x52u);
    float soot = (0.05 + 0.2 * age) * lerp(0.5, 1.0, up) * lerp(0.4, 1.0, road);
    lum *= 1.0 - soot;
    float3 tintCol = lerp(float3(0.97, 0.99, 1.02), float3(1.06, 1.0, 0.9), saturate(grit + 1.5 * soot));   // grit, soot: grey-brown
    s.albedo = saturate(m.alb * lum * tintCol);
    s.metal = 0.0;
    // Rough, granular snow; the cut face packed by the blade, smoother at the grain scale; wet at the foot.
    float strength = lerp(1.0, 0.6, face);
    s.N = SnowTangentNormal(pin, m.n, strength);
    s.rough = saturate(m.rough * lerp(1.0, 0.75, face));
    s.albedo = lerp(s.albedo, saturate(a.alb * SNOW_ALB_LEDGE * float3(0.97, 0.99, 1.02)), drifted);   // the ground's own snow
    s.N = normalize(lerp(s.N, normalize(s.N - pin.Ng + float3(0.0, 1.0, 0.0)), drifted));
    s.occl = lerp(s.occl, 1.0, drifted);   // as deep snow on the ground: the foot's baked shade drew the mound's outline
    grit *= 1.0 - drifted;
    float wet = max(foot * 0.8, saturate(g.wetness) * 0.4 * (1.0 - drifted));
    s.rough = lerp(s.rough, 0.35, wet);
    s.albedo *= lerp(1.0, 0.8, foot * 0.6);
    s.glint = max(s.glint, (1.0 - grit) * (1.0 - wet));
    return 1.0;
}

// Ground around a store: slush, a wet band past it, crumbs.
void SnowGroundSkirt(PixelIn pin, inout Surface s)
{
    float mask = smoothstep(0.0, 1.0, saturate(pin.extra.y));   // scenery.cpp: a linear ramp, shaped here
    float2 xz = pin.wpos.xz;
    ScanFrame f = ScanUvFrame(1.7, SCAN_ALL);
    SnowScan sl = SnowSample(TEXSET_SNOW_03, f, xz, SNOW_MEAN_03);
    SnowScan cr = SnowSample(TEXSET_SNOW_02, f, xz * 1.3 + 0.5, SNOW_MEAN_02);
    float hG = SnowSurfaceHeight(pin);
    float n = SnowNoise(xz.x * 2.2, xz.y * 2.2, 0x77u);
    float slush = SnowSkirt(mask, n, hG, sl.h);
    // Crumbs: a few of the snow scan's highest points, in a band past the slush.
    float band = 4.0 * mask * (1.0 - mask);
    float crumbs = HeightBlend(1.0 - cr.h, cr.h, 0.3 * band, 6.0) * (1.0 - slush);
    float wetBand = saturate(SnowSkirtShape(mask, n) * 2.5) * (1.0 - slush);
    // Wet ground: darker, smoother.
    s.albedo *= lerp(1.0, 0.62, wetBand);
    s.rough = lerp(s.rough, 0.38, wetBand);
    float3 slushCol = lerp(1.0, sl.alb, 0.5) * SNOW_ALB_GRIT * float3(1.04, 1.0, 0.93);
    float3 crumbCol = cr.alb * SNOW_ALB_WORN;
    s.albedo = lerp(s.albedo, slushCol, slush);
    s.albedo = lerp(s.albedo, crumbCol, crumbs);
    s.rough = lerp(s.rough, 0.3, slush);   // wet slush
    s.rough = lerp(s.rough, cr.rough, crumbs);
    s.N = normalize(lerp(s.N, SnowTangentNormal(pin, sl.n, 0.8), slush));
    s.N = normalize(lerp(s.N, SnowTangentNormal(pin, cr.n, 1.0), crumbs));
    s.metal *= 1.0 - max(slush, crumbs);
    s.glint = max(s.glint, crumbs);
}

// SnowScanDropTile for the height: its grain about the scan's own mean height (the 1x1 mip).
float SnowHeightDropTile(float h, uint set, ScanFrame f, float2 uvMetres)
{
    float2 tuv = ScanApply(f, float2(uvMetres.x, -uvMetres.y) / SNOW_TILE);
    Texture2D<float> map = TexSetHeightMap(set);
    float mip = max(map.CalculateLevelOfDetail(sWrap, tuv), 5.0);
    return saturate(h - map.SampleLevel(sWrap, tuv, mip) + map.SampleLevel(sWrap, tuv, 16.0));
}

// Boot prints on a trodden line: xy = the slope they press into the snow, z = how deep this point is pressed (0..1). The
// line's direction is the ridge of the map's wear (the axis along which it bends least), read once per pixel. One print
// of 28 x 10 cm lies in every 0.24 m cell, turned out a little to the left or the right; they overlap and blur.
float3 SnowPrints(float2 xz)
{
    Texture2D<float4> map = ResourceDescriptorHeap[SLOT_SNOW_GROUND];
    uint w, h, levels;
    map.GetDimensions(0, w, h, levels);
    float2 texel = 1.0 / float2(w, h);
    float2 uv = (xz - float2(g.snowMapX0, g.snowMapZ0)) * g.snowMapCellsPerM * texel;
    float3 e = float3(1.6 * texel, 0.0);
    #define WEAR(o) map.SampleLevel(sClamp, uv + (o), 1.0).g
    float c = WEAR(0.0);
    float4 n4 = float4(WEAR(e.xz), WEAR(-e.xz), WEAR(e.zy), WEAR(-e.zy));
    float xx = n4.x + n4.y - 2.0 * c, zz = n4.z + n4.w - 2.0 * c;
    float xz2 = 0.25 * (WEAR(e.xy) + WEAR(-e.xy) - WEAR(float2(e.x, -e.y)) - WEAR(float2(-e.x, e.y)));
    // Across the line log(wear) bends most, and for a line of bell-shaped wear it bends alike from its middle to its edge:
    // -w^2 * d2(log w) = dw dw - w d2w. The second derivative alone turned the prints at the edges outward.
    float2 dw = 0.5 * float2(n4.x - n4.y, n4.z - n4.w);
    float turn = 0.5 * atan2(2.0 * (dw.x * dw.y - c * xz2), (dw.x * dw.x - c * xx) - (dw.y * dw.y - c * zz)) + 1.5707963;
    #undef WEAR
    const float CELL = 0.24;
    float2 q = xz / CELL, base = floor(q);
    float2 slope = 0.0;
    float press = 0.0;
    for (int k = 0; k < 9; ++k)
    {
        float2 id = base + float2(k % 3 - 1, k / 3 - 1);
        uint n = SnowHash2(uint(int(id.x)), uint(int(id.y)), 0xB007u);
        float2 at = (id + 0.15 + 0.7 * float2(n & 255u, (n >> 8u) & 255u) / 255.0) * CELL;
        float a = turn + ((n >> 16u) & 1u ? 0.17 : -0.17) + 0.2 * (float((n >> 17u) & 255u) / 255.0 - 0.5);
        float2 along = float2(cos(a), sin(a)), d = xz - at;
        // A sole: blunt at both ends, a waist, the heel narrower than the ball of the foot.
        float2 p = float2(dot(d, along) / 0.14, dot(d, float2(-along.y, along.x)));
        float waist = (p.x + 0.2) / 0.25;
        float halfW = 0.05 * (0.8 + 0.2 * smoothstep(-0.1, 0.4, p.x) - 0.2 * exp(-waist * waist));
        p.y /= halfW;
        float2 p3 = p * p * p;
        float deep = saturate(1.0 - dot(p3, p)) * lerp(0.4, 1.0, float((n >> 25u) & 127u) / 127.0);
        if (deep > press)
        {
            press = deep;
            float2 dp = 4.0 * p3 / float2(0.14, halfW) * 0.012;   // a 12 mm deep print: the depth's slope, metre per metre
            slope = dp.x * along + dp.y * float2(-along.y, along.x);
        }
    }
    return float3(clamp(slope, -1.2, 1.2), press);
}

#define BED_EARTH -9.0          // panelSize.x of a flower bed's earth: kBedEarth in the same header
#define KERB_TOP -8.0           // panelSize.x of a kerb stone's top: kKerbTop in the same header
#define GROUND_STEP_FACE -7.0   // panelSize.x of a ground step's face: kGroundStepFace in src/geometry/street_snow.h
// lift: how high the pixel stands above the ground the snow lies on (a buried step's face), 0 on the ground itself.
float SnowGround(PixelIn pin, inout Surface s, float slope, float lift)
{
    SnowGroundTexel t = SnowGroundAt(pin.wpos.xz);
    float fall = SNOW_FALL_DEPTH_M * g.snowAmount;
    // Feet pack snow, they do not carry it off: 70-150 kg/m3 new, 370-560 compacted (shading.md, snow finish). The map's depth
    // counts wear as removal, which is right for the plough and the shovel; on earth the snow is still there, about 0.4 of
    // its depth, and hides the soil (a desire line read as a stroke of charcoal).
    float packed = pin.material == MAT_DIRT ? t.wear : 0.0;
    float left = lerp(1.0, 0.4, packed) / (1.0 - 0.9 * packed);
    // The blade and the shovel pass beside a kerb. The 0.25 m map cannot hold a 0.15 m stone, so its top puts back what the
    // map took off for the paving round it; each stone keeps a little more or less.
    if (pin.panelSize.x == BED_EARTH && pin.material == MAT_DIRT)   // nobody shovels or walks in it: only the paving round it
    {
        left = 1.0 / (1.0 - 0.9 * t.wear);
        t.wear = 0.0;
        packed = 0.0;
    }
    if (pin.panelSize.x == KERB_TOP && pin.material == MAT_CONCRETE)
    {
        left = lerp(0.45, 0.9, pin.seed) / (1.0 - 0.9 * t.wear);
        t.wear *= 0.4;
    }
    float depth = max(t.rel * left * fall * slope - lift, 0.0);
    // Thin snow lies first in the scan's hollows (low height), then hides it from ~5 cm (roof_shared.h).
    float hG = SnowSurfaceHeight(pin);
    // Over a heating main the ground is wet before it is bare: dark, with a sheen, whatever snow is left (r3: the
    // melted line returned before this and stayed dry, a paved strip).
    float wet = smoothstep(0.45, 0.9, t.melt);
    // Meltwater stands in the asphalt's hollows as a flat film and only darkens the bumps between them.
    float film = wet * (1.0 - smoothstep(0.35, 0.65, hG));
    s.albedo *= lerp(1.0, 0.55, wet);
    s.rough = lerp(s.rough, lerp(0.3, 0.06, film), wet);
    s.N = normalize(lerp(s.N, pin.Ng, 0.85 * film));
    // The sheet melts from its own relief: where the snow scan lies low the thawing rim goes through first and islands
    // stay where it lies high (r4: a smooth ramp read as an even painted band). None on the bare line or in cold snow.
    if (t.melt > 0.02)
    {
        float hRim = SnowSample(TEXSET_SNOW_03, ScanUvFrame(1.31, SCAN_ALL), pin.wpos.xz + 0.37, SNOW_MEAN_03).h;
        depth = max(depth + 0.12 * (hRim - 0.5) * 4.0 * t.melt * (1.0 - t.melt) * slope, 0.0);
    }
    float want = SnowCoverFromDepth(depth, 1.0 - hG);
    if (want <= 0.0) return 0.0;
    // Snow fills the substrate's cracks and hollows first, so its relief is the first thing to vanish: past ~4 cm
    // the ground's own height and occlusion stop reaching the colour, the normal and the shadowing (r3: asphalt
    // cracks printed through 10 cm).
    float deep = smoothstep(0.01, 0.04, depth);
    // One world-space frame for the whole ground: the snow is one sheet across the ground grid's triangles, so no
    // per-object crop (a seam at every triangle edge, round 1).
    ScanFrame f = ScanUvFrame(1.31, SCAN_ALL);
    SnowScan a = SnowSample(TEXSET_SNOW_02, f, pin.wpos.xz, SNOW_MEAN_02);
    SnowScan b = SnowSample(TEXSET_SNOW_03, f, pin.wpos.xz + 0.37, SNOW_MEAN_03);
    // The yard shows a 2 m tile some 35 times across: keep each scan's grain, drop what repeats with the tile (r5: a grid
    // of specks from above, the same twigs again and again from walking height). The metre scale is the causes'.
    SnowScanDropTile(a, TEXSET_SNOW_02, SNOW_MEAN_02, f, pin.wpos.xz);
    SnowScanDropTile(b, TEXSET_SNOW_03, SNOW_MEAN_03, f, pin.wpos.xz + 0.37);
    a.h = SnowHeightDropTile(a.h, TEXSET_SNOW_02, f, pin.wpos.xz);
    b.h = SnowHeightDropTile(b.h, TEXSET_SNOW_03, f, pin.wpos.xz + 0.37);
    // The grain is already in `want` (hollows first). The heights only break up the transition band, so a flat-topped
    // scan (paving: height near 1 everywhere) cannot win over the snow everywhere (r3: HeightBlend left slabs bare).
    float snow = saturate(want + (a.h - hG * (1.0 - deep)) * want * (1.0 - want));
    if (snow <= 0.0) return 0.0;
    // Worked (trodden, shovelled, driven) snow is snow_03, packed and greyer; untouched snow is snow_02.
    // Trodden: the line's edge is broken by the trampled scan's own relief, not by the map's 0.25 m texels.
    float trod = saturate(t.wear + packed * (1.0 - packed) * 3.0 * (b.h - a.h));
    float worked = HeightBlend(a.h, b.h, trod, 3.0);
    b.alb = lerp(1.0, b.alb, 0.5);   // snow_03 at half contrast: packed snow, not soil (as SnowBank)
    a.alb = lerp(1.0, a.alb, 0.75);  // snow_02's twigs and specks, as on a bank top
    float3 alb = lerp(a.alb, b.alb, worked);
    float3 nScan = lerp(a.n, b.n, worked);
    float rough = lerp(a.rough, b.rough, worked);
    // Drifted snow is fresh; scoured snow is an old, sintered crust; worn snow is packed.
    float drift = saturate(2.0 * (t.wind - 0.5)), scour = saturate(2.0 * (0.5 - t.wind));
    float lum = lerp(SNOW_ALB_LEDGE, SNOW_ALB_WORN, worked) * lerp(1.0, 1.08, drift) * lerp(1.0, 0.93, scour);
    // Where the cover is thin it is grey wet slush (a melting rim, never a cut edge); over heat it is wet throughout.
    float thin = 1.0 - smoothstep(0.25, 0.8, SnowCoverFromDepth(depth, 0.5));
    // Thin trodden or shovelled snow is packed, not slush: only an unworn thin rim melts grey.
    float slush = saturate(max(thin * (1.0 - 0.8 * t.wear), 0.9 * smoothstep(0.1, 0.6, t.melt)));   // a wet rim over the main's warm soil
    float3 snowCol = alb * lum * float3(0.97, 0.99, 1.02) * lerp(1.0, 0.5, slush);
    s.albedo = lerp(s.albedo, saturate(snowCol), snow);
    s.rough = lerp(s.rough, lerp(rough * lerp(1.0, 0.8, scour), 0.4, slush), snow);
    s.metal = lerp(s.metal, 0.0, snow);
    // The drift's own slope, then the scan's grain on it.
    float3 Nd = normalize(pin.Ng - float3(t.gradRel.x, 0.0, t.gradRel.y) * fall);
    float3 Ns = SnowTangentNormal(pin, nScan, lerp(1.0, 0.7, worked));
    float grainSize = max(length(ddx(pin.wpos.xz)), length(ddy(pin.wpos.xz)));
    float prints = smoothstep(0.15, 0.45, packed) * (1.0 - smoothstep(0.02, 0.05, grainSize));   // gone before they alias
    [branch] if (prints > 0.0)
    {
        float3 boot = SnowPrints(pin.wpos.xz);
        Ns = normalize(Ns - float3(boot.x, 0.0, boot.y) * prints);
        s.albedo *= 1.0 + prints * (0.12 - 0.24 * boot.z) * snow;   // pressed soles are icier and dirtier than the rims
    }
    s.N = normalize(lerp(s.N, normalize(Ns + Nd - pin.Ng), snow));
    s.occl = lerp(s.occl, lerp(saturate(s.occl * 1.15), 1.0, deep), snow);
    s.glint = max(s.glint, snow * (1.0 - slush) * lerp(1.0, 1.4, scour) * (1.0 - 0.6 * worked));
    return snow;
}

float SnowMaterialBias(uint mat)
{
    if (mat == MAT_ASPHALT) return -0.32;  // cleared, piled at edges
    if (mat == MAT_ROOF)    return  0.22;
    if (mat == MAT_DIRT)    return  0.14;
    if (mat == MAT_BARK)    return -0.15;
    if (mat == MAT_PVC_FRAME) return 0.30;   // the steel drip sill under a PVC window: out of the wall's AO, unlike the
                                             // concrete sill it covers, but snow still settles on it (thinner: slope)
    return 0.0;
}

// Snow on a parked car (street_mat.hlsli kind 4; car_model.cpp SnowFromField builds the sheet): settled snow from the scan,
// a little chimney soot. One scan, no noise.
float SnowOnCar(PixelIn pin, inout Surface s)
{
    SnowScan a = SnowSample(TEXSET_SNOW_02, ScanUvFrame(pin.seed + 0.31, SCAN_ALL), pin.wpos.xz, SNOW_MEAN_02);
    s.albedo = saturate(lerp(1.0, a.alb, 0.3) * SNOW_ALB_LEDGE * float3(0.96, 0.975, 0.995));
    s.rough = a.rough;
    s.metal = 0.0;
    s.N = SnowTangentNormal(pin, a.n, 0.6);
    s.glint = max(s.glint, 0.4);
    return 1.0;
}

// Returns snow coverage 0..1 and modifies the surface where it lies.
float ApplySnow(PixelIn pin, inout Surface s)
{
    if (pin.material == MAT_SNOW && (int)round(pin.extra.y) == 4) return SnowOnCar(pin, s);   // its sheet is VF_NO_SNOW
    if ((pin.flags & VF_NO_SNOW) != 0u) return 0.0;
    if (pin.material == MAT_SNOW) return SnowBank(pin, s);   // only banks and piles reach here (the rest are VF_NO_SNOW)
    if ((pin.material == MAT_DIRT || pin.material == MAT_ASPHALT) && pin.extra.y > 0.0)
        SnowGroundSkirt(pin, s);
    if (g.snowAmount <= 0.0) return 0.0;
    float slope = smoothstep(0.55, 0.92, pin.Ng.y);
    // A low step between two kinds of ground (scenery.cpp Skirts, the playground patch): the snow lies against it from the lower side and
    // runs over it once deeper than the step, so there it is shaded as the snow's own level surface.
    float lift = 0.0;
    bool ground = (pin.flags & VF_GROUND) != 0u;
    if (pin.panelSize.x == GROUND_STEP_FACE && (pin.material == MAT_DIRT || pin.material == MAT_ASPHALT))
    {
        ground = true;
        slope = 1.0;
        lift = pin.panelPos.y;
        pin.Ng = float3(0.0, 1.0, 0.0);
        pin.T = float3(1.0, 0.0, 0.0);
        pin.B = float3(0.0, 0.0, -1.0);
    }
    if (slope <= 0.0) return 0.0;
    if (ground && SnowGroundMapOn()) return SnowGround(pin, s, slope, lift);   // one call: it is inlined
    if (lift > 0.0) return 0.0;   // no map: the step stays bare, as every vertical face
    float2 xz = pin.wpos.xz;
    float want;
    float thinGrey = 0.0;   // roofs-floors hook: a scoured crust under ~4 cm is grey, the bitumen showing through
    // roofs-floors hook: on the roof, cover from settled depth and its causes (roof_shared.h), not the cover noise. The
    // membrane carries its baked relative depth (block_roof.cpp: drift, scour, melt); up-facing ledges at roof height
    // (parapet caps, machine-room lids) are narrow and wind-scoured.
    bool roofBaked = pin.material == MAT_ROOF && pin.panelSize.y > 0.5;
    bool roofLedge = !roofBaked && pin.Ng.y > 0.9 && pin.wpos.y > FacadeRoof(pin) - 0.05 &&
                     (pin.flags & (VF_INDOOR | VF_VEHICLE)) == 0u;
    // Any other flat top in the open (garage and kiosk roofs, the roundabout's deck, benches, the plinth's steps) carries the
    // same fall by depth: a noise threshold there read as camouflage. Bare only under something (its baked sky view).
    bool flatTop = !roofBaked && !roofLedge && !ground && pin.Ng.y > 0.9 && pin.material != MAT_TREAD && pin.material != MAT_BARK &&
                   (pin.flags & (VF_INDOOR | VF_VEHICLE | VF_FACADE)) == 0u;
    bool byDepth = roofBaked || roofLedge || flatTop;
    if (byDepth)
    {
        float rel = 0.45;
        if (flatTop)   // wind moves it about at the metre scale, but nothing here scours it bare
        {
            rel = (0.75 + 0.4 * SnowNoise(xz.x * 0.45 + 11.0, xz.y * 0.45, 0x13u)) * smoothstep(0.08, 0.3, pin.ao);
            // Drifting snow fills a sag nearly level: each garage roof's own sag showed as a stripe with a ruled border.
            pin.Ng = normalize(lerp(pin.Ng, float3(0.0, 1.0, 0.0), 0.85));
        }
        if (roofLedge && pin.material == MAT_RUST_METAL && pin.panelSize.x > 0.0)   // caps, lids: bare metal at the edges
            rel = RoofLedgeRelDepth(pin.panelPos.x, pin.panelPos.y, pin.panelSize.x, pin.panelSize.y,
                                    pin.windowRect.x, pin.windowRect.y);
        if (roofBaked)   // parapet terms exact per pixel from the roof-local position; rooms and stacks interpolated
            rel = RoofRelDepth(RoofParapetAt(pin.uv.x, pin.uv.y, pin.windowRect.x, pin.windowRect.y, pin.windowRect.z,
                                             pin.windowRect.w, pin.extra.x, pin.extra.y, pin.panelSize.x),
                               pin.panelPos.x, pin.panelPos.y);
        float grain = 0.5 + 0.5 * (0.6 * SnowSimplex(xz.x * 0.9, xz.y * 0.9, 0x31u) +
                                   0.4 * SnowSimplex(xz.x * 3.3, xz.y * 3.3, 0x32u));   // sastrugi, 1 m and 0.3 m
        float depth = rel * g.snowAmount * SNOW_FALL_DEPTH_M;
        want = slope * SnowCoverFromDepth(depth, grain);
        thinGrey = 0.85 * (1.0 - smoothstep(0.012, 0.06, depth * (0.55 + 0.9 * grain)));
    }
    else
    {
    float thr = 1.05 - g.snowAmount * 1.1;
    // The large-scale cover first: where even the finest detail (at most +0.15) cannot reach the threshold, stop
    // before the detail noise and the scans (most upward pixels in a wide view).
    float cover = SnowNoise(xz.x * 0.8 + 11.0, xz.y * 0.8, 0x13u) * 0.62 + (1.0 - pin.ao) * 0.55 + SnowMaterialBias(pin.material);
    if (cover + 0.15 < thr - 0.05) return 0.0;
    cover += (0.5 + 0.5 * SnowSimplex(xz.x * 3.0, xz.y * 3.0, 0x14u)) * 0.15;   // one octave is enough at 0.33 m
    want = slope * smoothstep(thr - 0.05, thr + 0.07, cover);
    }
    float trodden = 0.0;   // roofs-floors hook: trodden off the walked line, what is left compacted (roof_shared.h)
    if (pin.material == MAT_TREAD)
    {
        float keep = TreadSnowKeep(pin.panelPos.x, pin.panelSize.x, pin.panelPos.y, pin.panelSize.y, pin.windowRect.x);
        want *= keep;
        trodden = 1.0 - keep;
    }
    if (want <= 0.0) return 0.0;
    // The snow itself, cropped per object; it fills the surface's own hollows and joints first.
    ScanFrame f = ScanUvFrame(flatTop ? 1.31 : pin.seed + 0.31, SCAN_ALL);   // one sheet over a row of garages
    SnowScan a = SnowSample(TEXSET_SNOW_02, f, xz, SNOW_MEAN_02);
    if (byDepth) SnowScanDropTile(a, TEXSET_SNOW_02, SNOW_MEAN_02, f, xz);
    float snow = HeightBlend(SnowSurfaceHeight(pin), a.h, want, byDepth ? 0.9 : 2.5);   // roofs-floors: a thin crust feathers out
    if (snow <= 0.0) return 0.0;
    float dn = SnowNoise(xz.x * 2.1 + 5.0, xz.y * 2.1, 0x15u);
    float lum = lerp(SNOW_ALB_LEDGE, SNOW_ALB_WORN, saturate(0.25 + 0.6 * (dn - 0.5)));
    // Where the cover is thin (the wanted cover, before the heights decide) it is grey, wet slush: patches have a
    // melting rim, not a cut edge.
    float slush = max(1.0 - smoothstep(0.2, 0.75, want), max(trodden, thinGrey));
    float3 snowCol = a.alb * lum * float3(0.97, 0.99, 1.02) * lerp(1.0, 0.5, slush);
    s.albedo = lerp(s.albedo, saturate(snowCol), snow);
    s.rough = lerp(s.rough, lerp(a.rough, 0.4, slush), snow);
    s.metal = lerp(s.metal, 0.0, snow);
    s.N = normalize(lerp(s.N, SnowTangentNormal(pin, a.n, 1.0), snow));
    s.occl = lerp(s.occl, saturate(s.occl * 1.15), snow);
    s.glint = max(s.glint, snow * (1.0 - slush));
    return snow;
}
#endif

#endif

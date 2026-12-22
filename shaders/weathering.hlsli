// weathering.hlsli - reveal-threshold aging (one clock, g.age, against per-location thresholds),
// snow and wetness. Each effect computes a spatial threshold from noise + panel structure and
// becomes visible where age exceeds it, so raising age grows stains in correlated patches.
#ifndef STALWART_WEATHERING_HLSLI
#define STALWART_WEATHERING_HLSLI

// The selector and runoff support are also compiled by albedotest.
#ifdef __cplusplus
#include "shared/shader_shared.h"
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

WALL_FN float PanelTone(float seed)
{
    return 0.92f + 0.16f * PanelExposure(seed);
}

WALL_FN float3 PanelScanMean(uint set)
{
    return set == TEXSET_PRECONCRETE ? float3(0.474941f, 0.341153f, 0.233269f)
                                    : float3(0.318319f, 0.236009f, 0.165726f);
}

WALL_FN float PanelScanContrast(uint set)
{
    return set == TEXSET_PRECONCRETE ? 0.74f : 0.84f;
}

// The skin scan is 2.2 m square and a panel 3.0 x 2.8 m, so one crop shows the same bolt holes twice in a panel. Two
// seams cut the panel into four quarters, each a different crop. A panel's bare wall is larger than one scan, so some of
// it must repeat; the two shifts below were searched (10 cm grid, window and loggia openings cut out) for the least:
// 1.34 m2 on a window panel, where 1.16 is the floor and one crop gives 3.12. No repeat sits level beside its twin.
#define PANEL_SKIN_M 2.2f
#define PANEL_SEAM_M 0.12f   // half the width over which the crops cross
#define PANEL_SIDE_SHIFT float2(0.6364f, 0.5f)   // the right half's shift, in scan sizes, right and up
#define PANEL_UP_SHIFT   float2(0.0f, 0.7273f)   // the upper half's; the upper right quarter gets both

// Where a seam lies across an extent (the panel's width or height), `along` metres down its length. Each panel has its own
// place for it and it wanders widely, so cracks do not all end on one level. Two rules bound it (albedotest checks both):
// a scan size either way must cross it, and it repeats every scan size along itself, or a step sideways could change
// both halves at once.
WALL_FN float PanelSeam(float extent, float along, float seed, uint axis)
{
    float room = PANEL_SKIN_M - PANEL_SEAM_M - 0.5f * extent;
    room = room < 0.0f ? 0.0f : (room > 0.68f ? 0.68f : room);
    // One hash per seam: 8 bits for the panel's own place, 8 for the phase of each wave. Whole waves per scan size.
    uint key = TexHash(TexAsUint(seed) ^ (0x5ea30000u + axis));
    float own = float(key & 255u) / 127.5f - 1.0f;
    float turn = 6.2831853f / PANEL_SKIN_M * along, phase = 6.2831853f / 256.0f;
    float wander = 0.50f * sin(2.0f * turn + phase * float((key >> 8u) & 255u)) +
                   0.32f * sin(5.0f * turn + phase * float((key >> 16u) & 255u)) +
                   0.18f * sin(11.0f * turn + phase * float(key >> 24u));
    return 0.5f * extent + room * (0.36f * own + 0.62f * wander);
}

// Shares (0..1) of the right half (x) and the upper half (y) at u, v metres from the panel's lower left corner.
WALL_FN float2 PanelHalves(float u, float v, float width, float height, float seed)
{
    return float2(TexSat((u - PanelSeam(width, v, seed, 0u)) / (2.0f * PANEL_SEAM_M) + 0.5f),
                  TexSat((v - PanelSeam(height, u, seed, 1u)) / (2.0f * PANEL_SEAM_M) + 0.5f));
}

WALL_FN ScanFrame PanelScanFrame(float seed, float across, float base, float width, float height)
{
    ScanFrame frame = ScanUvFrame(seed, SCAN_UPRIGHT);
    // The authored 3 x 2.8 m bays alternate mirror parity. Neighbours in that
    // lattice cannot share scan + orientation even if they choose the same scan.
    if (width > 2.99 && width < 3.01 && height > 2.79 && height < 2.81)
    {
        int bay = int(TexFloor((across + 0.5f * width) / 3.0f));
        // Panel feet are at 1.2 + 2.8 k m, so base + 3.0 lies mid-step. It was base + 1.6, exactly on the step: a pixel
        // rebuilds base from interpolated values, and rounding gave rows of the mirrored crop inside every panel
        // (2026-12-21, seen in the 64-frame reference).
        int storey = int(TexFloor((base + 3.0f) / 2.8f));
        frame = ScanFrameOf(uint((bay + storey) & 1) * 4u, frame.ox, frame.oy);
    }
    return frame;
}

WALL_FN float PanelRunoff(float below, float reach)
{
    if (below <= 0.0f || below >= reach) return 0.0f;
    // One millimetre below the lip the source is already at full strength.
    float enter = below < 0.001f ? below * 1000.0f : 1.0f;
    float remain = 1.0f - below / reach;
    return enter * remain * remain;
}

static const float ROOF_Y_MAIN        = 26.4f;  // [block.main]: plinth 1.2 + 9 x 2.8 (see contract request)
static const float ROOF_Y_FAR         = 34.8f;  // [block.far]:  plinth 1.2 + 12 x 2.8
static const float FAR_BLOCK_SPLIT_Z  = 47.5f;  // z between the two blocks

WALL_FN float WallAbs(float x) { return x < 0.0f ? -x : x; }

WALL_FN float BuildingPerimeter(float3 p)
{
    const bool far = p.z > FAR_BLOCK_SPLIT_Z;
    const float x = WallAbs(p.x - (far ? -18.0f : 0.0f)) - (far ? 27.0f : 36.0f);
    const float z = WallAbs(p.z - (far ? 89.0f : 6.0f)) - 6.0f;
    return x > z ? x : z;
}

struct FacadeMetalPoint
{
    float3 position;
    float3 paint;
    float normalY;
    float panelWidth;
    float panelX;
    float openingRight;
    float recessDepth;
    float seed;
    uint material;
    uint flags;
};

WALL_FN bool WallPaintMatches(float3 paint, float3 target)
{
    return WallAbs(paint.x - target.x) < 0.001f &&
           WallAbs(paint.y - target.y) < 0.001f &&
           WallAbs(paint.z - target.z) < 0.001f;
}

// Current geometry shares the metal material IDs with glass enclosure
// frames, roof parts and street props. Use the surveyed block and porch bounds.
WALL_FN uint FacadeMetalSet(FacadeMetalPoint q)
{
    if (q.material != MAT_RUST_METAL && q.material != MAT_PAINTED_METAL) return TEXSET_MAX;
    if ((q.flags & (VF_INDOOR | VF_VEHICLE)) != 0u) return TEXSET_MAX;
    const float3 p = q.position;
    if (q.material == MAT_RUST_METAL)
    {
        if ((q.flags & VF_LOGGIA) != 0u)
        {
            // The only downpipe lies 10 cm from the right and back walls.
            if (q.panelWidth > 0.1f && WallAbs(q.recessDepth - 1.1f) < 0.036f &&
                WallAbs(q.panelX - q.openingRight + 0.1f) < 0.036f)
                return TEXSET_RUSTY_PAINT;
            return TEXSET_MAX;
        }
        const float edge = BuildingPerimeter(p);
        const float roof = p.z > FAR_BLOCK_SPLIT_Z ? ROOF_Y_FAR : ROOF_Y_MAIN;
        const float floor = (p.y - 1.2f) / 2.8f;
        const float storeyY = (floor - TexFloor(floor)) * 2.8f;
        if (p.y >= 1.2f && p.y < roof && edge >= 0.013f && edge <= 0.046f)
        {
            // The exterior parapet sheet and its narrow cap have separate heights.
            if (storeyY >= 1.028f && storeyY < 1.046f) return TEXSET_RUSTY_PAINT;
            if (storeyY >= 0.028f && storeyY <= 1.032f && WallAbs(q.normalY) < 0.25f)
                return PanelExposure(q.seed) < 0.33f ? TEXSET_SHUTTER : TEXSET_CORRUGATED;
        }
        if (edge > -0.15f && edge < -0.13f && p.y >= 0.299f && p.y <= 0.551f)
            return TEXSET_METAL_PLATE; // plinth vent grille behind the reveal
        // The visor, outdoor brackets and fan grilles project off the face.
        // Cables use the same material but carry VF_NO_SNOW.
        if ((q.flags & VF_NO_SNOW) == 0u && p.y > 1.25f && p.y < roof &&
            edge >= 0.007f && edge <= 0.48f)
            return TEXSET_RUSTY_PAINT;
    }
    if (q.material == MAT_PAINTED_METAL && (q.flags & VF_ALBEDO_OVERRIDE) != 0u &&
        WallAbs(p.x - 7.5f) < 1.85f && p.z > -2.65f && p.z <= -0.298f && p.y < 2.85f)
    {
        const bool drip = WallPaintMatches(q.paint, float3(0.09f, 0.14f, 0.22f)) && p.y >= 2.55f;
        const bool post = WallPaintMatches(q.paint, float3(0.10f, 0.20f, 0.12f));
        if (post && p.y < 0.12f) return TEXSET_METAL_PLATE;
        if (post || drip) return TEXSET_RUSTY_PAINT;
    }
    return TEXSET_MAX;
}

#undef WALL_FN
#ifdef __cplusplus
} // namespace sw
#else
#include "ppr_shared.h"   // mirrored puddles: HDR alpha tags and the disc test (coordinator contract)

// ---- tunables -------------------------------------------------------------------------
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
// The authored block bounds identify untagged plinth and inner parapet concrete.
float FacadeRoof(PixelIn pin)
{
    return pin.wpos.z > FAR_BLOCK_SPLIT_Z ? ROOF_Y_FAR : ROOF_Y_MAIN;
}


// The lips of the open joint between two facade panels: a slot 2.5 cm wide and 1.5 cm deep. Nothing shadows a lamp there, so
// the stairwell's tube, half a metre behind the wall, lit the lower lip of the tower's joints green (claude-3, 2026-12-22).
// A lip lies behind the panel's face (extra.y, 0 on the face) and within half a joint of the panel's edge.
bool InPanelJoint(PixelIn pin)
{
    if (pin.material != MAT_PANEL || (pin.flags & VF_FACADE) == 0u) return false;
    float2 edge = min(pin.panelPos, pin.panelSize - pin.panelPos);
    return pin.extra.y > 2e-4 && pin.extra.y < 0.0155 && min(edge.x, edge.y) < 0.0135;
}

bool BuildingCastConcrete(PixelIn pin)
{
    if (pin.material != MAT_CONCRETE || (pin.flags & VF_INDOOR) != 0u) return false;
    if ((pin.flags & VF_FACADE) != 0u) return true;
    float perimeter = BuildingPerimeter(pin.wpos);
    return (pin.wpos.y >= 0.0 && pin.wpos.y <= 1.205 && abs(perimeter) <= 0.16) ||
           (abs(pin.Ng.y) < 0.10 && abs(perimeter + 0.25) < 0.045 &&
            pin.wpos.y >= FacadeRoof(pin) && pin.wpos.y <= FacadeRoof(pin) + 0.9);
}

void SampleFacadeScan(uint set, ScanFrame frame, float2 uv, float2 dx, float2 dy,
                      out float3 scan, out float3 normal, out float3 arm)
{
    scan = TexSetMap(set, TEXMAP_ALBEDO).SampleGrad(sWrap, uv, dx, dy).rgb;
    float3 mapped = TexSetNormalMapGrad(set, uv, dx, dy);
    normal = ScanNormal(frame, mapped);
    arm = TexSetMap(set, TEXMAP_ARM).SampleGrad(sWrap, uv, dx, dy).rgb;
}

float2 FacadeScanDelta(ScanFrame frame, float2 delta)
{
    return ScanApply(frame, delta) - float2(frame.ox, frame.oy);
}

// A shift of the wall's picture (right, up; in scan sizes) in the frame's texture axes, whose v runs down.
float2 ScanShift(ScanFrame frame, float2 shift)
{
    return ScanApply(frame, float2(shift.x, -shift.y)) - float2(frame.ox, frame.oy);
}

// The panel's two scans at one place: the cast skin (set 9) and the crushed-stone facing under it (set 3).
struct PanelLayer { float3 skin, agg, skinN, aggN; float skinH, aggH; };
PanelLayer SamplePanelLayer(ScanFrame frame, float2 skinUv, float2 sdx, float2 sdy, float2 aggUv, float2 adx, float2 ady)
{
    PanelLayer l;
    l.skin = TexSetMap(TEXSET_CONCRETE_006, TEXMAP_ALBEDO).SampleGrad(sWrap, skinUv, sdx, sdy).rgb;
    l.skinH = TexSetMap(TEXSET_CONCRETE_006, TEXMAP_HEIGHT).SampleGrad(sWrap, skinUv, sdx, sdy).r;
    l.skinN = ScanNormal(frame, TexSetNormalMapGrad(TEXSET_CONCRETE_006, skinUv, sdx, sdy));
    l.agg = TexSetMap(TEXSET_ASPHALT, TEXMAP_ALBEDO).SampleGrad(sWrap, aggUv, adx, ady).rgb;
    l.aggH = TexSetMap(TEXSET_ASPHALT, TEXMAP_ARM).SampleGrad(sWrap, aggUv, adx, ady).r;   // no disp: AO as height
    l.aggN = ScanNormal(frame, TexSetNormalMapGrad(TEXSET_ASPHALT, aggUv, adx, ady));
    return l;
}

void ShadePanelScan(inout PixelIn pin, uint set, float tileMeters, out float3 alb, out float3 normal, out float3 arm)
{
    float across = dot(pin.wpos, pin.T) - pin.panelPos.x;
    float base = pin.wpos.y - pin.panelPos.y;
    float2 surfaceUv = float2(pin.uv.x, -pin.uv.y) / max(tileMeters, 0.01);
    ScanFrame frame = PanelScanFrame(pin.seed, across, base, pin.panelSize.x, pin.panelSize.y);
    // Continuous cast bands use two randomly offset crops and crossfade at the
    // cell boundaries. A 72 m parapet must not repeat every one scan width.
    bool band = IsFacadeBand(pin.panelSize);   // shader_shared.h, shared with geomtest
    float axis = abs(pin.Ng.y) > 0.9 ? dot(pin.wpos.xz, float2(0.73, 0.68))
                                    : dot(pin.wpos, pin.T);
    float cell = floor(axis / 1.9);
    if (band) frame = ScanUvFrame(pin.seed + cell * 0.73, SCAN_UPRIGHT);
    float2 uv = ScanApply(frame, surfaceUv);
    float2 dx = ddx(surfaceUv), dy = ddy(surfaceUv);
    float3 scanMean = PanelScanMean(set);
    float3 scan;
    float2 uvDx = FacadeScanDelta(frame, dx);
    float2 uvDy = FacadeScanDelta(frame, dy);
    SampleFacadeScan(set, frame, uv, uvDx, uvDy, scan, normal, arm);
    float3 eye = pin.wpos - g.cameraPos;
    float nearHeight = 1.0 - smoothstep(144.0, 400.0, dot(eye, eye));
    if (band)
    {
        float mixCrop = smoothstep(0.72, 1.0, frac(axis / 1.9));
        [branch] if (mixCrop > 0.0)
        {
            ScanFrame next = ScanUvFrame(pin.seed + (cell + 1.0) * 0.73, SCAN_UPRIGHT);
            float3 nextScan, nextNormal, nextArm;
            SampleFacadeScan(set, next, ScanApply(next, surfaceUv),
                             FacadeScanDelta(next, dx), FacadeScanDelta(next, dy),
                             nextScan, nextNormal, nextArm);
            scan = lerp(scan, nextScan, mixCrop);
            normal = lerp(normal, nextNormal, mixCrop);
            arm = lerp(arm, nextArm, mixCrop);
        }
    }
    float grain = dot(scan / scanMean, float3(0.218, 0.714, 0.068));
    float relief = 0.65;
    [branch] if (set == TEXSET_PRECONCRETE && !band)
    {
        // A 1-464 panel's face is a crushed-stone facing under a thin cement skin, not paint: the configured scan
        // only calibrates the mean (its paint flakes read as polka dots). The skin is the cast-concrete scan
        // (set 9: its own pinholes and a few voids); where weather wore it away the facing shows, taken from the
        // asphalt scan's stones (set 3) at 1.4 m, luminance only. Each scan is divided by its own 1x1 mip, so the
        // mean is exact with no constant to drift.
        // Each panel its own crop of both scans (a seeded offset on top of the frame), so set 9's one long crack
        // cannot line up on neighbouring panels.
        float2 own = float2(PanelExposure(pin.seed + 0.37), PanelExposure(pin.seed + 0.53)) * 7.0;
        float2 skinUv = ScanApply(frame, surfaceUv * (2.71 / PANEL_SKIN_M) + own);
        float2 aggUv = ScanApply(frame, surfaceUv * (2.71 / 1.4) + own.yx);
        float2 sdx = uvDx * (2.71 / PANEL_SKIN_M), sdy = uvDy * (2.71 / PANEL_SKIN_M);
        float2 adx = uvDx * (2.71 / 1.4), ady = uvDy * (2.71 / 1.4);
        // One loop pass inside a quarter, two on a seam, four only where the seams cross (behind the window on most
        // panels). Each crop's share grows with its own relief, which roughens the seam; the rest is a fade, so a crack
        // thins out instead of stopping.
        float2 halves = PanelHalves(pin.panelPos.x, pin.panelPos.y, pin.panelSize.x, pin.panelSize.y, pin.seed);
        float2 side = ScanShift(frame, PANEL_SIDE_SHIFT), up = ScanShift(frame, PANEL_UP_SHIFT);
        PanelLayer lay = (PanelLayer)0;
        float total = 0.0;
        [loop] for (uint crop = 0u; crop < 4u; ++crop)
        {
            float right = float(crop & 1u), upper = float(crop >> 1u);
            float share = lerp(1.0 - halves.x, halves.x, right) * lerp(1.0 - halves.y, halves.y, upper);
            [branch] if (share <= 0.0) continue;
            float2 at = right * side + upper * up;
            PanelLayer one = SamplePanelLayer(frame, skinUv + at, sdx, sdy, aggUv + at.yx, adx, ady);
            share *= exp2(4.0 * one.skinH);
            lay.skin += share * one.skin;
            lay.agg += share * one.agg;
            lay.skinN += share * one.skinN;
            lay.aggN += share * one.aggN;
            lay.skinH += share * one.skinH;
            lay.aggH += share * one.aggH;
            total += share;
        }
        float each = 1.0 / total;
        lay.skin *= each; lay.agg *= each; lay.skinN *= each; lay.aggN *= each; lay.skinH *= each; lay.aggH *= each;
        float3 skin = lay.skin, agg = lay.agg, skinN = lay.skinN, aggN = lay.aggN;
        float skinH = lay.skinH, aggH = lay.aggH;
        float3 skinMean = TexSetMap(TEXSET_CONCRETE_006, TEXMAP_ALBEDO).SampleLevel(sWrap, skinUv, 16.0).rgb;
        float3 aggMean = TexSetMap(TEXSET_ASPHALT, TEXMAP_ALBEDO).SampleLevel(sWrap, aggUv, 16.0).rgb;
        float3 lw = float3(0.218, 0.714, 0.068);
        float gSkin = dot(skin, lw) / max(dot(skinMean, lw), 1e-3);
        float gAgg = dot(agg, lw) / max(dot(aggMean, lw), 1e-3);
        // How much skin is gone: the panel's own exposure (cast batch, orientation), more toward its foot where
        // splash and frost work hardest.
        // Height inside the panel. It was the foot's height above the street, so only ground-floor panels were worn at the foot.
        float base01 = saturate(pin.panelPos.y / max(pin.panelSize.y, 0.5));
        float worn = saturate(lerp(0.45, 0.85, PanelExposure(pin.seed + 0.29)) + 0.2 * (1.0 - base01));
        float facing = HeightBlend(skinH, aggH, worn, 0.35);
        // Facing stones at half their scan contrast (crushed granite, lighter than road stone), skin at 0.8.
        float gFacing = lerp(1.0, gAgg, 0.55) * 1.02;
        float gSkinC = lerp(1.0, gSkin, 0.8);
        grain = lerp(gSkinC, gFacing, facing);
        // The facing is relief, not only colour: its stones (4-8 mm at this scale) catch a low sun. The two slopes
        // add (the skin sits on the stones), the stones' weighted by how much of them shows.
        normal = normalize(float3(skinN.xy * (1.0 - 0.5 * facing) + aggN.xy * lerp(0.45, 1.1, facing), skinN.z));
        relief = 1.0;
        arm.r = lerp(1.0, aggH, 0.5 * facing);
        pin.panelHeight = lerp(skinH, aggH, facing);
    }
    // Each panel was cast from its own batch and has weathered on its own: a tone of +-15 % and a shift between
    // grey and beige, from its seed (the photo's panels differ that much side by side).
    float tone = band ? 1.0 : lerp(0.74, 1.16, PanelExposure(pin.seed + 0.07));   // a per-panel constant after the fetch
    float warmth = band ? 0.0 : 0.12 * (PanelExposure(pin.seed + 0.61) - 0.5);
    // Generic concrete still samples its configured set. Only this building
    // route uses the panel candidate, recalibrated to the concrete base tint.
    float3 tintReference = pin.material == MAT_CONCRETE ? float3(0.26738, 0.23665, 0.16052) : scanMean;
    alb = tintReference * tone * float3(1.0 + 0.5 * warmth, 1.0 + 0.25 * warmth, 1.0 - warmth) *   // grey <-> ochre
          lerp(1.0, grain, PanelScanContrast(set));
    normal.xy *= relief;
    arm.g = lerp(0.83, arm.g, 0.65);
    arm.b = 0.0;
    [branch] if (!band && nearHeight > 0.0 && set != TEXSET_PRECONCRETE)
        pin.panelHeight = lerp(0.5, TexSetHeightMap(set).SampleGrad(sWrap, uv, uvDx, uvDy), nearHeight);
}

// Preserve the previous scene entry point until the coordinator hook lands.
void ShadePanelScan(inout PixelIn pin, float tileMeters, out float3 alb, out float3 normal, out float3 arm)
{
    ShadePanelScan(pin, TEXSET_PRECONCRETE, tileMeters, alb, normal, arm);
}

// A streak starts at a known edge or gap. Its two sides are asymmetric,
// and it tracks a slightly crooked vertical path as the film breaks up.
float CausalStain(float offset, float below, float width, float reach, float seed)
{
    if (below <= 0.0 || below >= reach || abs(offset) > 1.5 * width) return 0.0;
    float bend = (VNoise(float2(seed * 11.0, below * 4.3)) - 0.5) *
                 width * saturate(below * 9.0);
    float side = offset < bend ? width : width * 0.68;
    return (1.0 - smoothstep(side * 0.24, side, abs(offset - bend))) * PanelRunoff(below, reach);
}

// A ledge is a continuous source, but concentrated drips only start at its
// low points. Work in world metres so the film can cross a panel boundary.
float EdgeStains(float across, float below, float pitch, float seed)
{
    if (below <= 0.0 || below >= 1.49) return 0.0;
    float cell = floor(across / pitch);
    float low = PanelExposure(cell + seed);
    float offset = (frac(across / pitch) - lerp(0.25, 0.75, low)) * pitch;
    float collection = lerp(0.42, 1.0, PanelExposure(cell + seed + 0.41));
    return max(0.23 * PanelRunoff(below, 0.53),
               collection * CausalStain(offset, below, lerp(0.04, 0.138, low), lerp(0.62, 1.49, low), low));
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

uint BuildingMetalScan(PixelIn pin)
{
    FacadeMetalPoint metalInput = {pin.wpos, pin.windowRect.rgb, pin.Ng.y, pin.panelSize.x,
                              pin.panelPos.x, pin.windowRect.z, pin.extra.y, pin.seed,
                              pin.material, pin.flags};
    return FacadeMetalSet(metalInput);
}

void ShadeBuildingMetal(PixelIn pin, uint set, out float3 alb, out float3 normal, out float3 arm)
{
    float span = set == TEXSET_METAL_PLATE ? 0.5 : (set == TEXSET_RUSTY_PAINT ? 2.2 : 2.0);
    ScanFrame frame = ScanUvFrame(pin.seed, SCAN_UPRIGHT);
    // Corrugation geometry is already present. Read across it in continuous
    // building metres so each 4 cm mesh strip does not restart the scan.
    bool profiled = set == TEXSET_SHUTTER || set == TEXSET_CORRUGATED;
    float across = abs(pin.Ng.z) > abs(pin.Ng.x) ? pin.wpos.x : pin.wpos.z;
    float2 metres = profiled ? float2(across, -pin.wpos.y) : float2(pin.uv.x, -pin.uv.y);
    float2 uv = ScanApply(frame, metres / span);
    alb = TexSetAlbedo(set, uv);
    normal = ScanNormal(frame, TexSetNormalMap(set, uv));
    normal.xy *= profiled ? 0.32 : (set == TEXSET_METAL_PLATE ? 0.55 : 0.38);
    arm = TexSetArm(set, uv);
    float pY = pin.wpos.y;
    float storeyY = frac((pY - 1.2) / 2.8) * 2.8;
    bool porch = pin.material == MAT_PAINTED_METAL;
    // Catch rust where water collects at the base, the low streaks below
    // the flashing and the porch post shoe.
    float localBase = porch ? pY : (pY < 1.2 ? pY - 0.3 : storeyY);
    float pond = 1.0 - smoothstep(0.035, porch ? 0.38 : 0.24, localBase);   // the porch post foot stands in slush
    float lip = profiled ? EdgeStains(across, 1.03 - storeyY, 0.38, pin.seed) : 0.0;
    if (porch && pY >= 2.60 && pin.windowRect.b > pin.windowRect.g)
        lip = EdgeStains(across, 2.80 - pY, 0.37, pin.seed);
    float rust = saturate(max(pond, lip) * (0.52 + 0.42 * arm.g));
    if (porch)
    {
        // The scan's paint is red oxide, so chroma cannot tell rust from paint. Its failures are the dark run-down
        // streaks and blistered patches: much darker than the scan's own mean (its 1x1 mip). Paint keeps the scan's
        // grain as grey so the generator's colour (windowRect) tints it; bare metal and rust keep a rust colour,
        // divided by that tint so the multiply in scene.hlsl gives it back. Failure grows from the drip edge and the
        // post shoe (pond, lip), reaching first into the scan's own darkest spots.
        float grain = dot(alb, float3(0.2126, 0.7152, 0.0722));
        float scanMean = dot(TexSetMap(set, TEXMAP_ALBEDO).SampleLevel(sWrap, uv, 16.0).rgb, float3(0.2126, 0.7152, 0.0722));
        float dark = saturate((0.72 - grain / max(scanMean, 1e-3)) * 2.5);
        // Where water stands or leaves: the post feet (pond), the drip line (lip) and the fascia's lower edge.
        float lowerEdge = pY >= 2.5 ? 1.0 - smoothstep(2.56, 2.70, pY) : 0.0;
        float exposure = max(max(pond, lip), lowerEdge);
        float bare = saturate(dark * smoothstep(0.05, 0.6, exposure) + 0.12 * dark);
        float3 tint = max(pin.windowRect.rgb, 0.04);
        float3 paint = 0.65 + 0.85 * grain;
        float3 rustCol = float3(0.30, 0.15, 0.08) * saturate(grain / max(scanMean, 1e-3) + 0.35) / tint;
        alb = lerp(paint, rustCol, bare);
        arm.g = lerp(arm.g, 0.88, bare);
        arm.b *= 1.0 - bare;
        rust = 0.0;   // already in the colour
    }
    alb *= lerp(1.0, float3(0.64, 0.37, 0.23), rust);
    arm.g = lerp(arm.g, 0.89, rust * 0.75);
    arm.b *= 1.0 - rust;
}

void WeatherFacade(PixelIn pin, inout float3 albedo, inout float rough, inout float3 N)
{
    float2 p = pin.panelPos;
    float2 size = pin.panelSize;
    float4 opening = pin.windowRect;
    float wet = saturate(g.wetness);
    float old = Reveal(0.12, 0.74);
    float across = dot(pin.wpos, pin.T);
    float roofY = FacadeRoof(pin);
    float stain = 0.0;
    if (abs(pin.Ng.y) < 0.25)
    {
        if ((pin.flags & VF_FACADE) != 0u)
        {
            // The cover boundary is the next actual horizontal joint above
            // this point. The joint at the base of this panel cannot stain it.
            float topJoint = size.y - p.y;
            if (pin.material == MAT_PANEL)
            {
                stain = 0.73 * EdgeStains(across, topJoint, 0.52, pin.seed);
                // Dirt held along the joints: the mastic stays damp and catches soot, so each panel's border is darker
                // for a few centimetres, more below the horizontal joint (run-off) than beside the vertical ones.
                float side = min(p.x, size.x - p.x), under = topJoint, over = p.y;
                float joint = max(max(exp(-side / 0.05), exp(-under / 0.09)), 0.6 * exp(-over / 0.04));
                stain = max(stain, joint * lerp(0.3, 0.6, PanelExposure(pin.seed + 0.83)));
            }
            if (opening.z > opening.x + 0.05 && opening.y > 0.10)
            {
                float below = opening.y - p.y;
                float exposure = PanelExposure(pin.seed);
                // Concrete drip sills extend 5 cm past rectangular opening.
                bool loggia = opening.z - opening.x > size.x * 0.83;
                float lip = loggia ? 0.0 : 0.05;
                float left = CausalStain(p.x - opening.x + lip, below,
                                        lerp(0.076, 0.174, exposure), 1.45, exposure);
                float right = CausalStain(p.x - opening.z - lip, below,
                                         lerp(0.10, 0.18, exposure), 1.28, 1.0 - exposure);
                stain = max(stain, max(left, right));
                float underLip = step(opening.x - lip, p.x) * step(p.x, opening.z + lip);
                stain = max(stain, underLip * 0.46 * EdgeStains(across, below, 0.38, pin.seed + 1.7));
                // One broad drip per window where the sill's water leaves it: its place, width, length and strength
                // from the window's own seed, so no two windows share a stain.
                float wSeed = pin.seed + 2.3;
                float at = lerp(opening.x + 0.15, opening.z - 0.15, PanelExposure(wSeed));
                float drip = CausalStain(p.x - at, below, lerp(0.12, 0.26, PanelExposure(wSeed + 0.1)),
                                         lerp(0.7, 1.9, PanelExposure(wSeed + 0.2)), PanelExposure(wSeed + 0.3));
                stain = max(stain, drip * lerp(0.7, 1.0, PanelExposure(wSeed + 0.4)));
                if (loggia)
                    stain = max(stain, max(
                        CausalStain(p.x - opening.x, opening.w - p.y, 0.17, 1.49, exposure),
                        CausalStain(p.x - opening.z, opening.w - p.y, 0.16, 1.40, exposure)));
            }
            stain = max(stain, 0.6 * EdgeStains(across, roofY + 0.9 - pin.wpos.y, 0.72, 6.2));
        }
        else if ((pin.flags & VF_LOGGIA) != 0u && opening.w > opening.y)
        {
            float lipY = pin.extra.y > 0.09 ? opening.w : opening.y;
            stain = EdgeStains(across, lipY - p.y, 0.44, pin.seed + 0.81);
        }
        else if (size.x < 0.1)
        {
            float ledge = pin.wpos.y < 1.21 ? 1.2 : roofY + 0.9;
            stain = EdgeStains(across, ledge - pin.wpos.y, 0.62, 3.20);
        }
    }
    else if (pin.material == MAT_CONCRETE && size.x < 0.1 && pin.wpos.y <= 1.205)
    {
        // The narrow plinth ledge holds dirt in its pits before it spills.
        stain = 0.22;
    }

#ifdef STALWART_PANEL_SCAN_HOOK
    float height = pin.panelHeight;
#else
    float height = 0.5;
#endif
    float deposit = HeightBlend(height, 0.5, saturate(stain), 0.50);
    albedo *= 1.0 - deposit * lerp(0.68, 0.81, old) * float3(0.99, 1.00, 1.02);
    // Fifty winters of district-heating soot: a film over the whole face, heavier toward the ground (splash, traffic)
    // and varying per panel with its exposure. It settles in the facing's hollows first (height), so up close it is
    // grain and from 30 m a darker, warmer, uneven tone.
    // Not gated by the age reveal: the film is what makes the building old at every distance and every age setting.
    // A band below each horizontal joint (the joint above sheds dirty water first) gives the floors their banding.
    if ((pin.flags & VF_FACADE) != 0u && abs(pin.Ng.y) < 0.25)
    {
        float low = exp(-max(pin.wpos.y - 1.2, 0.0) / 9.0);
        float band = exp(-max(size.y - p.y, 0.0) / 0.45);
        float film = (0.2 + 0.14 * PanelExposure(pin.seed + 0.91)) * (0.65 + 0.6 * low) + 0.14 * band;
        float soot = saturate(film * lerp(1.25, 0.75, height));
        albedo *= 1.0 - soot * float3(0.96, 1.0, 1.06);
    }
    rough = lerp(rough, lerp(0.91, 0.67, wet), deposit * 0.48);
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
// ---- window joinery (MAT_FRAME) on the painted-wood scan ---------------------------------
// Set 14 (wood_peeling_paint_weathered) is dark enamel flaking off softwood. Its paint and wood separate cleanly by
// chroma: (R-B)/(R+G+B) is about -0.04 on the enamel and 0.33 on the wood (linear; measured on 6000 texels). The
// scan's height is the board's warp, not the paint, so the peel is read from colour.
// The peel comes in islands, as in wooden_window_peeling_paint.jpg: the wood mask at a coarse mip (64 texels, about
// 2.4 cm of frame) is the island field, cut by a sharp threshold, with the fine mask only roughening the island edges.
// Where the threshold sits is set by the frame's real exposure: run-off down to the bottom rail and the sill bead,
// up-facing faces, the head and the reveal depth (sheltered).
// Distance: near, the threshold's edge is one pixel wide (fwidth of the field). Far, averaging the field before the
// threshold would pull it to its mean and change how much is bare (measured: -8 % albedo at 30 m), so the bare
// fraction blends to the scan's own coverage curve FramePeelCoverage(t), the exact area mean of the near threshold.
// Measured with review/windows/peel_cdf.py; the window's mean albedo then holds from 2 m to 30 m.
// Grain runs along each member's length: the scan's grain is along x, so stiles and jambs read it turned 90 degrees.
static const float FRAME_TILE = 0.76;    // [textures] set14 tile (m)
static const float FRAME_ISLAND_MIP = 6.0;

float FrameWoodMask(float3 c) { return smoothstep(0.10, 0.22, (c.r - c.b) / max(c.r + c.g + c.b, 1e-3)); }

bool FrameVertical(PixelIn pin)
{
    float4 w = pin.windowRect;
    if (w.z - w.x < 0.05) return false;
    float x = pin.panelPos.x;
    if (w.w - w.y > BALCONY_DOOR_MIN_H)
    {   // a balcony door: jambs and stiles at the sides, upright cladding boards below; no mullion
        float y = pin.panelPos.y - w.y;
        return (min(x - w.x, w.z - x) < 0.105 || (y > BALCONY_DOOR_FOOT && y < BALCONY_DOOR_RAIL)) && abs(pin.Ng.y) < 0.5;
    }
    float mid = 0.5 * (w.x + w.z);
    return min(min(x - w.x, w.z - x), abs(x - mid) + 0.0275) < 0.11 && abs(pin.Ng.y) < 0.5;
}

// out: the scan's albedo, its normal turned with the grain, and its ARM, whose g and b ShadeFrame reuses (it sets the
// joinery's roughness and metalness itself): b = the island field (0..1), g = the threshold's half-width.
void ShadeFrameScan(PixelIn pin, out float3 alb, out float3 normal, out float3 arm)
{
    ScanFrame frame = ScanUvFrame(pin.seed + 0.17, SCAN_UPRIGHT);
    float2 st = float2(pin.uv.x, -pin.uv.y);
    bool vertical = FrameVertical(pin);
    st = vertical ? float2(st.y, -st.x) : st;
    float2 uv = ScanApply(frame, st / FRAME_TILE);
    Texture2D albMap = TexSetMap(TEXSET_PAINTED_WOOD, TEXMAP_ALBEDO);
    alb = albMap.Sample(sWrap, uv).rgb;
    float3 n = ScanNormal(frame, TexSetNormalMap(TEXSET_PAINTED_WOOD, uv));
    normal = vertical ? float3(n.y, -n.x, n.z) : n;
    arm = TexSetArm(TEXSET_PAINTED_WOOD, uv);
    float lod = albMap.CalculateLevelOfDetail(sWrap, uv);
    float coarse = FrameWoodMask(albMap.SampleLevel(sWrap, uv, max(FRAME_ISLAND_MIP, lod)).rgb);
    float field = saturate((coarse - 0.08) / 0.55) + 0.18 * (FrameWoodMask(alb) - 0.33);
    arm.b = saturate(field);
    arm.g = saturate((lod - (FRAME_ISLAND_MIP - 2.0)) / 2.5);       // 0 near; 1 once a pixel spans an island
}

// Fraction of the scan's texels whose island field exceeds t (review/windows/peel_cdf.py over set 14, 2k; within
// 0.01 of the measured curve). The field is bimodal: a third of the texels are whole film, 45 % bare, the rest even.
float FramePeelCoverage(float t)
{
    return t < 0.15 ? lerp(0.665, 0.59, t / 0.15)
         : t < 0.90 ? lerp(0.59, 0.445, (t - 0.15) / 0.75)
         : 0.445 * saturate((1.0 - t) / 0.10);
}

// Mean crack fraction over the film texels left by threshold t (review/windows/peel_cdf.py, same scan): about 11 % of
// the film is crack where little is left, 5 % where the film is whole.
float FrameCrackMean(float t)
{
    return t < 0.9 ? lerp(0.115, 0.09, t / 0.9) : lerp(0.09, 0.05, saturate((t - 0.9) / 0.1));
}

void ShadeFrame(PixelIn pin, float3 texAlbedo, float2 island, inout float3 albedo, inout float rough, inout float metal)
{
    float far = island.x, field = island.y;   // ShadeFrameScan's arm.gb
    float pick = HashF(pin.seed + 0.123);
    float3 paint = pick < 0.5 ? float3(0.60, 0.59, 0.55)      // faded white enamel
                 : pick < 0.82 ? float3(0.20, 0.12, 0.075)    // brown varnish/paint
                 : float3(0.30, 0.28, 0.25);                  // bare grey weathered wood
    // Exposure from the frame's place in the opening.
    float4 w = pin.windowRect;
    bool inWindow = w.z - w.x > 0.05;
    float fromSill = inWindow ? max(pin.panelPos.y - w.y, 0.0) : 1.0;
    float fromHead = inWindow ? max(w.w - pin.panelPos.y, 0.0) : 1.0;
    float runoff = exp(-fromSill / 0.10);                           // the bottom rail and sill bead stay wet
    float up = saturate(pin.Ng.y * 2.0);                            // rain and snow lie on up-facing faces
    float head = exp(-fromHead / 0.15) * saturate(-pin.Ng.y * 2.0 + 0.6);
    float reveal = saturate((pin.extra.y - 0.13) / 0.07);           // deep in the reveal: sheltered
    float age = lerp(0.55, 1.25, HashF(pin.seed + 0.31));           // years since the last repaint
    // A balcony door is also worn by people: shoes on the bottom rail and the boards' feet, hands round the handle.
    if ((pin.flags & VF_INNER_PANE) != 0u)
        runoff = up = 0.0;                                          // the side toward the room (MarkRoomSide)
    float kick = 0.0, hand = 0.0, joint = 0.0;
    float px = fwidth(pin.panelPos.x);
    if (inWindow && w.w - w.y > BALCONY_DOOR_MIN_H)
    {
        if ((pin.flags & VF_INNER_PANE) == 0u && fromSill > BALCONY_DOOR_FOOT + 0.01 && fromSill < BALCONY_DOOR_RAIL - 0.01)   // inside the beads
        {   // dirt in the V joints of the boards: the pixel's exact share of joint (8 mm each), its mean once a pixel
            // spans a board, so the door keeps its albedo with distance
            float wide = (w.z - w.x - 2.0 * BALCONY_DOOR_BOARDS_IN) / BALCONY_DOOR_BOARDS;
            float at = (pin.panelPos.x - w.x - BALCONY_DOOR_BOARDS_IN) / wide;
            float off = abs(frac(at + 0.5) - 0.5) * wide;
            bool inner = at > 0.5 && at < BALCONY_DOOR_BOARDS - 0.5;
            float wpx = max(px, 1e-4);
            float share = max(min(off + 0.5 * wpx, 0.004) - max(off - 0.5 * wpx, -0.004), 0.0) / wpx;
            joint = inner ? lerp(share, 0.008 / wide, saturate(2.0 * px / wide - 1.0)) : 0.0;
        }
        kick = 1.0 - smoothstep(0.12, 0.34, fromSill + 0.10 * (VNoise(float2(pin.panelPos.x * 11.0, pin.seed * 31.0)) - 0.5));
        float2 grip = float2(pin.panelPos.x - (w.z - BALCONY_DOOR_HANDLE_IN), fromSill - (BALCONY_DOOR_THRESHOLD + 1.0));
        hand = exp(-dot(grip * float2(14.0, 8.0), grip * float2(14.0, 8.0)));
    }
    float exposure = saturate(age * (0.04 + 0.96 * max(max(runoff, up), max(0.45 * kick, 0.35 * hand))) * (1.0 - 0.6 * head)
                              * (1.0 - 0.5 * reveal));
    float t = lerp(1.12, 0.22, exposure);   // sheltered: above the highest field, so the film is whole
    float edge = max(fwidth(field), 0.02);
    float near = saturate((field - t) / (2.0 * edge) + 0.5);
    float bareMask = pick < 0.82 ? lerp(near, FramePeelCoverage(t), far) : 1.0;
    // The surviving film is 30 years old: greyed by dirt, crazed, and packed with dirt in the concave corners
    // (wooden_window_peeling_paint.jpg). The crazing is the scan's own crack detail: the texels whose fine colour reads
    // as wood inside one of the scan's paint islands (low field), filled here with dark dirt. The mask of a filtered
    // colour is not its filtered mask, so far away the crack fraction blends to its measured mean over the film
    // (FrameCrackMean; without it the window lost 15 % albedo at 30 m).
    float lum = Luma(texAlbedo);
    float fineWood = FrameWoodMask(texAlbedo);
    float crack = lerp(fineWood * (1.0 - smoothstep(0.10, 0.40, field)), FrameCrackMean(t), far);
    float3 film = paint * lerp(1.0, 0.80, saturate(age - 0.4)) * float3(1.0, 0.99, 0.95);   // grey-brown grime film
    float3 enamel = lerp(film * clamp(lum / 0.035, 0.92, 1.08), float3(0.10, 0.095, 0.085), 0.75 * crack);
    enamel *= lerp(0.62, 1.0, smoothstep(0.35, 0.90, pin.ao));     // dirt in the rebates and corners (baked AO)
    float3 wood = lerp(texAlbedo / max(lum, 1e-3) * 0.34, float3(0.36, 0.35, 0.33), 0.85) * clamp(lum / 0.10, 0.6, 1.4);
    albedo = lerp(enamel, wood, bareMask);
    albedo *= lerp(0.80, 1.0, saturate(fromSill / 0.09));           // dirt on the bottom rail against the glass
    albedo *= 1.0 - 0.30 * kick * smoothstep(0.45, 0.80, VNoise(float2(pin.panelPos.x * 9.0, fromSill * 28.0) + pin.seed * 11.0));
    albedo *= lerp(1.0, 0.45, joint);
    albedo *= lerp(float3(1.0, 1.0, 1.0), float3(0.70, 0.66, 0.60), 0.6 * hand);   // skin grease and dirt round the handle
    rough = lerp(pick < 0.5 ? 0.45 : 0.55, 0.88, bareMask);
    metal = 0.0;
}

// ---- PVC replacement windows (MAT_PVC_FRAME) -----------------------------------------------
// Extruded white PVC is nearly featureless at window scale: its faint striations run along the extrusion and are
// below what the eye sees past a metre. Set 15 (a moulded plastic tank) carries moulding lines that would read as
// tile seams across the members, so only its low-frequency colour and roughness are used (mip 6, about 3 cm), as
// the variation of dirt and sheen. UV ageing yellows the profile where it takes sun and water: the sill rail and
// up-facing faces (LBNL: weathered white PVC 0.55-0.71 against 0.80 new; [material.pvc_frame]).
static const float PVC_TILE = 0.98;   // [material.pvc_frame] tile (m)

void ShadePvcScan(PixelIn pin, out float3 alb, out float3 normal, out float3 arm)
{
    float2 uv = float2(pin.uv.x, -pin.uv.y) / PVC_TILE + pin.seed * 3.1;
    Texture2D albMap = TexSetMap(TEXSET_PVC, TEXMAP_ALBEDO);
    alb = albMap.SampleLevel(sWrap, uv, 6.0).rgb;
    normal = float3(0, 0, 1);
    arm = TexSetMap(TEXSET_PVC, TEXMAP_ARM).SampleLevel(sWrap, uv, 6.0).rgb;
}

void ShadePvc(PixelIn pin, inout float3 albedo, inout float rough)
{
    float4 w = pin.windowRect;
    bool inWindow = w.z - w.x > 0.05;
    float fromSill = inWindow ? max(pin.panelPos.y - w.y, 0.0) : 1.0;
    float age = HashF(pin.seed + 0.41);
    float yellow = saturate((0.35 + 0.65 * age) * max(exp(-fromSill / 0.12), 0.7 * saturate(pin.Ng.y * 2.0)));
    albedo *= lerp(float3(1.0, 1.0, 1.0), float3(0.97, 0.92, 0.80), yellow);
    // Grey grime: the baked AO is lowest where a member meets the gasket and in the inner corners, which is where
    // dust packs on a profile; rain carries it to the bottom rail and the bottom corners. Grey, not brown: urban
    // soot on a smooth plastic.
    float grime = (0.4 + 0.6 * age) * saturate((1.0 - smoothstep(0.45, 0.95, pin.ao)) + 0.6 * exp(-fromSill / 0.06));
    albedo = lerp(albedo, albedo * float3(0.62, 0.62, 0.63), saturate(grime));
    // Gloss: the scan's low-frequency roughness (ShadePvcScan) already varies it; the grime dulls the sheen.
    rough = saturate(rough * lerp(1.0, 1.2, yellow) + 0.25 * grime);
}

// ---- snow: shaders/snow.hlsli (ApplySnow) ------------------------------------------------
#include "snow.hlsli"

// ---- bark and its snow: shaders/bark.hlsli (scenery track; ShadeBark, BarkSnow) ----------------
#include "bark.hlsli"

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
// Share of the resulting coat that is film, when a film of coverage `film` lies on a surface already coated to `coat`
// (glaze, snow glint): it is seen on what the older coat leaves bare. The coat's roughness, f0 and normal mix by this
// share, never by the film's coverage: coverage says how much coat there is (Surface.coat), not what it is made of. On
// a bare surface the share is 1, so a thin film is as rough as a full one.
float FilmShare(float coat, float film)
{
    float added = film * (1.0 - coat);
    return added / max(coat + added, 1e-4);
}

// Share of the rain a face can take by the way it points: a wall or anything facing up all of it, a face turned down (a
// canopy's or a slab's underside) none. A soft ramp on the geometric normal, so a rough or sloped face does not flip.
float RainReach(float ngY) { return 1.0 - smoothstep(0.1, 0.6, -ngY); }

void ApplyWetness(PixelIn pin, inout Surface s, float snow, float cavity)
{
    if (g.wetness <= 0.0) return;
    float up = smoothstep(0.3, 0.9, pin.Ng.y);
    float wet = g.wetness * lerp(0.25, 1.0, up) * (1.0 - snow) * RainReach(pin.Ng.y);
    // A door under a canopy gets no rain film: no rain reaches it (rain shelter, shader_shared.h, Vertex.panelPos.y).
    // A lamp then shows only in the enamel's own broad lobe.
    if (pin.material == MAT_PAINTED_METAL && pin.panelSize.x == 0.0 && pin.panelSize.y == 0.0)
        wet *= 1.0 - saturate(pin.panelPos.y);
    // Chalked yard enamel (YARD_ENAMEL, street_mat.hlsli) soaks the rain up; no film stands on it to mirror a lamp.
    if (pin.material == MAT_PAINTED_METAL && pin.panelSize.y < -2.5)
        wet *= 0.15;
    float por = Porosity(pin.material);
    s.albedo *= lerp(1.0, 0.62, wet * por);
    s.rough = lerp(s.rough, s.rough * lerp(0.92, 0.8, up), wet * por);

    // the film: continuous on flat ground and on sealed paint (water sheets and beads), patchy on walls
    float film = wet * lerp(0.45, 1.0, up) * lerp(1.0, 0.8, por);
    if (pin.material == MAT_BARK) film *= up;   // cork soaks it up; a film over the furrows sparkles
    float filmRough = lerp(WET_FILM_ROUGH_DAMP, WET_FILM_ROUGH_FULL, saturate(wet * up));
    float3 filmN = normalize(lerp(s.N, pin.Ng, 0.5 * up));   // water levels the bumps it covers
    float share = FilmShare(s.coat, film);
    s.coatRough = lerp(s.coatRough, filmRough, share);
    s.coatF0 = lerp(s.coatF0, 0.02, share);
    s.coatN = normalize(lerp(s.coat > 0.0 ? s.coatN : filmN, filmN, share));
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
        s.coatRough = lerp(s.coatRough, WET_FILM_ROUGH_FULL, edge * share);   // the film's part only, not a snow glint's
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

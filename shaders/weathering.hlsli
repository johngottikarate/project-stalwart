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
    float3 mapped = TexSetMap(set, TEXMAP_NORMAL).SampleGrad(sWrap, uv, dx, dy).xyz * 2.0 - 1.0;
    normal = ScanNormal(frame, mapped);
    arm = TexSetMap(set, TEXMAP_ARM).SampleGrad(sWrap, uv, dx, dy).rgb;
}

float2 FacadeScanDelta(ScanFrame frame, float2 delta)
{
    return ScanApply(frame, delta) - float2(frame.ox, frame.oy);
}

void ShadePanelScan(inout PixelIn pin, uint set, float tileMeters, out float3 alb, out float3 normal, out float3 arm)
{
    float across = dot(pin.wpos, pin.T) - pin.panelPos.x;
    float base = pin.wpos.y - pin.panelPos.y;
    float2 surfaceUv = float2(pin.uv.x, -pin.uv.y) / max(tileMeters, 0.01);
    ScanFrame frame = PanelScanFrame(pin.seed, across, base, pin.panelSize.x, pin.panelSize.y);
    // Continuous cast bands use two randomly offset crops and crossfade at the
    // cell boundaries. A 72 m parapet must not repeat every one scan width.
    bool band = pin.panelSize.x < 0.1;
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
    float relief = set == TEXSET_PRECONCRETE ? lerp(0.40, 0.61, smoothstep(0.67, 0.96, grain)) : 0.65;
    if (set == TEXSET_PRECONCRETE)
    {
        // Preserve the fine scan grain while soft-knee compression keeps
        // deep paint fissures from reading as a second network of seams.
        float detail = grain - 1.0;
        grain = 1.0 + detail / (1.0 + 1.25 * abs(detail));
    }
    float tone = band ? 1.0 : PanelTone(pin.seed);
    float warmth = band ? 0.0 : 0.04 * (PanelExposure(pin.seed + 0.61) - 0.5);
    // Generic concrete still samples its configured set. Only this building
    // route uses the panel candidate, recalibrated to the concrete base tint.
    float3 tintReference = pin.material == MAT_CONCRETE ? float3(0.26738, 0.23665, 0.16052) : scanMean;
    alb = tintReference * tone * float3(1.0 + warmth, 1.0 - 0.2 * warmth, 1.0 - warmth) *
          lerp(1.0, grain, PanelScanContrast(set));
    normal.xy *= relief;
    arm.g = lerp(0.83, arm.g, 0.65);
    arm.b = 0.0;
    [branch] if (!band && nearHeight > 0.0)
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
    float pond = 1.0 - smoothstep(0.035, 0.24, localBase);
    float lip = profiled ? EdgeStains(across, 1.03 - storeyY, 0.38, pin.seed) : 0.0;
    if (porch && pY >= 2.60 && pin.windowRect.b > pin.windowRect.g)
        lip = EdgeStains(across, 2.80 - pY, 0.37, pin.seed);
    float rust = saturate(max(pond, lip) * (0.52 + 0.42 * arm.g));
    if (porch)
    {
        float grain = dot(alb, float3(0.2126, 0.7152, 0.0722));
        alb = 0.65 + 0.85 * grain;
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
                stain = 0.73 * EdgeStains(across, topJoint, 0.52, pin.seed);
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

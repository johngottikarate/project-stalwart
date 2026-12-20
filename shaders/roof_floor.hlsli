// roof_floor.hlsli - roofs and the floors people walk on (shading track, phase 2b).
// The fields are shared with the geometry (src/shared/roof_shared.h): block_roof.cpp dishes the treads and chips the
// nosings from Footfall, and the shader polishes, soils and grits the same places from the same function.
//
//   ShadeTreadScan  MAT_TREAD's scan (set 18, concrete_floor_worn_001): a crop and orientation per element from its
//                   seed (ScanUvFrame), sampled with explicit gradients; also returns the scan's height.
//   TreadWear       what walking does, from Footfall and the scan's height: the high points polished first, a film
//                   of tracked-in winter dirt left in the low parts of the walked line, and the sand-salt grit thrown
//                   on the steps (set 19's soil scan, at its own scale) kicked off the line into the hollows, the
//                   ends of the nosings and the back of each tread.
#ifndef STALWART_ROOF_FLOOR_HLSLI
#define STALWART_ROOF_FLOOR_HLSLI
#include "weathering.hlsli"
#include "roof_shared.h"

float2 RoofScanDelta(ScanFrame f, float2 d) { return float2(f.m00 * d.x + f.m01 * d.y, f.m10 * d.x + f.m11 * d.y); }

static const float TREAD_STEEL_TILE = 0.35; // set 2 on the nosing angles: rust blotches of 1-3 cm on a 5 cm leg

void ShadeTreadScan(PixelIn pin, uint set, float tileMeters, out float3 alb, out float3 n, out float3 arm, out float h)
{
    ScanFrame f = ScanUvFrame(pin.seed, SCAN_ALL);
    float2 base = float2(pin.uv.x, -pin.uv.y) / max(tileMeters, 0.01);
    bool steel = pin.windowRect.z > 1.5;
    if (pin.windowRect.z > 2.5)
    {   // the handrail: u along the pipe, v round it (block_roof.cpp swaps Tube's uv), the same rust scan
        set = TEXSET_RUST;
        base = pin.uv / TREAD_STEEL_TILE;
    }
    else if (steel)
    {   // The steel angle: rust from set 2 (rusty_metal_02), blotchy and without direction. Set 10's paint-over-rust
        // scan was tried first: its rust runs are longer than the 5 cm leg and read as a barcode in any orientation.
        // u along the nosing, v from the top of the horizontal leg back and down the vertical leg.
        set = TEXSET_RUST;
        base = float2(pin.panelPos.x, max(pin.extra.y, 0.0) + max(0.05 - pin.panelPos.y, 0.0)) / TREAD_STEEL_TILE;
    }
    float2 uv = ScanApply(f, base);
    float2 dx = RoofScanDelta(f, ddx(base)), dy = RoofScanDelta(f, ddy(base));
    alb = TexSetMap(set, TEXMAP_ALBEDO).SampleGrad(sWrap, uv, dx, dy).rgb;
    n = ScanNormal(f, TexSetNormalMapGrad(set, uv, dx, dy));
    arm = TexSetMap(set, TEXMAP_ARM).SampleGrad(sWrap, uv, dx, dy).rgb;
    h = steel ? arm.r   // set 2 ships no height map: its occlusion marks the pits, where paint goes first
              : TexSetHeightMap(set).SampleGrad(sWrap, uv, dx, dy);
}

static const float TREAD_GRIT_TILE = 1.6;    // set 19 dirt is a 2 m tile; the grit reads a little finer than soil
static const float TREAD_GRIT_ALBEDO = 0.30; // dry sand-salt mix: quartz sand 0.25-0.35 (as albedotest's sand range)

// The nosing angle: yellow safety paint (the reference's) over set 2's rust, whose occlusion says where the film
// holds (smooth steel) and where rust has lifted it (the pits). Feet take the paint off the top first and, in the middle of the
// walked line, scrub the rust off too, leaving bare dark steel; knocks chip the vertical leg at the ends.
void TreadSteel(PixelIn pin, float h, float3 scan, inout float3 albedo, inout float rough, inout float metal)
{
    float across = pin.panelPos.x, toNosing = max(pin.panelPos.y, 0.0);
    float halfWidth = pin.panelSize.x, going = pin.panelSize.y, traffic = pin.windowRect.x;
    float top = smoothstep(0.5, 0.9, pin.Ng.y);
    float footTop = Footfall(across, halfWidth, toNosing, going, traffic);
    float footEdge = Footfall(across, halfWidth, 0.0, going, traffic);
    float impact = NosingImpact(across, halfWidth);
    float keep = lerp(0.85 - 0.45 * impact - 0.35 * footEdge, 1.0 - 1.15 * footTop, top);
    float paint = HeightBlend(1.0 - h, h, saturate(keep), 4.0);
    const float3 lumW = float3(0.2126, 0.7152, 0.0722);
    float3 mean = TexSetMap(TEXSET_RUST, TEXMAP_ALBEDO).SampleLevel(sWrap, float2(0.5, 0.5), 16.0).rgb;
    float grain = clamp(dot(scan, lumW) / max(dot(mean, lumW), 0.02), 0.7, 1.25);
    float3 paintCol = float3(0.50, 0.34, 0.035) * grain;   // weathered yellow enamel (sRGB about 190, 160, 50)
    // Abraded steel: bright grey and rough, scratched by grit in every direction, so it reflects a broad cone of the sky
    // rather than mirroring the dark ground; rust stays in the pits where water sits (the scan's low occlusion).
    float bare = top * smoothstep(0.45, 0.85, footTop) * (1.0 - paint) * smoothstep(0.25, 0.55, h);
    albedo = lerp(lerp(scan, paintCol, paint), float3(0.56, 0.56, 0.57), bare);   // mild steel, F0 about 0.56
    rough = lerp(lerp(rough, 0.55, paint), 0.62, bare);
    metal = bare;
}

// The handrail: one coat of ochre enamel (the reference's) over set 2's rust, lost first in the pits; on top, where
// hands slide along it, the film is rubbed thin to a polished steel line, most near the ends where hands grip.
void TreadRail(PixelIn pin, float h, float3 scan, inout float3 albedo, inout float rough, inout float metal)
{
    const float3 lumW = float3(0.2126, 0.7152, 0.0722);
    float3 mean = TexSetMap(TEXSET_RUST, TEXMAP_ALBEDO).SampleLevel(sWrap, float2(0.5, 0.5), 16.0).rgb;
    float grain = clamp(dot(scan, lumW) / max(dot(mean, lumW), 0.02), 0.8, 1.15);
    float paint = HeightBlend(1.0 - h, h, 0.88, 4.0);
    float3 paintCol = float3(0.42, 0.27, 0.045) * grain;   // weathered ochre enamel
    float top = smoothstep(0.75, 0.97, pin.Ng.y);
    float grip = 0.55 + 0.45 * smoothstep(0.6, 0.0, min(pin.panelPos.x, 0.6));   // hands land near the foot first
    float rub = top * grip * paint * (0.6 + 0.4 * VNoise(float2(pin.panelPos.x * 9.0, pin.seed * 31.0)));
    albedo = lerp(lerp(scan, paintCol, paint), float3(0.60, 0.59, 0.57), rub);
    rough = lerp(lerp(rough, 0.5, paint), 0.32, rub);
    metal = rub;
}

void TreadWear(PixelIn pin, float h, float3 scan, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    if (pin.windowRect.z > 2.5) { TreadRail(pin, h, scan, albedo, rough, metal); return; }
    if (pin.windowRect.z > 1.5) { TreadSteel(pin, h, scan, albedo, rough, metal); return; }
    float across = pin.panelPos.x, toNosing = max(pin.panelPos.y, 0.0);
    float halfWidth = pin.panelSize.x, going = pin.panelSize.y;
    float traffic = pin.windowRect.x, k = pin.windowRect.y, count = max(pin.windowRect.w, 1.0);
    float up = saturate(pin.Ng.y);
    float top = smoothstep(0.3, 0.8, up);
    // On the tread: Footfall itself. On the riser: toe scuffs just below the arris, fading over 3-4 cm.
    float footTop = Footfall(across, halfWidth, toNosing, going, traffic);
    float footRiser = 0.7 * Footfall(across, halfWidth, 0.0, going, traffic) * exp(-max(pin.extra.y, 0.0) / 0.035);
    float foot = lerp(footRiser, footTop, top);

    // Polish: feet wear the scan's high points (the exposed aggregate) first; they turn smoother, not lighter.
    float worn = HeightBlend(1.0 - h, h, 0.85 * foot, 4.0);
    rough = lerp(rough, rough * 0.6, worn);

    // Tracked-in film: slush carried from the yard dries in the low parts of the walked line, most on the lower steps.
    float lower = 1.0 - k / count;
    float film = foot * (1.0 - worn) * (0.55 + 0.45 * lower);
    albedo *= lerp(1.0, float3(0.80, 0.77, 0.73), 0.7 * film);

    // Grit: thrown over the whole flight, kicked off the walked line, gathering where feet do not reach: the hollows,
    // the ends of the nosings and the back of each tread against the next riser.
    float back = smoothstep(going - 0.07, going - 0.005, toNosing);
    float gritMask = saturate((0.30 + 0.30 * lower) * saturate(1.0 - 1.3 * foot) + 0.45 * back +
                              0.35 * NosingImpact(across, halfWidth)) * top;
    [branch] if (gritMask > 0.01)
    {
        ScanFrame gf = ScanUvFrame(pin.seed + 0.41, SCAN_ALL);
        float2 gbase = pin.wpos.xz / TREAD_GRIT_TILE;   // gravity-placed: world plan, not the profile's uv
        float2 guv = ScanApply(gf, gbase);
        float2 gdx = RoofScanDelta(gf, ddx(gbase)), gdy = RoofScanDelta(gf, ddy(gbase));
        float3 galb = TexSetMap(TEXSET_DIRT, TEXMAP_ALBEDO).SampleGrad(sWrap, guv, gdx, gdy).rgb;
        float3 gmean = TexSetMap(TEXSET_DIRT, TEXMAP_ALBEDO).SampleLevel(sWrap, float2(0.5, 0.5), 16.0).rgb;
        float gh = TexSetHeightMap(TEXSET_DIRT).SampleGrad(sWrap, guv, gdx, gdy);
        // grit (B) over the tread (A) where the tread is low and the grit's grains stand high
        float grit = HeightBlend(h, gh, 0.75 * gritMask, 5.0);
        float gl = dot(gmean, float3(0.2126, 0.7152, 0.0722));
        float3 gcol = lerp(float3(1, 1, 1) * dot(galb, float3(0.2126, 0.7152, 0.0722)), galb, 0.35) *
                      (TREAD_GRIT_ALBEDO / max(gl, 0.02));   // the soil scan's grain, greyed toward sand and salt
        albedo = lerp(albedo, saturate(gcol), grit);
        rough = lerp(rough, 0.95, grit);
        N = normalize(lerp(N, pin.Ng, 0.5 * grit));
    }
}

#endif

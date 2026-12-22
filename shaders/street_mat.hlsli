// street_mat.hlsli - street track materials, called by scene.hlsl for MAT_PAINTED_METAL and MAT_SNOW.
// Signature fixed by the coordinator; the street track owns the body.
//
// MAT_PAINTED_METAL: old enamel on steel (canopy posts, drip edges, rails, intercom, lamp heads). The colour comes
//   from the generator (VF_ALBEDO_OVERRIDE: windowRect.rgb albedo, windowRect.a roughness). Paint chips off to rust
//   in patches, rust streaks run down from them, and road grime splashes up the lowest 0.6 m (extra.x = height above
//   the ground). panelSize.y < 0 picks a factory finish instead (FINISH_COATED_STEEL, FINISH_PLASTIC): dishes, air
//   conditioners, intercoms, cables. YARD_ENAMEL and below: brushed paint on refuse containers and tyre swans.
// MAT_SNOW; extra.y selects the kind (street_build.cpp):
//   0 ploughed bank or pile: shaded by ApplySnow in shaders/snow.hlsli from the snow scans (not VF_NO_SNOW; the
//     shape's attributes: panelPos = (road spray, height above the ground), uv in metres, seed per store);
//   kinds 1-3 are VF_NO_SNOW, so ApplySnow leaves them alone:
//   1 trodden path: compacted, brownish, polished where feet land;
//   2 standing water in a settled dip: a 2 % water coat (MaterialSpecular) over the dip's own wet asphalt, ripple;
//   3 icicles: clear ice, bluish where thick;
//   4 snow settled on a parked car (car_model.cpp): a few nights' fall, cleaner than the street's banks, a fine
//     wind-packed crust. Hook for the snow track's rework (shaders/snow.hlsli): replace this branch when it lands.
// Car paint (car_model.cpp sets panelSize.y = 1): single-stage enamel; rust from the rusty_painted_metal scan only
// where cars rust (panelPos.x = exposure: sills, arch lips, door bottoms, valances, screen corners) scaled by age
// (panelPos.y); road spray in panelSize.x = panel id + 0.9 x spray (car_model.h CarPanel; id -1 for wheels, plates).
#ifndef STALWART_STREET_MAT_HLSLI
#define STALWART_STREET_MAT_HLSLI
#include "weathering.hlsli"

static const float3 STREET_SNOW_CLEAN = float3(0.60, 0.62, 0.65);
static const float3 STREET_SNOW_GRIT  = float3(0.26, 0.24, 0.21);
static const float3 STREET_RUST       = float3(0.19, 0.085, 0.04);
static const float3 STREET_GRIME      = float3(0.07, 0.062, 0.055);
static const float3 STREET_SOOT       = float3(0.07, 0.065, 0.06);   // chimney soot on the snow of parked cars (kind 4)

// Car paint. Soviet cars of the 1970s wore single-stage melamine-alkyd enamel (MЛ series, C10 in
// docs/agent-reports/street.md §11): one glossy pigmented layer, no clear coat, so a single sharp GGX lobe is the
// right model; it chalks duller with age (windowRect.a, set from age by the generator). Rust comes from the scan
// (TEXSET_RUSTY_PAINT, set 10): its dark rust texels are revealed through the enamel by HeightBlend where the car
// rusts (panelPos.x exposure x panelPos.y age), so the shapes of the patches, streaks and flakes are photographed,
// not drawn. The scan's streaks run down its image, so it is projected along the car (T) and world up, with an
// upright per-car variation (ScanUvFrame(seed, SCAN_UPRIGHT)). Road spray (encoded in panelSize.x) is the grey
// salt-and-sand crust a winter street throws up, laid in the scan's own pits first.
static const float CAR_RUST_TILE = 2.0;                        // m per repeat of rusty_painted_metal (7 ribs of ~0.28 m)
static const float CAR_SPRAY_TILE = 0.8;                       // m per repeat of asphalt_snow on the car
static const float CAR_SPRAY_DRY_SCALE = 0.85;                 // the dried film is a little darker than road grit
static const float3 CAR_SPRAY_WET = float3(0.075, 0.07, 0.065);

void ShadeCarPaint(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    float3 p = pin.wpos;
    float exposure = saturate(pin.panelPos.x);
    float age = saturate(pin.panelPos.y);
    float panelCode = pin.panelSize.x;
    float panel = floor(panelCode + 1e-4);
    float spray = saturate((panelCode - panel) / 0.9);
    metal = 0.0;
    // Fading differs a little from panel to panel (a replaced wing, a resprayed door).
    albedo *= lerp(0.95, 1.04, HashF(panel * 7.13 + pin.seed * 31.0));

    // Projection: along the car and up the side; on near-horizontal skin (bonnet, roof) along the car and across it.
    float3 Ng = pin.Ng;
    float3 up = abs(Ng.y) < 0.75 ? float3(0, 1, 0) : normalize(pin.B - Ng * dot(pin.B, Ng));
    float3 Bv = normalize(up - Ng * dot(up, Ng));
    float3 Tv = normalize(cross(Bv, Ng));
    float2 uv = float2(dot(p, Tv), dot(p, Bv));
    ScanFrame fr = ScanUvFrame(pin.seed * 7.31 + 0.17, SCAN_UPRIGHT);
    float2 tuv = ScanApply(fr, float2(uv.x, -uv.y) / CAR_RUST_TILE);
    float3 scan = TexSetAlbedo(TEXSET_RUSTY_PAINT, tuv);
    float3 arm = TexSetArm(TEXSET_RUSTY_PAINT, tuv);
    float lum = dot(scan, float3(0.2126, 0.7152, 0.0722));
    // The scan's red-oxide paint reads ~0.13 linear luminance, its rust 0.015-0.05: darkness says "rust here".
    float rustTexel = 1.0 - smoothstep(0.03, 0.11, lum);

    // Rust wanted: exposure x age (sills, arch lips, door bottoms first).
    float want = saturate(exposure * (0.15 + 0.85 * age) * 1.15 - 0.08);
    float w = HeightBlend(0.5, rustTexel, want, 6.0);
    // Paint lifting round the rust: a dull, slightly darker halo where the blend is about to reach.
    float halo = saturate(HeightBlend(0.5, rustTexel, saturate(want * 1.5), 6.0) - w);
    albedo = lerp(albedo, albedo * 0.8, halo * 0.6);
    rough = lerp(rough, rough + 0.2, halo);
    albedo = lerp(albedo, scan, w);
    rough = lerp(rough, saturate(arm.g), w);
    float3 tn = ScanNormal(fr, TexSetNormalMap(TEXSET_RUSTY_PAINT, tuv));
    float3 nScan = normalize(Tv * tn.x + Bv * tn.y + N * max(tn.z, 0.2));
    N = normalize(lerp(N, nScan, 0.6 * w));

    // Road spray: the salt-and-grit film of the asphalt_snow scan (set 6), finer than on the road (tile 0.8 m), dried
    // pale where it is thin and up the panel, wet and dark at the very bottom. It fills the scan's hollows first.
    float h = pin.extra.x;
    float2 suv = ScanApply(ScanUvFrame(pin.seed * 3.7 + 0.61, SCAN_ALL), float2(uv.x, -uv.y) / CAR_SPRAY_TILE);
    float3 grit = TexSetAlbedo(TEXSET_ASPHALT_SNOW, suv);
    float hGrit = saturate((0.5 - TexSetHeight(TEXSET_ASPHALT_SNOW, suv)) * 3.0 + 0.5);   // hollows high, stretched
    float crust = HeightBlend(0.5, hGrit, spray, 2.0);
    float3 sprayCol = lerp(CAR_SPRAY_WET, grit * CAR_SPRAY_DRY_SCALE, smoothstep(0.04, 0.25, h));
    albedo = lerp(albedo, sprayCol, crust * 0.9);
    rough = lerp(rough, 0.9, crust);
}

// Factory-coated sheet steel out of doors (satellite dishes, air-conditioner casings, intercoms): a thin even polyester
// powder coat over galvanised or phosphated steel (docs/agent-reports/shading.md, facade parts). It neither flakes like
// brushed enamel nor yellows like PVC: it dulls, holds dust, and fails first at rims, seams and bolt holes, which is what
// panelPos.x marks. The rust there is the cars' (ShadeCarPaint): the scan's own dark texels, revealed by HeightBlend.
void ShadeCoatedSteel(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    float exposure = saturate(pin.panelPos.x);
    float age = saturate(pin.panelPos.y);
    metal = 0.0;
    float3 Ng = pin.Ng;
    // Dust: a grey film, thickest on faces that look up, and drawn out downwards by rain on upright ones.
    float along = pin.wpos.x + pin.wpos.z;
    float film = VNoise(float2(along * 9.0, pin.wpos.y * 1.7) + pin.seed * 23.0);
    float dust = age * saturate(0.10 + 0.30 * film * film + 0.35 * saturate(Ng.y));
    albedo = lerp(albedo, float3(0.17, 0.155, 0.135), 0.55 * dust);
    rough = saturate(rough + 0.30 * dust);
    float want = saturate(exposure * (0.35 + 0.65 * age));
    [branch] if (want > 0.01)
    {
        float3 up = abs(Ng.y) < 0.75 ? float3(0, 1, 0) : normalize(pin.B - Ng * dot(pin.B, Ng));
        float3 Bv = normalize(up - Ng * dot(up, Ng));
        float3 Tv = normalize(cross(Bv, Ng));
        ScanFrame fr = ScanUvFrame(pin.seed * 5.13 + 0.29, SCAN_UPRIGHT);
        // 0.7 m a repeat: these parts are a third of a car door's size and rust in smaller spots.
        float2 tuv = ScanApply(fr, float2(dot(pin.wpos, Tv), -dot(pin.wpos, Bv)) / 0.7);
        float3 scan = TexSetAlbedo(TEXSET_RUSTY_PAINT, tuv);
        float lum = dot(scan, float3(0.2126, 0.7152, 0.0722));
        float rustTexel = 1.0 - smoothstep(0.03, 0.11, lum);
        float w = HeightBlend(0.5, rustTexel, want, 6.0);
        // The scan's paint is red oxide and stains its rust dark red, which on an ivory casing reads as blood. Take its
        // grain only, over the brown of rust from bare galvanised sheet (as ShadeBuildingMetal does for the porch).
        float3 rustCol = STREET_RUST * lerp(0.55, 1.5, saturate(lum / 0.10));
        // Thin rust wash spread by rain from the bare spots: tints the coat before it is gone.
        float wash = 0.45 * want * (1.0 - w);
        albedo = lerp(albedo, albedo * float3(0.80, 0.52, 0.32), wash);
        albedo = lerp(albedo, rustCol, w);
        rough = lerp(rough, saturate(TexSetArm(TEXSET_RUSTY_PAINT, tuv).g), w);
        float3 tn = ScanNormal(fr, TexSetNormalMap(TEXSET_RUSTY_PAINT, tuv));
        N = normalize(lerp(N, normalize(Tv * tn.x + Bv * tn.y + N * max(tn.z, 0.2)), 0.6 * w));
    }
}

// Plastic out of doors (cable sheaths, hoses, caps): one colour through its thickness, so no chips and no rust. Sun and
// dust turn the upper side paler and duller; nothing else shows on a 7 mm cable.
void ShadeOutdoorPlastic(PixelIn pin, inout float3 albedo, inout float rough, inout float metal)
{
    float up = saturate(pin.Ng.y * 0.8 + 0.2);
    float fade = up * lerp(0.35, 0.65, VNoise(float2(pin.wpos.x + pin.wpos.z, pin.wpos.y) * 7.0 + pin.seed * 13.0));
    albedo = lerp(albedo, float3(0.16, 0.155, 0.145), 0.5 * fade);
    rough = saturate(rough + 0.25 * fade);
    metal = 0.0;
}

// Yard enamel (scenery_life.cpp, which mirrors YARD_ENAMEL): refuse containers and tyre swans, brushed over in
// whatever the housing office had. One finish for both: old paint chalks, flakes where the piece stands proud or is
// knocked (extra.y, a sheet's rim, its foot), and shows what it was brushed on: galvanised steel, then rust, or rubber.
//   panelSize.x = sheet width (m), 0 a small part, -1 rubber; panelSize.y = YARD_ENAMEL - sheet height (m).
static const float  YARD_ENAMEL = -3.0;
static const float3 YARD_ZINC   = float3(0.23, 0.235, 0.24);
static const float3 YARD_RUBBER = float3(0.105, 0.104, 0.102);

void ShadeYardEnamel(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    metal = 0.0;
    bool rubber = pin.panelSize.x < -0.5;
    bool sheet = pin.panelSize.x > 0.0;
    bool upright = abs(pin.Ng.y) < 0.75;
    float fold = saturate(pin.extra.y);
    float ground = pin.extra.x;
    float2 size = float2(pin.panelSize.x, YARD_ENAMEL - pin.panelSize.y);
    float2 at = pin.panelPos;
    float2 q = sheet || rubber ? at : pin.uv;
    float2 s = q + pin.seed * float2(37.0, 19.0);

    float rim = 0.0, foot = 0.0;
    if (sheet)
    {
        float2 e = min(at, size - at);
        rim = 1.0 - smoothstep(0.0, 0.055, min(e.x, e.y));
        foot = upright ? 1.0 - smoothstep(0.02, 0.24, at.y) : 0.0;
    }
    // Chalk: the binder has gone from the face of the paint, unevenly; rain has drawn it down in runs.
    float cloud = Fbm(s * 2.6, 3);
    float runs = VNoise(float2(s.x * 16.0, s.y * 0.8)) * (upright ? 1.0 : 0.3);
    float lum = dot(albedo, float3(0.2126, 0.7152, 0.0722));
    albedo = lerp(albedo, lum * 1.12 + 0.02, 0.34 * smoothstep(0.30, 0.75, cloud));
    albedo *= lerp(1.06, 0.84, runs * (rubber ? 0.5 : 1.0));

    // Flakes: islands with ragged edges, more of them the more the place is worn.
    float wear = saturate(max(max(0.75 * fold, 0.80 * rim), 0.85 * foot));
    float freq = rubber ? 48.0 : 15.0;
    float field = 0.72 * Fbm(s * freq, 3) + 0.28 * VNoise(s * freq * 5.3 + 3.0);
    float cut = rubber ? lerp(0.80, 0.50, wear) : lerp(0.76, 0.42, wear);
    float soft = max(fwidth(field), rubber ? 0.05 : 0.02);   // brushed thin over rubber: worn through, not flaked off
    float bare = smoothstep(cut - soft, cut + soft, field);
    float lifted = smoothstep(cut - 0.07, cut, field) * (1.0 - bare);   // paint about to go: dirt under its edge
    albedo *= 1.0 - 0.22 * lifted;

    float3 under;
    float underRough;
    if (rubber)
    {
        under = YARD_RUBBER * lerp(0.75, 1.35, VNoise(s * 60.0)) + 0.03 * cloud;   // perished, greyed by weather
        underRough = 0.88;
    }
    else
    {
        // Steel: dull zinc where the flake is fresh, rust (the car's scan) where the wear or the flake is deep.
        ScanFrame fr = ScanUvFrame(pin.seed * 5.3 + 0.29, SCAN_UPRIGHT);
        float2 tuv = ScanApply(fr, float2(q.x, -q.y) / 1.1);
        float3 scan = TexSetAlbedo(TEXSET_RUSTY_PAINT, tuv);
        float3 rust = lerp(STREET_RUST, scan * float3(1.25, 1.0, 0.85), 0.55) * lerp(0.8, 1.35, VNoise(s * 48.0));
        float deep = smoothstep(cut + 0.02, cut + 0.10, field + 0.16 * wear);
        under = lerp(YARD_ZINC * lerp(0.75, 1.1, cloud), rust, deep);
        underRough = lerp(0.62, 0.92, deep);
        // Rust water: from the rim and the folds down over the paint, and up out of the wet foot.
        float below = sheet && upright ? exp(-(size.y - at.y) / 0.30) : 0.0;
        float weep = smoothstep(0.50, 0.85, VNoise(float2(s.x * 21.0, s.y * 1.1) + 7.0)) * saturate(0.75 * below + 0.45 * fold + 0.55 * foot);
        albedo = lerp(albedo, STREET_RUST * 1.5, 0.62 * weep);
    }
    albedo = lerp(albedo, under, bare);
    rough = lerp(rough, underRough, bare);

    // Splash and ground dirt: an uneven tide line, thick at the bottom.
    float tide = (rubber ? 0.10 : 0.34) * lerp(0.55, 1.3, VNoise(float2(s.x * 7.0, 1.7)));
    float dirt = (1.0 - smoothstep(0.02, max(tide, 0.03), ground)) * lerp(0.60, 0.95, VNoise(s * 31.0));
    albedo = lerp(albedo, STREET_GRIME, (rubber ? 0.80 : 0.62) * dirt);
    rough = lerp(rough, 0.92, dirt);

    float d = 0.006;
    float2 slope = float2(Fbm((s + float2(d, 0)) * freq, 3), Fbm((s + float2(0, d)) * freq, 3)) - Fbm(s * freq, 3);
    N = BumpNormal(N, pin.T, pin.B, -slope / d * saturate(lifted + 0.5 * bare), 0.0012);
}

void ShadePaintedMetal(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    if (pin.panelSize.y < -2.5)
    {
        ShadeYardEnamel(pin, albedo, rough, metal, N);
        return;
    }
    if (pin.panelSize.y < -1.5)
    {
        ShadeOutdoorPlastic(pin, albedo, rough, metal);
        return;
    }
    if (pin.panelSize.y < -0.5)
    {
        ShadeCoatedSteel(pin, albedo, rough, metal, N);
        return;
    }
    if (pin.panelSize.y > 0.5)
    {
        ShadeCarPaint(pin, albedo, rough, metal, N);
        return;
    }
    float3 p = pin.wpos;
    float2 q = float2(p.x + p.z, p.y);                     // along the part and up (posts, rails, boxes)
    // Rain shelter (shader_shared.h, Vertex): run-down needs run-off, so a covered piece gets no streaks; its paint
    // still ages, by wear where people touch and kick it rather than by water.
    bool unpanelled = pin.panelSize.x == 0.0 && pin.panelSize.y == 0.0;
    float shelter = unpanelled ? saturate(pin.panelPos.y) : 0.0;
    float kick = shelter * (1.0 - smoothstep(0.30, 0.50, pin.extra.x));               // shoes, 0-0.4 m
    float handleQ = unpanelled ? pin.panelPos.x : 0.0;
    float hand = handleQ != 0.0 ? shelter * smoothstep(0.80, 0.95, pin.extra.x) * (1.0 - smoothstep(1.50, 1.65, pin.extra.x)) *
                                  (1.0 - smoothstep(0.08, 0.30, abs(q.x - handleQ))) : 0.0;
    float rim = unpanelled ? saturate(pin.panelPos.y - 1.0) : 0.0;                    // 1 on a sheet's folded edge
    // Chips: patchy noise, more of them with age. Under cover nothing lifts the paint but knocks, so the leaf stays
    // whole (Moscow I-515 door, geometry.md) and only its rim, the kick band and the handle lose small flakes.
    float chipFreq = lerp(6.0, 17.0, shelter);
    float chip = Fbm(q * chipFreq + pin.seed * 37.0, 3) + 0.25 * VNoise(q * (5.2 * chipFreq) + 3.0);
    float knock = shelter * (0.34 * rim + 0.13 * kick + 0.10 * hand - 0.24);
    float rusty = smoothstep(0.80, 0.86, chip + 0.12 * g.age + knock);
    // Under cover a chip shows dark primer and dry steel, hardly rust.
    float3 rust = lerp(STREET_RUST, float3(0.045, 0.047, 0.046), 0.85 * shelter) * lerp(0.7, 1.25, VNoise(q * 55.0));
    // Streaks: noise stretched vertically, hanging below the chips; none under cover.
    float streak = smoothstep(0.55, 0.9, VNoise(float2(q.x * 14.0, q.y * 0.9) + 5.0)) * 0.45 * (1.0 - shelter);
    // Sheltered enamel chalks evenly instead (a little lighter and greyer).
    albedo = lerp(albedo, dot(albedo, float3(0.2126, 0.7152, 0.0722)) * 1.15 + 0.006, 0.15 * shelter * saturate(g.age + 0.5));
    // Shoe marks low on the piece: dark rubber scuffs, smeared sideways.
    albedo *= 1.0 - 0.35 * kick * smoothstep(0.50, 0.80, VNoise(float2(q.x * 9.0, q.y * 26.0) + pin.seed * 11.0));
    // Hand grime round the handle: darker and burnished.
    albedo = lerp(albedo, STREET_GRIME, 0.45 * hand);
    rough = lerp(rough, 0.35, 0.5 * hand);
    albedo = lerp(albedo, lerp(albedo, rust, 0.55), streak);
    albedo = lerp(albedo, rust, rusty);
    rough = lerp(rough, 0.88, max(rusty, streak * 0.5));
    metal = 0.0;   // enamel and rust are both dielectric
    // Road grime near the ground.
    float grime = (1.0 - smoothstep(0.05, 0.6, pin.extra.x)) * 0.65;
    albedo = lerp(albedo, STREET_GRIME, grime);
    rough = lerp(rough, 0.9, grime);
    // A faint relief at the chip edges.
    float e = 0.01;
    float2 d = float2(Fbm((q + float2(e, 0)) * chipFreq + pin.seed * 37.0, 3), Fbm((q + float2(0, e)) * chipFreq + pin.seed * 37.0, 3)) - chip;
    N = BumpNormal(N, pin.T, pin.B, d / e * smoothstep(0.7, 0.86, chip + min(knock, 0.0)), 0.004);
}

// Dry asphalt albedo of the carriageway at world xz, as scene.hlsl shades MAT_ASPHALT (scan x tint, macro variation),
// times the standing-water darkening of weathering.hlsli's road puddles (0.35). The wet factor is left to ApplyWetness.
static const float STREET_SUBMERGED = 0.35;
float3 StreetSubmergedAsphalt(float2 xz)
{
    StructuredBuffer<MaterialGPU> mats = ResourceDescriptorHeap[SLOT_MATERIALS];
    MaterialGPU m = mats[MAT_ASPHALT];
    float3 alb = m.tint;
    if (m.texSet >= 0)
    {
        alb *= TexSetAlbedo(uint(m.texSet), float2(xz.x, -xz.y) / max(m.tileMeters, 0.01));
    }
    float mv = Fbm(xz * 0.045 + 7.0, 3);
    alb *= lerp(0.8, 1.12, mv) * lerp(1.0, 0.85, Reveal(0.3 + 0.5 * VNoise(xz * 0.3), 0.3) * 0.6);
    return alb * STREET_SUBMERGED;
}

void ShadeSnowKind(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    float2 xz = pin.wpos.xz;
    float h = pin.extra.x;                    // height above the ground (m)
    int kind = (int)round(pin.extra.y);
    metal = 0.0;
    if (kind == 2)
    {   // standing water: MaterialSpecular puts the water coat (f0 0.02) on top. At near-normal view ~98 % of the light
        // goes through it, so the base layer is the dip's own asphalt, sampled from the road's scan at the same world
        // position (the road's uv is world xz), with the road's macro variation. It is darkened as weathering.hlsli
        // darkens the road's procedural puddles: ApplyWetness applies the wet factor (Porosity(MAT_SNOW) =
        // Porosity(MAT_ASPHALT)), and here the standing-water x0.35. The ground runs on under the water without a seam.
        albedo = StreetSubmergedAsphalt(xz);
        rough = 0.03;
        float rip = VNoise(xz * 7.0 + g.time * 0.25) - 0.5;
        N = normalize(pin.Ng + float3(rip, 0, -rip) * 0.02);
        return;
    }
    if (kind == 3)
    {   // icicle
        albedo = float3(0.34, 0.38, 0.42);
        rough = 0.07;
        return;
    }
    if (kind == 4)
    {   // snow on a parked car: clean, wind-packed, a little soot from the chimneys; fine crystal relief
        float3 p = pin.wpos;
        float n = Fbm(p.xz * 5.0 + pin.seed * 11.0, 3);
        albedo = STREET_SNOW_CLEAN * 1.12 * lerp(0.93, 1.03, n);
        albedo = lerp(albedo, STREET_SOOT, 0.06 * smoothstep(0.5, 0.8, Fbm(p.xz * 1.3 + 4.0, 2)));
        rough = 0.82;
        float e = 0.01;
        float2 d = float2(Fbm((p.xz + float2(e, 0)) * 5.0 + pin.seed * 11.0, 3), Fbm((p.xz + float2(0, e)) * 5.0 + pin.seed * 11.0, 3)) - n;
        N = BumpNormal(N, pin.T, pin.B, d / e, 0.008);
        return;
    }
    if (kind == 1)
    {   // trodden, compacted snow with grit
        float n = Fbm(xz * 3.0 + 9.0, 3);
        float prints = smoothstep(0.55, 0.75, VNoise(xz * 6.5));
        albedo = lerp(STREET_SNOW_CLEAN, STREET_SNOW_GRIT, saturate(0.55 + 0.4 * (n - 0.5) + 0.15 * prints));
        rough = lerp(0.75, 0.38, prints);
        float e = 0.02;
        float2 d = float2(VNoise((xz + float2(e, 0)) * 6.5), VNoise((xz + float2(0, e)) * 6.5)) - VNoise(xz * 6.5);
        N = BumpNormal(N, pin.T, pin.B, d / e, 0.01);
        return;
    }
    // Ploughed bank / pile (kind 0): shaders/snow.hlsli (ApplySnow) shades it from the snow scans; nothing here.
}

void ShadeStreetMaterial(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    if (pin.material == MAT_PAINTED_METAL)
        ShadePaintedMetal(pin, albedo, rough, metal, N);
    else
        ShadeSnowKind(pin, albedo, rough, metal, N);
}

#endif

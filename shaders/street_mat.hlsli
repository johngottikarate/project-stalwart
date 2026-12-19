// street_mat.hlsli - street track materials, called by scene.hlsl for MAT_PAINTED_METAL and MAT_SNOW.
// Signature fixed by the coordinator; the street track owns the body.
//
// MAT_PAINTED_METAL: old enamel on steel (canopy posts, drip edges, rails, intercom, lamp heads). The colour comes
//   from the generator (VF_ALBEDO_OVERRIDE: windowRect.rgb albedo, windowRect.a roughness). Paint chips off to rust
//   in patches, rust streaks run down from them, and road grime splashes up the lowest 0.6 m (extra.x = height above
//   the ground).
// MAT_SNOW (all VF_NO_SNOW, so ApplySnow leaves them alone); extra.y selects the kind (street_build.cpp):
//   0 ploughed bank or pile: late-winter snow grey with grit and soot, dirtiest at the bottom (thrown up by wheels
//     and the plough), with faint melt-and-refreeze layers and a lumpy crust;
//   1 trodden path: compacted, brownish, polished where feet land;
//   2 standing water in a settled dip: a 2 % water coat (MaterialSpecular) over the dip's own wet asphalt, ripple;
//   3 icicles: clear ice, bluish where thick.
#ifndef STALWART_STREET_MAT_HLSLI
#define STALWART_STREET_MAT_HLSLI
#include "weathering.hlsli"

static const float3 STREET_SNOW_CLEAN = float3(0.60, 0.62, 0.65);
static const float3 STREET_SNOW_GRIT  = float3(0.26, 0.24, 0.21);
static const float3 STREET_SOOT       = float3(0.07, 0.065, 0.06);
static const float3 STREET_RUST       = float3(0.19, 0.085, 0.04);
static const float3 STREET_GRIME      = float3(0.07, 0.062, 0.055);

void ShadePaintedMetal(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    float3 p = pin.wpos;
    float2 q = float2(p.x + p.z, p.y);                     // along the part and up (posts, rails, boxes)
    // Chips: patchy noise, more of them with age.
    float chip = Fbm(q * 6.0 + pin.seed * 37.0, 3) + 0.25 * VNoise(q * 31.0 + 3.0);
    float rusty = smoothstep(0.80, 0.86, chip + 0.12 * g.age);
    float3 rust = STREET_RUST * lerp(0.7, 1.25, VNoise(q * 55.0));
    // Streaks: noise stretched vertically, hanging below the chips.
    float streak = smoothstep(0.55, 0.9, VNoise(float2(q.x * 14.0, q.y * 0.9) + 5.0)) * 0.45;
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
    float2 d = float2(Fbm((q + float2(e, 0)) * 6.0 + pin.seed * 37.0, 3), Fbm((q + float2(0, e)) * 6.0 + pin.seed * 37.0, 3)) - chip;
    N = BumpNormal(N, pin.T, pin.B, d / e * smoothstep(0.7, 0.86, chip), 0.004);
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
        Texture2D<float4> tAlb = ResourceDescriptorHeap[NonUniformResourceIndex(SLOT_TEXSET_BASE + 3u * uint(m.texSet))];
        alb *= tAlb.Sample(sWrap, float2(xz.x, -xz.y) / max(m.tileMeters, 0.01)).rgb;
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
    // Ploughed bank / pile.
    float3 p = pin.wpos;
    float lump = Fbm(p.xz * 1.7 + p.y * 2.3 + pin.seed * 17.0, 4);
    float grit = saturate(0.42 + 0.55 * (Fbm(xz * 0.9 + 3.0, 3) - 0.5) + 0.45 * (1.0 - smoothstep(0.0, 0.35, h)));
    float3 col = lerp(STREET_SNOW_CLEAN, STREET_SNOW_GRIT, grit);
    // Melt-and-refreeze layers: darker bands of road grit through the bank.
    float band = smoothstep(0.75, 0.95, sin(h * 38.0 + 6.0 * VNoise(xz * 1.3)) * 0.5 + 0.5);
    col = lerp(col, STREET_SNOW_GRIT * 0.8, band * 0.35);
    // Soot crust on top, broken by fresh lumps.
    float soot = smoothstep(0.55, 0.8, Fbm(xz * 4.0 + 21.0, 3)) * 0.45;
    col = lerp(col, STREET_SOOT, soot * smoothstep(0.4, 0.9, pin.Ng.y));
    albedo = col * lerp(0.9, 1.08, lump);
    rough = lerp(0.92, 0.6, smoothstep(0.6, 0.9, lump) * g.wetness);   // wet, glazed crust where it melts
    float e = 0.03;
    float2 d = float2(Fbm((p.xz + float2(e, 0)) * 1.7 + p.y * 2.3 + pin.seed * 17.0, 4),
                      Fbm((p.xz + float2(0, e)) * 1.7 + p.y * 2.3 + pin.seed * 17.0, 4)) - lump;
    N = BumpNormal(N, pin.T, pin.B, d / e, 0.06);
}

void ShadeStreetMaterial(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    if (pin.material == MAT_PAINTED_METAL)
        ShadePaintedMetal(pin, albedo, rough, metal, N);
    else
        ShadeSnowKind(pin, albedo, rough, metal, N);
}

#endif

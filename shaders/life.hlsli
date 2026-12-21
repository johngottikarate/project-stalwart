// life.hlsli - MAT_CLOTH: washing, lines, rugs, refuse, car covers (specular track).
// The colours, the weave and what each surface is come from src/shared/cloth_shared.h, which spectest runs on the CPU;
// here they meet the pixel: its footprint, the cotton scan, the creases, the water and the light through the cloth.
#ifndef SW_LIFE_HLSLI
#define SW_LIFE_HLSLI
#include "cloth_shared.h"

static const float CLOTH_SCAN_TILE = 0.26;   // cotton_jersey

struct ClothOptics
{
    uint  kind;       // CLOTH_*
    float through;    // light that passes the cloth, relative to its albedo (0: opaque)
    float sheen;      // fibre sheen (lighting.hlsli Surface.sheen, sheenRough)
    float sheenRough;
    float film;       // share of the rain film that stays on the surface instead of soaking in
};
ClothOptics NoCloth() { ClothOptics c; c.kind = CLOTH_REFUSE; c.through = 0; c.sheen = 0; c.sheenRough = 0.5; c.film = 1; return c; }

// Height (m) of the creases drying leaves: long soft folds that hang from the pegs, and finer crumpling.
float ClothCrease(float2 p, float fine)
{
    return 0.0075 * VNoise(float2(p.x * 11.0, p.y * 1.7)) + fine * 0.0011 * VNoise(float2(p.x * 38.0 + p.y * 9.0, p.y * 27.0));
}

ClothOptics ShadeCloth(PixelIn pin, inout float3 albedo, inout float rough, inout float3 N)
{
    ClothOptics o = NoCloth();
    float2 uv = pin.uv;
    float2 dux = ddx(uv), duy = ddy(uv);
    float2 fp = max(abs(dux) + abs(duy), 1e-5);
    float fpm = max(fp.x, fp.y);
    float3 px = ddx(pin.wpos), py = ddy(pin.wpos);
    o.kind = ClothKindOf(pin.seed, pin.flags, pin.extra.x, pin.Ng.y);

    // Both faces of a sheet carry the same uv, so on the back u runs against the tangent. The sign of dP/du along T
    // puts the relief the right way round: a crease that rises on one face sinks on the other.
    float det = dux.x * duy.y - duy.x * dux.y;
    float side = dot(px * duy.y - py * dux.y, pin.T) * det < 0.0 ? -1.0 : 1.0;
    float2 slope = 0.0;   // dh/du, dh/dv of the relief toward the viewer

    // The scan: a knit's loops as relief and as shade around its own mean, so the dye sets the colour.
    float knit = o.kind == CLOTH_LAUNDRY ? 0.7 : (o.kind == CLOTH_RUG || o.kind == CLOTH_TARP ? 1.0 : (o.kind == CLOTH_REFUSE ? 0.4 : 0.0));
    float shade = 1.0;
    if (knit > 0.0)
    {
        ScanFrame f = ScanUvFrame(pin.seed, SCAN_ALL);
        float2 tuv = ScanApply(f, float2(uv.x, -uv.y) / CLOTH_SCAN_TILE);
        float3 tex = TexSetAlbedo(TEXSET_CLOTH, tuv);
        float3 mean = TexSetMap(TEXSET_CLOTH, TEXMAP_ALBEDO).SampleLevel(sWrap, tuv, 15.0).rgb;
        float3 arm = TexSetArm(TEXSET_CLOTH, tuv);
        shade = lerp(1.0, dot(tex, 1.0) / max(dot(mean, 1.0), 0.03) * arm.r, knit);
        float3 n = ScanNormal(f, TexSetNormalMap(TEXSET_CLOTH, tuv));
        slope -= knit * n.xy / max(n.z, 0.2);
    }

    if (o.kind == CLOTH_LAUNDRY)
    {
        float2 size = max(pin.panelSize, 0.0);   // (width, length) where the generator gives it, else 0
        ClothDye d = ClothDyeOf(pin.seed, size.x);
        float v = -uv.y;
        bool onLine = pin.seed >= 1.0 || pin.extra.x > CLOTH_FACADE_Y;   // uv is measured from the line
        albedo = ClothWeave(d, uv.x, onLine ? v : 1.0, fp.x, fp.y, size.y);
        if (!onLine) albedo = d.ground;
        float damp = onLine ? ClothDamp(d, v, VNoise(float2(uv.x * 9.0 + pin.seed * 31.0, v * 3.0))) : 0.3 * d.wet;
        albedo *= lerp(1.0, CLOTH_WET_ALBEDO, damp);
        float2 q = uv + ClHash(pin.seed, 31u) * 17.0;
        const float e = 0.004;
        float fine = 1.0 - smoothstep(0.008, 0.03, fpm);
        float h0 = ClothCrease(q, fine);
        slope += side * float2(ClothCrease(q + float2(e, 0), fine) - h0, ClothCrease(q + float2(0, e), fine) - h0) / e
               * (1.0 - smoothstep(0.03, 0.1, fpm));
        rough = lerp(0.9, 0.8, damp);
        o.through = lerp(CLOTH_THROUGH_DRY, CLOTH_THROUGH_WET, damp);
        o.sheen = 0.3 * (1.0 - 0.6 * damp); o.sheenRough = 0.6;
        o.film = 0.0;
    }
    else if (o.kind == CLOTH_RUG)
    {
        float2 size = max(pin.panelSize, 0.0);
        albedo = ClothRug(pin.seed, uv.x, -uv.y, size.x, size.y, max(fpm, 0.006));   // pile spreads an edge over 6 mm
        // Abrash: each batch of wool took the dye a little differently, in bands across the loom.
        float band = VNoise1(uv.y * 14.0 + pin.seed * 200.0) * 0.6 + VNoise1(uv.y * 45.0 + pin.seed * 90.0) * 0.4;
        albedo *= lerp(1.0, lerp(0.72, 1.2, band), 1.0 - smoothstep(0.02, 0.08, fpm));
        albedo = lerp(albedo, float3(0.13, 0.105, 0.085), 0.10 + 0.12 * Fbm(uv * 3.0 + pin.seed * 60.0, 2));   // dust, why it is out here
        // Pile: the tufts lean in patches where it was brushed or trodden, and each knot differs a little.
        float lie = VNoise(uv * float2(7.0, 5.0) + pin.seed * 40.0);
        float knots = VNoise(uv / 0.004) * (1.0 - smoothstep(0.001, 0.003, fpm)) + 0.5 * smoothstep(0.001, 0.003, fpm);
        albedo *= lerp(0.82, 1.14, lie) * lerp(0.8, 1.2, knots);
        rough = 0.97;
        o.sheen = 0.7; o.sheenRough = 0.4;
        o.film = 0.0;
    }
    else
    {
        albedo = ClothPlain(o.kind, pin.seed);
        rough = 0.9;
        if (o.kind == CLOTH_ROPE)
        {   // three strands, one turn in 14 mm; uv.x runs round the cord, uv.y along it
            float strand = ClPeriodic(uv.y + uv.x * 0.6, 0.0047, 0.0008, fpm);
            albedo *= 1.12 - 0.55 * strand;
            o.sheen = 0.2; o.sheenRough = 0.6; o.film = 0.0;
        }
        else if (o.kind == CLOTH_FLOWER || o.kind == CLOTH_TARP)
            { o.sheen = 0.2; o.sheenRough = 0.6; o.film = o.kind == CLOTH_TARP ? 0.6 : 0.2; }
        else
        {   // creased polythene, board, rubber, paper: grime in patches
            albedo *= lerp(0.75, 1.15, VNoise(pin.wpos.xz * 6.0 + pin.wpos.y * 5.0));
            rough = o.kind == CLOTH_PAINTED ? 0.55 : 0.75;
            o.film = 0.5;
        }
    }
    albedo *= shade;
    N = normalize(pin.Ng - pin.T * (slope.x * side) - pin.B * slope.y);
    return o;
}

// The light that comes through: what falls on the far face, passed on by the fibres as diffuse light of the dye's
// colour. The far face sees the sky and the lamps of the other side, so it is lit by the same ShadeLit, turned round.
float3 ClothThroughLight(PixelIn pin, Surface s, ClothOptics c, float3 V, float2 pixel)
{
    Surface b = DefaultSurface();
    b.albedo = s.albedo * c.through;
    b.rough = 1.0;
    b.f0 = 0.0;
    b.sheen = 1e-5;      // selects the cloth lobe, which then adds nothing: the far face's gloss stays there
    b.N = -s.N;
    // Inside a loggia the far face looks at its walls. The baked bounce belongs to the near face.
    b.occl = s.occl * ((pin.flags & VF_LOGGIA) != 0u ? 0.5 : 1.0);
    b.bake = 0.0;
    ShadowCoord sc = MakeShadowCoord(pin.wpos, -pin.Ng);
    return ShadeLit(b, pin.wpos, -pin.Ng, reflect(V, pin.Ng) , SunShadow(sc, pixel), pixel);
}

#endif

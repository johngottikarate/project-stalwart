// weathering.hlsli - reveal-threshold aging (one clock, g.age, against per-location thresholds),
// snow and wetness. Each effect computes a spatial threshold from noise + panel structure and
// becomes visible where age exceeds it, so raising age grows stains in correlated patches.
#ifndef STALWART_WEATHERING_HLSLI
#define STALWART_WEATHERING_HLSLI

#include "lighting.hlsli"

// ---- tunables -------------------------------------------------------------------------
static const float SEAM_DAMP_DARKEN   = 0.30;  // albedo loss at full seam damp
static const float STREAK_STRENGTH    = 0.55;  // window-corner / sill run-off streaks
static const float RUNOFF_STRENGTH    = 0.40;  // parapet grime down the top floors
static const float RUNOFF_REACH       = 8.0;   // metres below the roof where runoff can show
static const float RISING_DAMP_DARKEN = 0.38;
static const float SPALL_DARKEN       = 0.45;
static const float LOGGIA_DARKEN      = 0.80;
static const float ROOF_Y_MAIN        = 26.4;  // [block.main]: plinth 1.2 + 9 x 2.8 (see contract request)
static const float ROOF_Y_FAR         = 34.8;  // [block.far]:  plinth 1.2 + 12 x 2.8
static const float FAR_BLOCK_SPLIT_Z  = 47.5;  // z between the two blocks
static const float SNOW_DIRT          = 0.45;  // how grey-brown the old snow is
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
void WeatherFacade(PixelIn pin, inout float3 albedo, inout float rough, inout float3 N)
{
    float2 p = pin.panelPos;
    float2 S = max(pin.panelSize, float2(0.2, 0.2));
    float4 w = pin.windowRect;
    float2 uv = pin.uv;
    float sd = pin.seed * 61.7;
    bool hasWin = (w.z - w.x) > 0.05 && (w.w - w.y) > 0.05;

    // Panel batch variation: each slab was cast separately.
    float batch = HashF(pin.seed + 0.37);
    albedo *= lerp(0.92, 1.06, batch) * lerp(float3(1.0, 0.99, 0.97), float3(0.97, 0.99, 1.02), HashF(pin.seed + 0.71));
    // Large-scale tonal drift across the facade.
    albedo *= lerp(0.9, 1.05, Fbm(uv * 0.07 + 3.1, 3));

    float dl = p.x, dr = S.x - p.x, db = p.y, dt = S.y - p.y;
    float edgeMin = min(min(dl, dr), min(db, dt));

    // (a) damp seams: bands along the joints, widest at the bottom where water collects.
    {
        float yRel = saturate(p.y / S.y);
        float wv = lerp(0.20, 0.06, yRel);
        float e = min(min(dl, dr) / wv, min(db / 0.30, dt / 0.07));
        float n = Fbm(uv * float2(2.6, 1.3) + sd, 3);
        float thr = 0.12 + 0.70 * saturate(e) + 0.40 * (n - 0.5);
        float damp = Reveal(thr, 0.2) * (1.0 - smoothstep(1.0, 1.4, e));
        albedo *= lerp(float3(1, 1, 1), float3(0.68, 0.70, 0.69), damp * (SEAM_DAMP_DARKEN / 0.32));
        rough *= lerp(1.0, 0.82, damp);
    }

    // (b) streaks down from the two lower window corners and the drip sill.
    if (hasWin)
    {
        float colN = VNoise(float2(uv.x * 7.0, sd));                      // per-column length/time
        float fineN = VNoise(float2(uv.x * 36.0, uv.y * 1.1 + sd));        // vertically stretched
        float fine2 = VNoise(float2(uv.x * 90.0, uv.y * 0.6 - sd));
        float len = lerp(0.45, 2.4, colN);
        float hd = min(abs(p.x - w.x), abs(p.x - w.z));
        float sill = smoothstep(w.x - 0.03, w.x + 0.06, p.x) * (1.0 - smoothstep(w.z - 0.06, w.z + 0.03, p.x));
        float st = 0.0, rusty = 0.0;
        // own window: only below its sill
        float dy = w.y - p.y;
        if (dy > 0.0)
        {
            float cw = 0.035 + 0.05 * dy;
            float corner = exp(-hd * hd / (cw * cw)) * (0.6 + 0.4 * fineN);
            float sillRun = sill * smoothstep(0.45, 0.8, fineN) * 0.6;
            float fade = exp(-dy / len);
            st = max(corner, sillRun) * fade;
            rusty = corner * fade;
        }
        // continuation from the window of the panel above (same column, same opening assumed)
        float dyA = (S.y - p.y) + w.y;
        {
            float cw = 0.035 + 0.05 * dyA;
            float corner = exp(-hd * hd / (cw * cw)) * (0.5 + 0.5 * fineN);
            float sillRun = sill * smoothstep(0.5, 0.85, fineN) * 0.45;
            float fade = exp(-dyA / len) * 0.8;
            st = max(st, max(corner, sillRun) * fade);
            rusty = max(rusty, corner * fade * 0.6);
        }
        st *= 0.7 + 0.3 * fine2;
        float thr = 0.22 + 0.45 * (1.0 - colN);
        st *= Reveal(thr, 0.25);
        rusty *= Reveal(thr + 0.15, 0.25);
        float3 dirtMul = float3(0.60, 0.58, 0.55);
        float3 rustMul = float3(0.66, 0.50, 0.38);
        float3 m = lerp(dirtMul, rustMul, saturate(rusty * 1.5));
        albedo *= lerp(float3(1, 1, 1), m, saturate(st * STREAK_STRENGTH / 0.55));
        rough = lerp(rough, min(rough, 0.85), st);
    }

    // (c) grime runoff from the roof parapet down the top floors.
    {
        float roofY = pin.wpos.z > FAR_BLOCK_SPLIT_Z ? ROOF_Y_FAR : ROOF_Y_MAIN;
        float dTop = roofY - pin.wpos.y;
        if (dTop > -1.0 && dTop < RUNOFF_REACH)
        {
            float colN = VNoise(float2(uv.x * 2.3, 7.7));
            float sn = VNoise(float2(uv.x * 11.0, uv.y * 0.22 + 3.0));
            float sn2 = VNoise(float2(uv.x * 43.0, uv.y * 0.4));
            float L = lerp(1.0, 5.5, colN * sn);
            float runoff = exp(-max(dTop, 0.0) / L) * smoothstep(0.25, 0.75, sn) * (0.7 + 0.3 * sn2);
            runoff = max(runoff, 0.55 * exp(-max(dTop, 0.0) / 0.6)); // a dark band right under the coping
            runoff *= Reveal(0.15 + 0.4 * (1.0 - colN), 0.3);
            albedo *= lerp(float3(1, 1, 1), float3(0.55, 0.54, 0.53), runoff * RUNOFF_STRENGTH / 0.4 * 0.9);
        }
    }

    // (d) rising damp and splash-back near the ground.
    {
        float hgt = pin.extra.x;
        if (hgt < 1.6)
        {
            float tide = (0.2 + 0.75 * Fbm(float2(uv.x * 0.6, sd * 0.1), 3)) * saturate(g.age * 1.25);
            float dampM = 1.0 - smoothstep(tide - 0.12, tide + 0.04, hgt);
            float salt = exp(-Sq((hgt - tide - 0.03) / 0.035)) * Reveal(0.45, 0.3) * 0.5;
            float splash = (1.0 - smoothstep(0.0, 0.45, hgt)) * smoothstep(0.55, 0.85, VNoise(uv * 23.0)) * Reveal(0.2, 0.3);
            albedo *= lerp(float3(1, 1, 1), float3(0.62, 0.64, 0.62), saturate(dampM * RISING_DAMP_DARKEN / 0.38));
            albedo *= lerp(1.0, 1.08, salt);
            albedo *= lerp(float3(1, 1, 1), float3(0.55, 0.52, 0.48), splash * 0.6);
            rough *= lerp(1.0, 0.8, dampM);
        }
    }

    // (e) spalled patches near panel edges: darker exposed aggregate, roughened normal.
    float edgeZone = 1.0 - smoothstep(0.03, 0.24, edgeMin);
    if (edgeZone > 0.0)
    {
        float2 q = uv * 5.5 + sd;
        float sp = Fbm(q, 3) * (0.45 + 0.55 * edgeZone);
        float thr = 1.0 - 0.52 * g.age;
        float spall = smoothstep(thr, thr + 0.025, sp);
        if (spall > 0.0)
        {
            float pebble = VNoise(uv * 55.0) * 0.6 + VNoise(uv * 130.0) * 0.4;
            float deep = smoothstep(thr + 0.03, thr + 0.12, sp);
            albedo *= lerp(float3(1, 1, 1), float3(0.55, 0.53, 0.50) * lerp(0.75, 1.25, pebble), spall * SPALL_DARKEN / 0.45);
            albedo *= lerp(float3(1, 1, 1), float3(0.95, 0.80, 0.66), deep * 0.35); // faint rebar rust
            rough = lerp(rough, 1.0, spall);
            // height: recessed patch + pebbles; finite differences in metres
            const float e = 0.01;
            float sx = Fbm(q + float2(e * 5.5, 0), 3) * (0.45 + 0.55 * edgeZone);
            float sy = Fbm(q + float2(0, e * 5.5), 3) * (0.45 + 0.55 * edgeZone);
            float hx = smoothstep(thr, thr + 0.025, sx);
            float hy = smoothstep(thr, thr + 0.025, sy);
            float2 grad = float2(hx - spall, hy - spall) / e * -0.004;       // rim of the patch
            float px = VNoise((uv + float2(e, 0)) * 55.0), py = VNoise((uv + float2(0, e)) * 55.0);
            float p0 = VNoise(uv * 55.0);
            grad += float2(px - p0, py - p0) / e * 0.003 * spall;          // aggregate
            N = BumpNormal(N, pin.T, pin.B, grad, 1.0);
        }
    }

    // (f) loggias: sheltered, dirtier and darker.
    if ((pin.flags & VF_LOGGIA) != 0u)
    {
        float grime = Fbm(uv * 1.7 + sd, 3);
        albedo *= LOGGIA_DARKEN * lerp(0.82, 1.0, grime);
        rough = min(1.0, rough * 1.05);
    }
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

// ---- snow ------------------------------------------------------------------------------
float SnowMaterialBias(uint mat)
{
    if (mat == MAT_ASPHALT) return -0.32;  // cleared, piled at edges
    if (mat == MAT_ROOF)    return  0.22;
    if (mat == MAT_DIRT)    return  0.14;
    if (mat == MAT_BARK)    return -0.15;
    return 0.0;
}

// Returns snow coverage 0..1 and modifies the surface where it lies.
float ApplySnow(PixelIn pin, inout Surface s)
{
    if ((pin.flags & VF_NO_SNOW) != 0u || g.snowAmount <= 0.0) return 0.0;
    float slope = smoothstep(0.55, 0.92, pin.Ng.y);
    if (slope <= 0.0) return 0.0;
    float2 xz = pin.wpos.xz;
    float cover = Fbm(xz * 0.8 + 11.0, 3) * 0.6 + VNoise(xz * 5.5) * 0.22 + (1.0 - pin.ao) * 0.55
                + SnowMaterialBias(pin.material);
    float thr = 1.05 - g.snowAmount * 1.1;
    float snow = slope * smoothstep(thr - 0.05, thr + 0.07, cover);
    if (snow <= 0.0) return 0.0;
    float dn = Fbm(xz * 2.1 + 5.0, 3);
    float3 clean = float3(0.62, 0.63, 0.65);
    float3 dirty = float3(0.33, 0.30, 0.27);
    float3 snowCol = lerp(clean, dirty, saturate(SNOW_DIRT + 0.6 * (dn - 0.5)));
    // thin edge where the old snow is melting into slush
    float slush = 1.0 - smoothstep(0.0, 0.35, snow);
    snowCol = lerp(snowCol, snowCol * 0.6, slush * 0.6);
    s.albedo = lerp(s.albedo, snowCol, snow);
    s.rough = lerp(s.rough, lerp(0.88, 0.5, slush * g.wetness), snow);
    s.metal = lerp(s.metal, 0.0, snow);
    // smooth the underlying bumps, keep a soft lumpy bump of its own
    float lx = VNoise((xz + float2(0.05, 0)) * 3.0), lz = VNoise((xz + float2(0, 0.05)) * 3.0), l0 = VNoise(xz * 3.0);
    float3 nSnow = normalize(pin.Ng - float3(lx - l0, 0, lz - l0) * 1.2);
    s.N = normalize(lerp(s.N, nSnow, snow));
    s.occl = lerp(s.occl, saturate(s.occl * 1.15), snow);
    return snow;
}

// ---- wetness ---------------------------------------------------------------------------
float Porosity(uint mat)
{
    if (mat == MAT_RUST_METAL || mat == MAT_FRAME) return 0.35;
    if (mat == MAT_SEALANT) return 0.0;
    return 1.0;
}

void ApplyWetness(PixelIn pin, inout Surface s, float snow, float cavity)
{
    if (g.wetness <= 0.0) return;
    float up = smoothstep(0.3, 0.9, pin.Ng.y);
    float wet = g.wetness * lerp(0.25, 1.0, up) * (1.0 - snow);
    float por = Porosity(pin.material);
    s.albedo *= lerp(1.0, 0.62, wet * por);
    s.rough = lerp(s.rough, s.rough * lerp(0.75, 0.45, up), wet);

    if (pin.material == MAT_ASPHALT || pin.material == MAT_DIRT)
    {
        float2 xz = pin.wpos.xz;
        float pn = Fbm(xz * 0.11 + 2.0, 3) * 0.72 + Fbm(xz * 0.85, 2) * 0.2 + cavity * 0.16;
        float thr = 1.0 - g.wetness * PUDDLE_COVER;
        float edge = smoothstep(thr - 0.05, thr, pn);
        float puddle = smoothstep(thr, thr + 0.025, pn) * (1.0 - snow);
        // damp ring around the water
        s.albedo *= lerp(1.0, 0.8, edge * (1.0 - snow));
        s.rough = lerp(s.rough, s.rough * 0.6, edge);
        // standing water: dark, mirror-like, flat
        s.albedo = lerp(s.albedo, s.albedo * 0.35, puddle);
        s.rough = lerp(s.rough, 0.025, puddle);
        s.f0 = lerp(s.f0, 0.02, puddle);
        float rip = VNoise(xz * 9.0 + g.time * 0.3) - 0.5;
        float3 nWater = normalize(pin.Ng + float3(rip, 0, -rip) * 0.015);
        s.N = normalize(lerp(s.N, nWater, puddle));
    }
}

#endif

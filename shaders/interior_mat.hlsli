// interior_mat.hlsli - modelled 3D interiors (interior track).
// Hooks called by scene.hlsl. The coordinator fixed these signatures; the interior track owns the bodies.
//   ShadeInteriorMaterial: procedural surface detail for MAT_PLASTER..MAT_BULB (albedo already carries
//                          VF_ALBEDO_OVERRIDE). uv is in metres along the surface.
//   IndoorAmbient:         light that is not modelled directly (bounce, light through the window) for VF_INDOOR
//                          surfaces. ShadeLit has already added the indoor point lights and skipped sun and sky.
//   ShadeTransparent:      KIND_TRANSPARENT materials and VF_REAL_INTERIOR window panes. Returns premultiplied
//                          radiance (rgb) and coverage (a); scene.hlsl applies fog.
//
// Data from the generator (src/geometry/interior*.cpp, interior_plan.h):
//   Vertex.seed       pattern id: seed = (id + 0.5) / 16 (see Pattern in interior_plan.h)
//   windowRect.rgb/.a per-object linear albedo / roughness (VF_ALBEDO_OVERRIDE); glassware sub-kind in .a
//   panelPos.x        short-range ambient visibility of the flat (0..1)
//   panelPos.y        distance from the room's window wall (m)
//   panelSize.x       indirect irradiance from the room's lamp at full power (PointLight units)
//   panelSize.y       view factor of the window (0..1)
// Patterns are anti-aliased with the pixel footprint fp (metres per pixel on the surface): edges are box
// filtered over fp and fine periodic detail fades to its mean (helpers from interior_detail.hlsli).
#ifndef STALWART_INTERIOR_MAT_HLSLI
#define STALWART_INTERIOR_MAT_HLSLI
#include "lighting.hlsli"
#include "weathering.hlsli"

static const float IM_PATTERN_SLOTS = 16.0;
static const float IM_ROLL_WIDTH = 0.53;        // Soviet wallpaper rolls were 0.53 m wide
static const float IM_TILE = 0.15;               // 150 mm glazed wall tiles
static const float IM_GROUT = 0.0015;            // half-width of the grout line
static const float IM_LINO_CHECK = 0.30;         // linoleum check size
static const float IM_PARQUET_W = 0.07, IM_PARQUET_L = 0.35;
static const float IM_GLASS_DUST = 0.035;        // base dust film on the panes (coverage)
static const float IM_PANE_TRANSMISSION = 0.84;  // two panes of drawn glass, normal incidence
static const float IM_GLASSWARE_LIQUID = 0.25, IM_GLASSWARE_TULLE = 0.5, IM_GLASSWARE_OPAL = 0.9;   // sub-kinds in .a
static const float IM_GLASSWARE_TULIP = 0.98;
static const float3 IM_DEFAULT_LAMP = float3(1.0, 0.56, 0.22);
// The bakelite fitter over the bulb (outer edge 0.056 m out, 0.090 m above the bulb centre) is the only opaque
// part of the fixture near the light, so the shadow cube puts a hard-edged dark disc on the ceiling within
// atan(0.056 / 0.090) of the vertical. A 56 mm bulb behind a 112 mm fitter leaves a true umbra only within about
// 17 degrees, and the glowing shoulder of the opal bell lights the ceiling there too. IM_FITTER_FLOOR is that
// residual in the umbra; between umbra and edge the fill ramps up to the full direct light, so the edge goes.
static const float IM_FITTER_EDGE = 0.557;       // radians from the vertical
static const float IM_FITTER_UMBRA = 0.21;
static const float IM_FITTER_FLOOR = 0.35;

int InteriorPattern(float seed) { return int(floor(saturate(seed) * IM_PATTERN_SLOTS)); }

// Pixel footprint on the surface (metres), without derivatives (callers sit in divergent branches).
float InteriorFootprint(float3 wpos, float3 N)
{
    float3 toCam = g.cameraPos - wpos;
    float d = length(toCam);
    float pixelM = d / max(g.screenSize.y, 1.0);
    return pixelM / max(abs(dot(N, toCam / max(d, 1e-4))), 0.25);
}

// Value noise that fades to its mean (0.5) once `size` gets under a pixel.
float NoiseAA(float2 p, float size, float fp) { return lerp(0.5, VNoise(p / size), DetailKeep(size, fp)); }

// Checkerboard (0/1) box-filtered over the footprint.
float CheckerAA(float2 p, float cell, float fp)
{
    float2 q = p / cell;
    float w = max(fp / cell, 1e-4);
    // integral of the 1D square wave (1 on odd cells): I(x) = floor(x / 2) + max(2 frac(x / 2) - 1, 0)
    float2 a = q - 0.5 * w, b = q + 0.5 * w;
    float2 i0 = floor(0.5 * a) + max(frac(0.5 * a) * 2.0 - 1.0, 0.0);
    float2 i1 = floor(0.5 * b) + max(frac(0.5 * b) * 2.0 - 1.0, 0.0);
    float2 s = (i1 - i0) / w;   // fraction of "odd" cells along each axis
    return s.x + s.y - 2.0 * s.x * s.y;
}

// Nearest indoor light: colour times its current switch state (used for bounce and reflections).
float3 NearestIndoorLamp(float3 wpos, out float3 lampPos)
{
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    float best = 1e9;
    float3 col = 0;
    lampPos = wpos + float3(0, 1, 0);
    [loop] for (uint i = LightLoopBegin(true); i < LightLoopEnd(true); ++i)
    {
        if (lights[i].indoor < 0.5) continue;
        float3 dv = lights[i].pos - wpos;
        float d2 = dot(dv, dv);
        if (d2 < best)
        {
            best = d2;
            col = lights[i].color * LightLevel(lights[i]);
            lampPos = lights[i].pos;
        }
    }
    return col;
}

// Fixture glass uses the nearest bulb on its own circuit. Lookup is independent of debug isolation,
// so toggling one source cannot make another bulb take over the disconnected shade.
int FixtureLamp(float3 wpos, int channel, out PointLight bulb)
{
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    float best = 1e9;
    int owner = -1;
    bulb = (PointLight)0;
    [loop] for (uint i = LightLoopBegin(true); i < LightLoopEnd(true); ++i)
    {
        PointLight L = lights[i];
        if (L.indoor < 0.5 || int(LightCircuit(L)) != channel) continue;
        float3 dv = L.pos - wpos;
        float d2 = dot(dv, dv);
        if (d2 < best)
        {
            best = d2;
            owner = int(i);
            bulb = L;
        }
    }
    return owner;
}

// ---- surfaces -----------------------------------------------------------------------------
void ShadeInteriorMaterial(PixelIn pin, inout float3 albedo, inout float rough, inout float metal, inout float3 N)
{
    float fp = InteriorFootprint(pin.wpos, pin.Ng);
    int pat = InteriorPattern(pin.seed);
    float2 uv = pin.uv;
    float objSeed = frac(dot(pin.windowRect.rgb, float3(17.3, 31.7, 5.9)));   // per-object variation

    if (pin.material == MAT_PLASTER)
    {   // whitewash: chalky, mottled; oil paint: smoother, a little sheen
        float m = NoiseAA(uv, 0.35, fp) * 0.6 + NoiseAA(uv + 3.1, 0.06, fp) * 0.4;
        albedo *= lerp(0.93, 1.04, m);
        rough = pat == 1 ? 0.45 : 0.95;
    }
    else if (pin.material == MAT_WALLPAPER)
    {
        // strips of the roll: each hung slightly off in tone, a faint butt joint
        float strip = floor(uv.x / IM_ROLL_WIDTH);
        float x = uv.x - strip * IM_ROLL_WIDTH;
        float3 base = albedo * lerp(0.96, 1.03, Hash1(uint(int(strip) + 4096)));
        float3 ink = albedo * float3(0.70, 0.66, 0.62);
        float m = 0.0;
        if (pat == 1)
        {   // stripes: a wide band and a hairline
            m = AAPeriodic(x - 0.13, 0.265, 0.03, fp) * 0.55 + AAPeriodic(x - 0.03, 0.265, 0.0025, fp) * 0.7;
        }
        else if (pat == 2)
        {   // small sprigs on a half-drop: a dot cluster and a stem
            float2 q = float2(x, uv.y + strip * 0.04) / float2(0.0883, 0.11);
            q.x += floor(q.y) * 0.5;
            float2 f = (frac(q) - 0.5) * float2(0.0883, 0.11);
            float sd = min(SdCircle(f, float2(0.0, 0.008), 0.009), SdBox2(f, float2(0.0, -0.012), float2(0.0012, 0.014)));
            sd = min(sd, SdCircle(f, float2(0.011, 0.0), 0.006));
            m = lerp(Cover(sd, fp), 0.11, smoothstep(0.004, 0.012, fp)) * 0.9;
        }
        else if (pat == 3)
        {   // damask-like lozenges
            float2 q = float2(x, uv.y) / float2(0.1325, 0.18);
            q.x += floor(q.y) * 0.5;
            float2 f = abs(frac(q) - 0.5);
            float sd = (f.x + f.y * 0.75 - 0.2) * 0.13;
            m = lerp(Cover(sd, fp), 0.12, smoothstep(0.02, 0.06, fp)) * 0.6;
        }
        float3 col = lerp(base, ink, saturate(m));
        col *= 1.0 - 0.06 * AABand(x - 0.001, 0.0008, fp);                   // butt joint
        col *= lerp(0.94, 1.03, NoiseAA(uv * float2(0.6, 0.4) + objSeed * 9.0, 0.5, fp));  // fading
        albedo = col;
        rough = 0.85;
    }
    else if (pin.material == MAT_TILE)
    {   // 150 mm glazed tiles with grout, each tile its own shade and a slight tilt
        float2 cell = floor(uv / IM_TILE);
        float2 f = uv - (cell + 0.5) * IM_TILE;
        float hs = Hash2i(int2(cell) + int2(311, 97));
        float grout = max(AAPeriodic(uv.x, IM_TILE, IM_GROUT, fp), AAPeriodic(uv.y, IM_TILE, IM_GROUT, fp));
        float3 tileCol = albedo * lerp(0.95, 1.04, hs);
        float3 groutCol = float3(0.42, 0.41, 0.38);
        albedo = lerp(tileCol, groutCol, grout);
        rough = lerp(0.08, 0.85, grout);
        float keep = DetailKeep(0.01, fp);
        float2 tilt = (float2(Hash2i(int2(cell) + 7), Hash2i(int2(cell) + 13)) - 0.5) * 0.02 * keep;
        float2 edge = smoothstep(0.5 * IM_TILE - 0.006, 0.5 * IM_TILE, abs(f)) * sign(f) * 0.25 * keep;   // rounded edges
        N = normalize(N + pin.T * (tilt.x + edge.x) + pin.B * (tilt.y + edge.y));
    }
    else if (pin.material == MAT_FLOORING)
    {
        if (pat == 2)
        {   // parquet in a herringbone of 70 x 350 mm blocks, each its own tone and grain
            float2 q = uv / IM_PARQUET_W;
            float row = floor((q.x + q.y) / 5.0);
            bool alongX = fmod(abs(row), 2.0) < 1.0;
            float2 lq = alongX ? q : q.yx;
            float lane = floor(lq.y);
            float blk = floor((lq.x + lane * 2.5) / 5.0);
            float hs = Hash2i(int2(int(lane), int(blk)) + int2(alongX ? 0 : 1000, 0));
            float grain = NoiseAA(float2(lq.x * 0.7, lq.y * 9.0) * IM_PARQUET_W + hs * 17.0, 0.02, fp);
            float joint = max(AAPeriodic(lq.y * IM_PARQUET_W, IM_PARQUET_W, 0.0006, fp),
                              AAPeriodic((lq.x + lane * 2.5) * IM_PARQUET_W, IM_PARQUET_L, 0.0006, fp));
            albedo *= lerp(0.78, 1.12, hs) * lerp(0.9, 1.08, grain) * (1.0 - 0.35 * joint);
            rough = lerp(0.35, 0.6, NoiseAA(uv, 0.4, fp));   // varnish worn in the walking lanes
        }
        else
        {   // linoleum: two-tone check, scuffed toward the middle of the room
            float c = CheckerAA(uv + 0.5 * IM_LINO_CHECK, IM_LINO_CHECK, fp);
            float3 light = albedo * float3(2.1, 2.0, 1.9);
            albedo = lerp(albedo, min(light, 0.8), c * 0.65);
            float wear = NoiseAA(uv * 0.8 + objSeed * 3.0, 0.5, fp);
            albedo *= lerp(0.88, 1.05, wear);
            rough = lerp(0.3, 0.6, wear);
        }
    }
    else if (pin.material == MAT_WOOD)
    {
        float grain = NoiseAA(float2(uv.x * 2.0, uv.y * 40.0) + objSeed * 11.0, 0.03, fp);
        float figure = NoiseAA(float2(uv.x * 0.8 + grain * 0.15, uv.y * 6.0), 0.15, fp);
        if (pat == 1)
        {   // painted joinery: the grain barely shows through, a little brush texture
            albedo *= lerp(0.96, 1.02, grain);
            rough = pin.windowRect.a > 0.0 ? rough : 0.45;
        }
        else
        {   // veneer or lacquered polish
            albedo *= lerp(0.72, 1.12, grain * 0.6 + figure * 0.4);
            rough = pat == 2 ? 0.18 + 0.1 * figure : max(rough, 0.45);
        }
    }
    else if (pin.material == MAT_ENAMEL)
    {   // vitreous enamel: glossy, a few chips showing black iron, faint yellowing
        float chips = VNoise(uv / 0.008 + objSeed * 5.0) * VNoise(uv / 0.11 + 1.7 + objSeed * 3.0);
        float chip = smoothstep(0.86, 0.9, chips) * DetailKeep(0.006, fp);
        albedo = lerp(albedo * lerp(0.97, 1.0, NoiseAA(uv, 0.2, fp)), float3(0.03, 0.03, 0.03), chip);
        rough = lerp(max(rough, 0.12), 0.7, chip);
    }
    else if (pin.material == MAT_METAL)
    {   // aluminium and steel: fine brushing, dulled patches
        float b = NoiseAA(float2(uv.x * 30.0, uv.y * 0.6) + objSeed * 7.0, 0.01, fp);
        albedo *= lerp(0.88, 1.04, b);
        rough = saturate(rough + (NoiseAA(uv, 0.1, fp) - 0.5) * 0.2);
    }
    else if (pin.material == MAT_FABRIC)
    {
        // Printed colour and raised yarn are separate. The rug motif uses normalized UVs.
        float2 fabricUV = pat == 2 ? uv * 1.5 : uv;
        float2 repeatM = pat == 2 ? float2(0.005, 0.006) :
                          (pat == 4 ? float2(0.004, 0.005) : float2(0.0025, 0.003));
        float yarnKeep = DetailKeep(min(repeatM.x, repeatM.y), fp);
        float nap = NoiseAA(fabricUV * float2(1.0, 0.5), 0.028, fp);
        if (yarnKeep > 0.0)
        {
            // Alternating crests at warp/weft crossings. Different periods keep the yarn directions distinct.
            float2 rate = 6.2831853 / repeatM;
            float2 waveSin, waveCos;
            sincos(fabricUV * rate, waveSin, waveCos);
            float crestM = pat == 2 || pat == 4 ? 0.00016 : 0.000065;
            float2 slope = rate * waveCos * waveSin.yx;
            N = BumpNormal(N, pin.T, pin.B, slope, crestM * yarnKeep * lerp(0.8, 1.2, nap));
        }
        // The line pattern retains its average coverage after the height detail fades out.
        float weave = AAPeriodic(uv.x, 0.0025, 0.0006, fp) + AAPeriodic(uv.y, 0.0025, 0.0006, fp);
        float3 col = albedo * lerp(1.0, 0.85, saturate(weave * 0.5));
        if (pat == 1)
        {   // woven check (cushions)
            float c = CheckerAA(uv, 0.04, fp);
            float bands = AAPeriodic(uv.x, 0.08, 0.004, fp) + AAPeriodic(uv.y, 0.08, 0.004, fp);
            col = lerp(col, col * float3(0.55, 0.45, 0.4), c * 0.5) + albedo * saturate(bands) * 0.35;
        }
        else if (pat == 2)
        {   // knotted carpet; uv runs 0..1 over the carpet
            float2 c = uv;
            float fpu = fp / 1.5;
            float2 r = abs(c - 0.5) * float2(6.0, 5.0);
            float lat = (abs(frac(r.x + r.y) - 0.5) - 0.12) / 6.0;
            float med = lerp(Cover(lat, fpu), 0.24, smoothstep(0.004, 0.012, fpu));
            float3 motif = albedo * float3(0.35, 1.2, 1.2) + float3(0.02, 0.02, 0.03);
            float3 border = float3(0.36, 0.25, 0.10);
            float inside = min(min(c.x, 1.0 - c.x), min(c.y, 1.0 - c.y));
            col = lerp(albedo, motif, med * 0.8);
            col = lerp(col, border, AABand(inside - 0.07, 0.035, fpu) * 0.85);
            col = lerp(col, motif * 0.8, AABand(inside - 0.012, 0.01, fpu));
            col *= lerp(0.88, 1.06, NoiseAA(c * 40.0, 0.5, fpu * 40.0));
        }
        else if (pat == 3)
        {   // printed flowers on cotton (kitchen curtains)
            float2 q = uv / float2(0.09, 0.11);
            q.x += floor(q.y) * 0.5;
            float2 f = (frac(q) - 0.5) * float2(0.09, 0.11);
            float sd = SdCircle(f, 0.0, 0.016);
            float petals = Cover(sd, fp);
            float dot_ = Cover(SdCircle(f, float2(0.03, 0.035), 0.006), fp);
            float keep = DetailKeep(0.02, fp);
            col = lerp(col, float3(0.6, 0.12, 0.06), lerp(0.08, petals, keep) * 0.75);
            col = lerp(col, float3(0.08, 0.20, 0.06), lerp(0.02, dot_, keep) * 0.6);
        }
        else if (pat == 4)
        {   // boucle upholstery: knobbly
            col *= lerp(0.8, 1.1, NoiseAA(uv, 0.004, fp));
        }
        albedo = col * lerp(0.95, 1.05, nap);
        rough = lerp(0.86, 0.96, nap);
    }
    else if (pin.material == MAT_PLASTIC)
    {
        if (pat == 1)
        {   // oilcloth: printed check with a small motif, glossy, wiped dull in the middle
            float c = CheckerAA(uv, 0.035, fp);
            float3 white = float3(0.75, 0.73, 0.66);
            float3 col = lerp(white, lerp(albedo, white, 0.3), c);
            float2 f = frac(uv / 0.1) - 0.5;
            col = lerp(col, albedo * 0.5, lerp(0.05, Cover(length(f) * 0.1 - 0.008, fp), DetailKeep(0.02, fp)) * 0.6);
            albedo = col;
            rough = lerp(0.18, 0.4, NoiseAA(uv, 0.25, fp));
        }
        else if (pat == 2)
        {   // ventilation / speaker grille: slots
            float slot = AAPeriodic(uv.y, 0.012, 0.003, fp);
            albedo = lerp(albedo, float3(0.02, 0.02, 0.02), slot * 0.9);
        }
        else if (pat == 3)
        {
            // Edges of sewn gatherings run across the paper block's thickness. A finer stack
            // fades by pixel footprint, leaving the occasional wider separation visible.
            float across = abs(pin.Ng.y) > 0.5 ? uv.y : uv.x;
            float signatures = AAPeriodic(across, 0.0047, 0.00066, fp) * DetailKeep(0.0047, fp);
            float pages = AAPeriodic(across, 0.00074, 0.00014, fp) * DetailKeep(0.00074, fp);
            albedo *= lerp(0.89, 1.04, NoiseAA(uv, 0.023, fp)) * (1.0 - 0.18 * signatures - 0.12 * pages);
        }
    }
}

// ---- indoor ambient -----------------------------------------------------------------------
// Light the shadowed pendant's fitter hides from the ceiling only in part (see IM_FITTER_*): added back inside
// the shadow cone, ramping to the full direct light at the cone's edge.
float3 FitterShadowFill(float3 wpos, float3 N)
{
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    [loop] for (uint i = LightLoopBegin(true); i < LightLoopEnd(true); ++i)
    {
        PointLight L = lights[i];
        if (L.shadowSlot < 0.5 || L.indoor < 0.5 || (g.debugLight >= 0 && int(i) != g.debugLight)) continue;
        float3 toP = wpos - L.pos;
        float d2 = dot(toP, toP);
        if (d2 >= L.range * L.range || toP.y <= 0.0) return 0;
        float fromVertical = atan2(length(toP.xz), toP.y);
        if (fromVertical >= IM_FITTER_EDGE) return 0;
        float fill = lerp(IM_FITTER_FLOOR, 1.0, smoothstep(IM_FITTER_UMBRA, IM_FITTER_EDGE, fromVertical));
        float3 Ldir = -toP * rsqrt(max(d2, 1e-6));
        float beam = LightShadeAt(L, -Ldir.x, -Ldir.y, -Ldir.z, wpos.y);
        return L.color * (L.intensity * LightLevel(L) * LightFalloff(L, d2) * beam) *
               saturate(dot(N, Ldir)) * fill;
    }
    return 0;
}

float3 IndoorAmbient(Surface s, PixelIn pin, float3 V)
{
    float3 diffAlb = s.albedo * (1.0 - s.metal);
    if (pin.panelSize.x <= 0.0 && pin.panelSize.y <= 0.0)
        return diffAlb * s.occl * 0.02;   // indoor surface without generator data

    float ao = saturate(pin.panelPos.x);
    float3 lampPos;
    float3 lamp = NearestIndoorLamp(pin.wpos, lampPos);
    // Lamp light after bounces (uniform over the room), darkened in corners and contacts.
    float3 bounce = lamp * pin.panelSize.x;
    // Daylight / dusk through the window: sky radiance times the window's view factor, a little bounce.
    float levels = SkyMipCount();
    float3 sky = SkyRadiance(float3(0, 0.35, 0) + pin.Ng * 0.0 + normalize(float3(0, 0.35, -1)), max(levels - 3.0, 0.0));
    float3 day = sky * (pin.panelSize.y * 1.4 + 0.01);
    float3 E = (bounce + day) * lerp(0.25, 1.0, ao);
    E = E * (1.0 - saturate(s.bake.a)) + s.bake.rgb;
    float3 c = diffAlb * E;
    if (DebugKeepDirect()) c += diffAlb * FitterShadowFill(pin.wpos, s.N);
    // Glossy surfaces mirror the lit room: approximate it as a uniform environment of the bounce level.
    float NoV = max(dot(s.N, V), 1e-4);
    float3 F0 = lerp(s.f0.xxx, s.albedo, s.metal);
    float3 roomL = (bounce * 0.45 + day * 0.5);
    roomL = roomL * (1.0 - saturate(s.bake.a)) + 0.48 * s.bake.rgb;
    c += roomL * EnvBRDFApprox(F0, s.rough, NoV) * SpecularOcclusion(NoV, ao, s.rough);
    if (pin.material == MAT_FABRIC)
    {
        // Broad yarn sheen from the existing room light. Use the geometric normal so fine weave
        // does not cause flicker at grazing angles, and bias it along the fabric tangent.
        float grazing = 1.0 - saturate(dot(pin.Ng, V));
        float along = dot(pin.T, V);
        float sheen = grazing * grazing * grazing * lerp(0.025, 0.075, along * along);
        c += roomL * lerp(0.25, 1.0, diffAlb) * sheen * ao;
    }
    return c;
}

// ---- transparent --------------------------------------------------------------------------
float4 ShadeFixtureGlass(float3 wpos, float3 V, Surface s, float3 tint, bool tulip)
{
    PointLight bulb;
    int owner = FixtureLamp(wpos, tulip ? LIGHT_CHANNEL_LIVING : LIGHT_CHANNEL_HERO, bulb);
    float NoV = saturate(dot(s.N, V));
    float F = FresnelSchlick(0.04.xxx, NoV).x;
    float transmission = tulip ? 0.86 : 0.14;
    float coverage = 1.0 - transmission * (1.0 - F);
    float3 transmittedGlow = 0.0;
    if (DebugKeepDirect() && g.debugView != DEBUG_SPECULAR &&
        owner >= 0 && (g.debugLight < 0 || owner == g.debugLight))
    {
        float3 toGlass = wpos - bulb.pos;
        float d2 = dot(toGlass, toGlass);
        float3 fromBulb = toGlass * rsqrt(max(d2, 1e-8));
        float beam = LightShadeAt(bulb, fromBulb.x, fromBulb.y, fromBulb.z, wpos.y);
        float irradiance = bulb.intensity * LightFalloff(bulb, d2) * beam * abs(dot(s.N, fromBulb));
        // The mesh represents transmission; this term is only its diffuse scatter. A shoulder
        // preserves the thin tulip and opaque bell at the fixture's small near-field distances.
        float scatter = irradiance * (tulip ? 0.055 : 0.36) / PI;
        float shoulder = (tulip ? 0.65 : 2.4);
        transmittedGlow = tint * bulb.color * LightLevel(bulb) *
                          (scatter / (1.0 + scatter / shoulder)) * coverage;
    }
    s.albedo = 0.0;
    s.rough = tulip ? 0.18 : 0.33;
    // The captive bulb is already visible through the glass and supplies the scatter above.
    // Reflection of the other bulbs is bounded by the same emitter cap as opaque materials.
    float3 reflected = MirrorLights(s, wpos, V, true, owner);
    return float4(transmittedGlow + reflected, coverage);
}

float4 ShadeTransparent(PixelIn pin, float3 V, float sunShadow, float3 albedo, float rough)
{
    bool camFront = dot(pin.Ng, V) >= 0.0;
    float3 Nf = camFront ? pin.Ng : -pin.Ng;
    float fp = InteriorFootprint(pin.wpos, pin.Ng);
    if (g.debugView == DEBUG_ALBEDO)
        return float4(albedo * 0.5, 0.5);

    if (pin.material == MAT_GLASS && (pin.flags & VF_INNER_PANE) != 0u)
    {
        // Inner pane of a paired sash, always seen through the outer one: its reflection is a few percent of light
        // the outer pane has already let through, and the outer pane's alpha already holds both panes' transmission
        // (IM_PANE_TRANSMISSION). So: Fresnel against a sky mip and its own dust (offset from the outer pane's, so it
        // shifts with parallax), no sun glint, no lamp mirrors, no draw-line normal.
        float NoV = saturate(abs(dot(pin.Ng, V)));
        float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
        float4 wr = pin.windowRect;
        float2 pp = pin.panelPos;
        float e = min(min(pp.x - wr.x, wr.z - pp.x), min(pp.y - wr.y, wr.w - pp.y));
        float dust = IM_GLASS_DUST + 0.08 * exp(-max(e, 0.0) / 0.05) + 0.03 * NoiseAA(pp * 2.0 + pin.seed * 7.0 + 3.1, 0.3, fp);
        float3 R = reflect(-V, Nf);
        float3 refl = camFront ? SkyRadiance(R, max(SkyMipCount() - 4.0, 0.0)) * lerp(URBAN_HORIZON_OCCL, 1.0, smoothstep(-0.05, 0.45, R.y))
                               : 0.0;   // from the room, the outer pane mirrors the lamps
        float3 dustLit = SkyRadiance(float3(0, 1, 0), max(SkyMipCount() - 3.0, 0.0)) * 0.3;
        return float4(refl * F + dustLit * 0.5 * dust, saturate(1.0 - (1.0 - F) * (1.0 - dust)));
    }
    if (pin.material == MAT_GLASS)
    {
        // Old drawn glass: faint horizontal draw lines bend the reflection (kept subtle).
        float along = dot(pin.wpos, pin.T);
        float wave = (VNoise(float2(along * 0.8, pin.wpos.y * 5.0 + pin.seed * 13.0)) - 0.5) * DetailKeep(0.05, fp);
        float3 N = normalize(Nf + pin.B * wave * 0.012 + pin.T * (VNoise(float2(along * 3.0, pin.wpos.y)) - 0.5) * 0.004);
        float NoV = saturate(dot(N, V));
        float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
        float3 R = reflect(-V, N);

        // dust and grime: a thin film, heavier toward the corners of the opening
        float4 wr = pin.windowRect;
        float2 pp = pin.panelPos;
        float e = min(min(pp.x - wr.x, wr.z - pp.x), min(pp.y - wr.y, wr.w - pp.y));
        float dust = IM_GLASS_DUST + 0.08 * exp(-max(e, 0.0) / 0.05) + 0.03 * NoiseAA(pp * 2.0 + pin.seed * 7.0, 0.3, fp);

        float3 refl;
        float3 dustLit;
        if (camFront == (dot(pin.Ng, g.cameraPos - pin.wpos) >= 0.0) && !(pin.flags & VF_INDOOR) && camFront)
        {
            // seen from outside: sky and courtyard, sun glint
            float horizon = lerp(URBAN_HORIZON_OCCL, 1.0, smoothstep(-0.05, 0.45, R.y));
            refl = SkyRadiance(R, 0.0) * horizon;
            Surface gs = DefaultSurface();
            gs.albedo = 0; gs.rough = 0.04; gs.N = N;
            gs.specAA = 0.0;
            if (dot(pin.Ng, g.sunDir) > 0.0) refl += DirectBRDF(gs, V, g.sunDir, g.sunColor * sunShadow, 0.0) / max(F, 0.04);
            refl += MirrorLights(gs, pin.wpos, V, false) / max(F, 0.04);   // street lamps as discs of their lens size
            dustLit = SkyRadiance(float3(0, 1, 0), max(SkyMipCount() - 3.0, 0.0)) * 0.45 + g.sunColor * saturate(dot(N, g.sunDir)) * sunShadow * 0.15;
        }
        else
        {
            // seen from inside: the lit room in the glass
            float3 lampPos;
            float3 lamp = NearestIndoorLamp(pin.wpos, lampPos);
            float3 Ld = normalize(lampPos - pin.wpos);
            // the room's bulbs mirrored in the night-black pane, each its real size (sphere lights, emitter cap)
            Surface gs = DefaultSurface();
            gs.albedo = 0; gs.rough = 0.04; gs.N = N; gs.indoor = true;
            refl = lamp * 0.06 + MirrorLights(gs, pin.wpos, V, true) / max(F, 0.04);
            dustLit = lamp * 0.12 + SkyRadiance(float3(0, 1, 0), max(SkyMipCount() - 3.0, 0.0)) * 0.2;
        }
        float a = 1.0 - (1.0 - F) * IM_PANE_TRANSMISSION * (1.0 - dust);
        float3 rgb = refl * F + dustLit * 0.5 * dust;
        return float4(rgb, saturate(a));
    }

    // ---- glassware, liquids, net curtains (indoor) ----
    Surface s = DefaultSurface();
    s.indoor = true;
    s.N = Nf;
    s.occl = saturate(pin.panelPos.x);
    float NoV = saturate(dot(Nf, V));
    float F = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
    float kind = pin.windowRect.a;

    if (kind >= IM_GLASSWARE_OPAL)
        return ShadeFixtureGlass(pin.wpos, V, s, albedo, kind >= IM_GLASSWARE_TULIP);

    if (kind >= IM_GLASSWARE_TULLE)
    {
        // Tulle: an open lace of fine threads with denser motifs; lit from both faces.
        float2 uv = pin.uv;
        float mesh = saturate(AAPeriodic(uv.x, 0.004, 0.0006, fp) + AAPeriodic(uv.y, 0.004, 0.0006, fp));
        // small sprigs of denser weave on a half-drop grid, a scalloped band toward the hem
        float2 q = uv / float2(0.035, 0.045);
        q.x += floor(q.y) * 0.5;
        float2 f = (frac(q) - 0.5) * float2(0.035, 0.045);
        float motif = Cover(abs(length(f * float2(1.0, 0.7)) - 0.006) - 0.0012, fp) * 0.6 + Cover(length(f) - 0.0022, fp);
        motif = lerp(0.1, motif, DetailKeep(0.008, fp));
        float hem = Cover(-(pin.uv.y) , fp);
        float cover = saturate(0.14 + 0.25 * mesh + 0.3 * saturate(motif)) / max(lerp(1.0, NoV, 0.5), 0.35);
        cover = saturate(cover * 0.9 + hem * 0.0);
        s.albedo = albedo;
        s.rough = 0.9;
        float3 lit = ShadeLit(s, pin.wpos, Nf, V, sunShadow);
        s.N = -Nf;
        lit += ShadeLit(s, pin.wpos, -Nf, V, sunShadow) * 0.6;   // translucent: light from the other face
        s.N = Nf;
        // daylight through the window behind it (the window side is -Ng: sheets face the room)
        float3 sky = SkyRadiance(normalize(-pin.Ng + float3(0, 0.3, 0)), max(SkyMipCount() - 3.0, 0.0));
        lit += albedo * sky * 0.35;
        lit += IndoorAmbient(s, pin, V);
        return float4(lit * cover, cover);
    }

    if (kind >= IM_GLASSWARE_LIQUID)
    {
        // Pickles, compote: dense coloured contents behind thin glass.
        s.albedo = albedo;
        s.rough = 0.35;
        float3 lit = ShadeLit(s, pin.wpos, Nf, V, sunShadow) + IndoorAmbient(s, pin, V);
        float a = 0.82 + 0.15 * (1.0 - NoV);
        return float4(lit * a, a);
    }

    // Thin clear or tinted glass: Fresnel reflection of the lamps and the room, a slight body tint that
    // grows toward the silhouette where the light path through the wall is longest.
    float absorb = saturate((1.0 - dot(albedo, float3(0.333, 0.333, 0.334))) * 0.6 + 0.10) * (0.25 / max(NoV, 0.15));
    absorb = saturate(absorb);
    s.albedo = albedo * 0.6;
    s.rough = max(rough, 0.02);
    s.f0 = 0.04;
    // ShadeLit's diffuse term stands in for light scattered in the tinted glass, its specular for highlights.
    float3 lit = ShadeLit(s, pin.wpos, Nf, V, sunShadow);
    float3 lampPos;
    float3 lamp = NearestIndoorLamp(pin.wpos, lampPos);
    float3 roomL = lamp * 0.25 * max(pin.panelSize.x, 0.1);
    float3 rgb = lit * absorb + roomL * F;
    float a = saturate(F + absorb * 0.6);
    return float4(rgb, a);
}

#endif

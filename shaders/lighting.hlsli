// lighting.hlsli - GGX/Lambert BRDF, soft sun shadow (rotated Poisson PCF), point lights and
// sky ambient with an analytic environment BRDF, horizon and specular occlusion.
//
// Units: sunColor and light colour*intensity/d^2 are treated as "pi-premultiplied" irradiance,
// i.e. a white Lambert surface facing the light reflects exactly that radiance. Sky texture
// values are radiance. All output is linear HDR before exposure.
#ifndef STALWART_LIGHTING_HLSLI
#define STALWART_LIGHTING_HLSLI

#include "sky_fog.hlsli"
#include "bake.hlsli"   // precomputed lighting hooks (bake track)
#include "noise.hlsli"

// ---- light loop spans ------------------------------------------------------------------
// A loop that can only use indoor lights walks [indoorLightBegin, indoorLightEnd) (shader_shared.h, filled by
// CountLights). It keeps its own indoor test, so the sum and its order are unchanged for any light order; the
// span only drops the iterations over street and stair lights, about 30 of 34 per indoor fragment
// (docs/agent-reports/perf.md: 2.8 to 3.7 ms in the rooms at 4K, bit-identical).
uint LightLoopBegin(bool indoorOnly) { return indoorOnly ? g.indoorLightBegin : 0u; }
uint LightLoopEnd(bool indoorOnly)   { return indoorOnly ? g.indoorLightEnd : g.lightCount; }

// ---- tunables -------------------------------------------------------------------------
static const float SHADOW_NORMAL_OFFSET = 1.5;     // in shadow texels, scaled up on grazing receivers
static const float SHADOW_CONST_BIAS    = 0.00015; // NDC depth
static const float SHADOW_MAX_SLOPE_CORR = 0.004;  // cap on receiver-plane correction per tap
static const float LIGHT_SOURCE_RADIUS  = 0.18;    // m; widens point-light highlights (no pin-pricks)
static const float URBAN_HORIZON_OCCL   = 0.55;    // reflections near the horizon mostly see other buildings

static const float2 POISSON16[16] =
{
    float2( 0.2325, -0.5631), float2( 0.7064, -0.7061), float2(-0.4471, -0.0776), float2(-0.2608, -0.7045),
    float2(-0.9541,  0.0746), float2(-0.6950,  0.6768), float2( 0.1380,  0.8507), float2( 0.0386, -0.0175),
    float2( 0.3061,  0.3321), float2( 0.6412,  0.0045), float2(-0.3000,  0.8521), float2(-0.7667, -0.5364),
    float2( 0.6411,  0.7435), float2(-0.2771,  0.3679), float2( 0.9477, -0.3009), float2( 0.0857, -0.9804)
};

// Specular response per material (specular track, docs/agent-reports/specular.md):
// - Sphere lights. Every point light is a sphere of radius LightSourceRadius (light_desc.h). Specular uses the point on
//   the sphere nearest the reflected ray (representative point) and rescales the lobe by (a / a')^2, so a lamp mirrors as
//   a disc of its real size on smooth surfaces and as a broad soft sheen on rough ones, with the same energy.
// - The radiance you see. A mirror image carries the radiance of the surface it shows (radiance is constant along a
//   ray). What the camera sees of a shaded lamp is its bulb at I * emitterTransmit / (pi r^2) (LightEmitterRadiance,
//   scene.hlsl); the rest of the flux leaves through the shade, which glows far dimmer than that (ShadeFixtureGlass).
//   So every reflection lobe of a point light (GGX base, water or glaze coat, cloth sheen) uses the light's irradiance
//   times LightSeenTransmit (light_desc.h), the same share the visible emitter uses; diffuse keeps the full irradiance. Lights without
//   a shade or lens transmission (street lamps, entrance and stair lights) have share 1 and are unchanged.
// - Emitter cap. A reflection can never be brighter than the emitter it mirrors times Fresnel: the specular of each
//   light is clamped to F * LightEmitterRadiance (the radiance scene.hlsl gives the visible bulb or lens). This is the
//   physical bound, and it removes the single-pixel fireflies that bloom would otherwise smear into blocks.
// - Specular anti-aliasing. Surface.specAA is the variance of the shading normal across the pixel, added to alpha^2
//   (normal-distribution filtering after Kaplanyan et al. 2016 / Tokuyoshi and Kaplanyan 2019), so thin tubes, wires
//   and bumpy normals widen their highlight instead of sparkling as the camera moves.
// - Two lobes where a surface has two interfaces: a water film or glaze (coat: sharp, its own normal and f0) over a
//   rougher base (broad). Light the coat reflects does not reach the base.
// - Cloth: a sheen lobe (the inverted "Charlie" distribution of Estevez and Kulla 2017 with the Neubelt and Pettineo
//   2013 visibility) instead of a GGX highlight.
// - Metals: Schlick with an edge tint at 82 degrees (Hoffman's reparameterisation of Lazanyi's model), so aluminium and
//   brass keep their slight darkening before the grazing white.
struct Surface
{
    float3 albedo;
    float  rough;     // perceptual roughness
    float  metal;
    float  f0;        // dielectric reflectance at normal incidence
    float3 N;         // shading normal (world)
    float  occl;      // ambient occlusion (vertex * texture)
    float  diffuseEnvBoost; // extra ambient scale (1 = none)
    bool   indoor;    // VF_INDOOR: lit only by indoor lights; the caller adds indoor ambient
    float4 bake;      // precomputed lighting at this pixel (bake.hlsli BakeDiffuse); 0 = none
    float  specAA;    // normal variance over the pixel, added to alpha^2 (0 = none)
    float  coat;      // coverage of a smooth top layer (water film, glaze) 0..1
    float  coatRough; // its perceptual roughness
    float  coatF0;    // its reflectance at normal incidence (water 0.02, glaze 0.045)
    float3 coatN;     // its normal (water lies flatter than the bumps under it)
    float  sheen;     // cloth sheen weight 0..1; > 0 replaces the GGX highlight of the base
    float  sheenRough;// sheen lobe roughness (velvet ~0.3, cotton ~0.6)
    float3 edgeTint;  // metals: reflectance at 82 degrees relative to Schlick's (1 = plain Schlick)
    float3 through;   // thin cloth: diffuse albedo for light that falls on the far face and shines through (0 = opaque)
    float  occlBack;  // ambient occlusion of the far face
    float  glint;     // how much of the pixel is glinting snow: the snow paths set it, SnowGlints reads it once (scene.hlsl)
    bool   slot;      // inside a joint between panels: no lamp reaches it
};

Surface DefaultSurface()
{
    Surface s;
    s.albedo = 0.5; s.rough = 0.8; s.metal = 0.0; s.f0 = 0.04;
    s.N = float3(0, 1, 0); s.occl = 1.0; s.diffuseEnvBoost = 1.0; s.indoor = false; s.bake = 0;
    s.specAA = 0.0; s.coat = 0.0; s.coatRough = 0.05; s.coatF0 = 0.02; s.coatN = float3(0, 1, 0);
    s.sheen = 0.0; s.sheenRough = 0.5; s.edgeTint = 1.0; s.through = 0.0; s.occlBack = 1.0; s.glint = 0.0; s.slot = false;
    return s;
}

// ---- debug views (DEBUG_* in shader_shared.h). Views below DEBUG_DIRECT belong to post: the scene renders normally.
bool DebugScene()     { return g.debugView >= DEBUG_DIRECT && g.debugView <= DEBUG_ALBEDO; }  // not DEBUG_PPR_CONFIDENCE
bool DebugKeepDirect()   { return !DebugScene() || g.debugView == DEBUG_DIRECT || g.debugView == DEBUG_SPECULAR; }
bool DebugKeepIndirect() { return !DebugScene() || g.debugView == DEBUG_INDIRECT || g.debugView == DEBUG_SPECULAR; }
bool DebugKeepEmissive() { return !DebugScene() || g.debugView == DEBUG_EMISSIVE; }
float DebugDiffuseScale() { return g.debugView == DEBUG_SPECULAR ? 0.0 : 1.0; }

// ---- BRDF -----------------------------------------------------------------------------
float3 FresnelSchlick(float3 F0, float VoH)
{
    float f = pow(1.0 - saturate(VoH), 5.0);
    return F0 + (1.0 - F0) * f;
}

// Schlick with a tint at mu = 1/7 (about 82 degrees): F = Schlick - a mu (1 - mu)^6 with a chosen so that
// F(1/7) = tint * Schlick(1/7). tint 1 reproduces Schlick exactly.
float3 FresnelEdgeTint(float3 F0, float3 tint, float VoH)
{
    const float mb = 1.0 / 7.0;
    const float omb = 1.0 - mb;
    float3 s82 = F0 + (1.0 - F0) * pow(omb, 5.0);
    float3 a = s82 * (1.0 - tint) / (mb * pow(omb, 6.0));
    float c = saturate(VoH);
    float oc = 1.0 - c;
    return saturate(F0 + (1.0 - F0) * pow(oc, 5.0) - a * c * pow(oc, 6.0));
}

float D_GGX(float NoH, float a)
{
    float a2 = a * a;
    float t = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / (PI * t * t);
}

// Height-correlated Smith visibility, approximated (includes the 1/(4 NoL NoV) term).
float V_SmithApprox(float NoV, float NoL, float a)
{
    float gv = NoL * (NoV * (1.0 - a) + a);
    float gl = NoV * (NoL * (1.0 - a) + a);
    return 0.5 / max(gv + gl, 1e-5);
}

// Inverted (sheen) distribution of Estevez and Kulla 2017 and the cloth visibility of Neubelt and Pettineo 2013.
float D_Sheen(float NoH, float a)
{
    float inv = 1.0 / max(a, 0.05);
    float sin2 = saturate(1.0 - NoH * NoH);
    return (2.0 + inv) * pow(sin2, 0.5 * inv) / (2.0 * PI);
}
float V_Sheen(float NoV, float NoL) { return 1.0 / max(4.0 * (NoL + NoV - NoL * NoV), 1e-4); }

// GGX alpha of a perceptual roughness, widened by the pixel's normal variance.
float SpecAlpha(float rough, float specAA)
{
    float a = max(rough * rough, 0.002);
    return sqrt(min(a * a + specAA, 1.0));
}

// Normal-distribution filtering for specular anti-aliasing (Kaplanyan et al. 2016; Tokuyoshi and Kaplanyan 2019):
// the change of the shading normal across the pixel is treated as extra slope variance and added to alpha^2, capped.
// Call from uniform control flow (screen-space derivatives).
static const float SPEC_AA_VARIANCE  = 0.15;   // screen-space variance scale (sigma^2 of the pixel filter)
static const float SPEC_AA_THRESHOLD = 0.20;   // cap on the added alpha^2, so a tube's silhouette is not made matte
float SpecularAAVariance(float3 N)
{
    float3 dx = ddx(N), dy = ddy(N);
    return min(2.0 * SPEC_AA_VARIANCE * (dot(dx, dx) + dot(dy, dy)), SPEC_AA_THRESHOLD);
}

// Direction toward the point of a sphere (centre toL, radius r) nearest the ray R (Karis 2013, sign corrected).
float3 SphereSpecDir(float3 toL, float3 R, float r)
{
    float3 centerToRay = dot(toL, R) * R - toL;
    float len = length(centerToRay);
    float3 p = toL + centerToRay * saturate(r / max(len, 1e-6));
    // A receiver within the sphere can have its representative point at the receiver itself.
    return dot(p, p) > 1e-8 ? normalize(p) : toL * rsqrt(max(dot(toL, toL), 1e-8));
}

// One GGX lobe for a light seen through the sphere: D * V * NoL with the sphere normalisation, F separately.
float GGXSphereLobe(float3 N, float3 V, float3 Lc, float3 Ls, float a, float widen, out float VoH)
{
    float NoL = saturate(dot(N, Lc));
    float3 halfDir = V + Ls;
    float3 H = halfDir * rsqrt(max(dot(halfDir, halfDir), 1e-8));
    float NoV = max(dot(N, V), 1e-4);
    float NoH = saturate(dot(N, H));
    VoH = saturate(dot(V, H));
    float aw = saturate(a + widen);
    float norm = (a / aw) * (a / aw);
    return D_GGX(NoH, a) * V_SmithApprox(NoV, NoL, a) * norm * NoL;
}

// Reflected radiance of one light. toL: vector to the light centre; E: pi-premultiplied irradiance at the surface
// (colour * intensity * falloff * shade * level); radius: emitter radius (0: a point); emit: radiance of the visible
// emitter toward this surface (0: no cap); seen: share of the light's radiance seen on its emitter (LightSeenTransmit),
// applied to the reflection lobes only. Diffuse uses the centre direction, specular the representative point.
float3 LightBRDF(Surface s, float3 V, float3 toL, float3 E, float radius, float3 emit, float seen = 1.0)
{
    float dist = length(toL);
    float3 Lc = toL / max(dist, 1e-4);
    float NoL = saturate(dot(s.N, Lc));
    float widen = radius / (2.0 * max(dist, radius + 1e-3));

    // base lobe: GGX, or cloth sheen
    float3 F0 = lerp(s.f0.xxx, s.albedo, s.metal);
    float3 spec = 0;
    float3 Fb = 0;
    if (NoL > 0.0)
    {
        float3 R = reflect(-V, s.N);
        float3 Ls = radius > 0.0 ? SphereSpecDir(toL, R, radius) : Lc;
        float VoH;
        if (s.sheen > 0.0)
        {
            float3 H = normalize(V + Lc);
            float NoV = max(dot(s.N, V), 1e-4);
            float sh = D_Sheen(saturate(dot(s.N, H)), s.sheenRough) * V_Sheen(NoV, NoL) * NoL;
            spec = s.sheen * sqrt(max(s.albedo, 0.0)) * sh;
            Fb = s.sheen * 0.1;
        }
        else
        {
            float a = SpecAlpha(s.rough, s.specAA);
            float lobe = GGXSphereLobe(s.N, V, Lc, Ls, a, widen, VoH);
            Fb = s.metal > 0.0 ? FresnelEdgeTint(F0, lerp(1.0, s.edgeTint, s.metal), VoH) : FresnelSchlick(F0, VoH);
            spec = lobe * Fb;
        }
    }
    float3 diff = s.albedo * (1.0 - s.metal) * (1.0 - Fb) * NoL;

    // coat lobe: water film or glaze over the base; what it reflects does not reach the base
    float3 coatSpec = 0;
    float Fc = 0;
    if (s.coat > 0.0)
    {
        float NoLc = saturate(dot(s.coatN, Lc));
        if (NoLc > 0.0)
        {
            float3 Rc = reflect(-V, s.coatN);
            float3 Lsc = radius > 0.0 ? SphereSpecDir(toL, Rc, radius) : Lc;
            float VoHc;
            float lobe = GGXSphereLobe(s.coatN, V, Lc, Lsc, SpecAlpha(s.coatRough, s.specAA), widen, VoHc);
            Fc = s.coat * FresnelSchlick(s.coatF0.xxx, VoHc).x;
            coatSpec = lobe * Fc;
        }
        float NoVc = saturate(dot(s.coatN, V));
        float through = 1.0 - s.coat * FresnelSchlick(s.coatF0.xxx, NoVc).x;
        spec *= through;
        diff *= through;
    }

    float3 specRad = PI * (spec + coatSpec) * (E * seen);   // the reflection shows the emitter as it is seen
    if (any(emit > 0.0))   // a mirror image is never brighter than its emitter times Fresnel
        specRad = min(specRad, emit * max(max(Fb, Fc), 0.02));
    return diff * E * DebugDiffuseScale() + specRad;
}

// Reflected radiance for one light with pi-premultiplied irradiance E arriving from the unit direction L.
// alphaWiden: the old source-size widening (radius / (2 distance)), kept for callers outside this file.
float3 DirectBRDF(Surface s, float3 V, float3 L, float3 E, float alphaWiden)
{
    // A distant source of angular radius ~2 alphaWiden: same as a sphere of that size at unit distance.
    return LightBRDF(s, V, L, E, 2.0 * alphaWiden, 0.0);
}

// ---- sun shadow -----------------------------------------------------------------------
struct ShadowCoord
{
    float3 uvz;     // shadow map uv and NDC depth
    float2 dzduv;   // receiver-plane depth gradient
};

// Call from uniform control flow (uses ddx/ddy).
ShadowCoord MakeShadowCoord(float3 wpos, float3 Ngeo)
{
    Texture2D<float> sm = ResourceDescriptorHeap[SLOT_SHADOWMAP];
    uint w, h;
    sm.GetDimensions(w, h);
    // World size of one texel from the projection's x scale (orthographic sun frustum).
    float3 col0 = float3(g.sunViewProj[0][0], g.sunViewProj[1][0], g.sunViewProj[2][0]);
    float texelWorld = 2.0 / max(length(col0) * float(w), 1e-4);
    float NoL = saturate(dot(Ngeo, g.sunDir));
    float sinT = sqrt(saturate(1.0 - NoL * NoL));
    float offset = texelWorld * SHADOW_NORMAL_OFFSET * (0.5 + 1.5 * sinT) * (1.0 + 0.15 * g.sunShadowSoftness);
    float4 clip = mul(float4(wpos + Ngeo * offset, 1.0), g.sunViewProj);
    float3 ndc = clip.xyz / clip.w;
    ShadowCoord sc;
    sc.uvz = float3(ndc.xy * float2(0.5, -0.5) + 0.5, ndc.z);

    float3 dx = ddx(sc.uvz);
    float3 dy = ddy(sc.uvz);
    float det = dx.x * dy.y - dx.y * dy.x;
    float2 grad = 0;
    if (abs(det) > 1e-12)
    {
        grad.x = (dy.y * dx.z - dx.y * dy.z) / det;
        grad.y = (dx.x * dy.z - dy.x * dx.z) / det;
    }
    sc.dzduv = grad;
    return sc;
}

// Wide soft PCF: 16 Poisson taps over a disc of g.sunShadowSoftness texels, rotated per pixel.
// The same plane from a smooth normal instead of the triangle. On curved cloth the per-triangle slope steps at every
// edge, and with a wide filter that prints the mesh as hard-edged darker triangles. The shadow projection is
// orthographic, so its columns are the light's axes: a plane with normal N has dz/dx = -(N.x' / |x|) (|z| / N.z').
float2 ShadowPlaneOf(float3 N)
{
    float3 c0 = float3(g.sunViewProj[0][0], g.sunViewProj[1][0], g.sunViewProj[2][0]);
    float3 c1 = float3(g.sunViewProj[0][1], g.sunViewProj[1][1], g.sunViewProj[2][1]);
    float3 c2 = float3(g.sunViewProj[0][2], g.sunViewProj[1][2], g.sunViewProj[2][2]);
    float l2 = max(length(c2), 1e-6);
    float n2 = dot(N, c2) / l2;
    float k = l2 / (n2 < 0.0 ? min(n2, -0.15) : max(n2, 0.15));   // grazing: the clamp in SunShadow takes over
    return 2.0 * k * float2(-dot(N, c0) / max(dot(c0, c0), 1e-12), dot(N, c1) / max(dot(c1, c1), 1e-12));
}

float SunShadow(ShadowCoord sc, float2 pixel)
{
    float3 p = sc.uvz;
    if (any(p.xy < 0.0) || any(p.xy > 1.0) || p.z > 1.0 || p.z < 0.0) return 1.0;
    Texture2D<float> sm = ResourceDescriptorHeap[SLOT_SHADOWMAP];
    uint w, h;
    sm.GetDimensions(w, h);
    float radius = max(g.sunShadowSoftness, 0.75) / float(w);
    float ang = PixelNoise(pixel) * TWO_PI;
    float sa, ca;
    sincos(ang, sa, ca);
    float2x2 rot = float2x2(ca, -sa, sa, ca);
    float quant = (abs(sc.dzduv.x) + abs(sc.dzduv.y)) / float(w);
    float zBase = p.z - SHADOW_CONST_BIAS - min(quant, SHADOW_MAX_SLOPE_CORR);
    float sum = 0.0;
    [unroll] for (int i = 0; i < 16; ++i)
    {
        float2 o = mul(POISSON16[i], rot) * radius;
        float corr = clamp(dot(o, sc.dzduv), -SHADOW_MAX_SLOPE_CORR, SHADOW_MAX_SLOPE_CORR);
        sum += sm.SampleCmpLevelZero(sShadow, p.xy + o, zBase + corr);
    }
    float s = sum * (1.0 / 16.0);
    // Fade to lit at the very border of the map.
    float2 edge = min(p.xy, 1.0 - p.xy);
    float fade = saturate(min(edge.x, edge.y) * 40.0);
    return lerp(1.0, s, fade);
}

// ---- shadowed point light (static six-face depth, LampShadowGPU) ------------------------
static const float LAMP_SHADOW_NORMAL_OFFSET = 1.5;  // in shadow texels at the receiver's distance
static const float LAMP_SHADOW_BIAS = 0.00002;       // NDC depth

float LampShadow(float3 wpos, float3 Ngeo, float2 pixel)
{
    StructuredBuffer<LampShadowGPU> lb = ResourceDescriptorHeap[SLOT_LAMP_SHADOW_DATA];
    LampShadowGPU ls = lb[0];
    if (ls.active < 0.5) return 1.0;
    float dist = length(wpos - ls.pos);
    // A face texel covers about 2 * dist / size metres (90-degree faces, slightly widened).
    float3 p = wpos + Ngeo * (LAMP_SHADOW_NORMAL_OFFSET * 2.0 * dist * ls.texel);
    float3 d = p - ls.pos;
    float3 a = abs(d);
    uint face = (a.x >= a.y && a.x >= a.z) ? (d.x >= 0.0 ? 0u : 1u)
              : (a.y >= a.z ? (d.y >= 0.0 ? 2u : 3u) : (d.z >= 0.0 ? 4u : 5u));
    float4 clip = mul(float4(p, 1.0), ls.viewProj[face]);
    float3 ndc = clip.xyz / clip.w;
    if (ndc.z >= 1.0) return 1.0;  // beyond the light's range
    float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    Texture2DArray<float> sm = ResourceDescriptorHeap[SLOT_LAMP_SHADOW];
    // 8 rotated Poisson taps over ~1.5 texels: the fixture is small, so contact shadows stay crisp.
    float ang = PixelNoise(pixel) * TWO_PI;
    float sa, ca;
    sincos(ang, sa, ca);
    float2x2 rot = float2x2(ca, -sa, sa, ca);
    float sum = 0.0;
    [unroll] for (int i = 0; i < 16; i += 2)
    {
        float2 o = mul(POISSON16[i], rot) * (1.5 * ls.texel);
        sum += sm.SampleCmpLevelZero(sShadow, float3(uv + o, float(face)), ndc.z - LAMP_SHADOW_BIAS);
    }
    return sum * (1.0 / 8.0);
}

// ---- ambient ---------------------------------------------------------------------------
// Analytic fit of the split-sum environment BRDF (Karis, "mobile" approximation).
float3 EnvBRDFApprox(float3 F0, float rough, float NoV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    float4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    return F0 * AB.x + AB.y;
}

float SpecularOcclusion(float NoV, float ao, float rough)
{
    return saturate(pow(NoV + ao, exp2(-16.0 * rough - 1.0)) - 1.0 + ao);
}

// What a smooth coat (water film, glaze) mirrors of the sky, factored out for mirrored puddles (docs/design/
// puddles-ppr.md, pass 4). env is the sky radiance it reflects, E its Fresnel times coverage, k the horizon, urban
// skyline and specular occlusion. AmbientLight adds env * E * k. The PPR receiver encodes E.x * k (times the fog
// transmittance) as its weight, and the resolve recomputes env with StillWaterSky (weathering.hlsli), so
// HDR += confidence * weight * (reflected - env) swaps the sky for the reflection without double energy.
struct CoatSky { float3 env; float3 E; float k; };
CoatSky CoatSkyReflection(float3 coatN, float coatF0, float coatRough, float coat, float specAA, float occl,
                          float3 V, float3 Ngeo, float levels)
{
    CoatSky o;
    float NoVc = max(dot(coatN, V), 1e-4);
    float roughC = sqrt(SpecAlpha(coatRough, specAA));
    float3 Rc = reflect(-V, coatN);
    float hc = saturate(1.0 + 1.2 * dot(Rc, Ngeo));
    float uc = lerp(URBAN_HORIZON_OCCL, 1.0, smoothstep(-0.05, 0.45, Rc.y));
    o.E = EnvBRDFApprox(coatF0.xxx, roughC, NoVc) * coat;
    o.env = SkyRadiance(Rc, sqrt(saturate(roughC)) * max(levels - 4.0, 0.0));
    o.k = hc * hc * uc * SpecularOcclusion(NoVc, occl, roughC);
    return o;
}

float3 AmbientLight(Surface s, float3 V, float3 Ngeo)
{
    float levels = SkyMipCount();
    float NoV = max(dot(s.N, V), 1e-4);
    // Diffuse: very blurred sky toward N, ground below the horizon.
    float3 nUp = normalize(float3(s.N.x, max(s.N.y, 0.05), s.N.z));
    float3 skyN = SkyRadiance(nUp, max(levels - 5.0, 0.0));
    float skyW = saturate(0.5 + 0.5 * s.N.y);
    float3 irr = lerp(g.groundColor, skyN, skyW);
    float3 diffuse = s.albedo * (1.0 - s.metal) * BakeOutdoorIrradiance(s.bake, irr * s.occl) * s.diffuseEnvBoost;

    // Specular: roughness-chosen mip in the reflection direction (alpha widened by the pixel's normal variance).
    float roughAA = sqrt(SpecAlpha(s.rough, s.specAA));
    float3 R = reflect(-V, s.N);
    float mip = sqrt(saturate(roughAA)) * max(levels - 4.0, 0.0);
    float3 env = SkyRadiance(R, mip);
    float horizon = saturate(1.0 + 1.2 * dot(R, Ngeo));
    horizon *= horizon;
    float urban = lerp(URBAN_HORIZON_OCCL, 1.0, smoothstep(-0.05, 0.45, R.y));
    float3 F0 = lerp(s.f0.xxx, s.albedo, s.metal);
    float so = SpecularOcclusion(NoV, s.occl, roughAA);
    float3 envBRDF = s.sheen > 0.0 ? s.sheen * sqrt(max(s.albedo, 0.0)) * 0.12 * (1.0 - NoV) : EnvBRDFApprox(F0, roughAA, NoV);
    float3 spec = env * envBRDF * (horizon * urban * so);

    if (s.coat > 0.0)
    {   // the film or glaze mirrors the sky sharply; what it reflects does not reach the base
        CoatSky c = CoatSkyReflection(s.coatN, s.coatF0, s.coatRough, s.coat, s.specAA, s.occl, V, Ngeo, levels);
        float through = 1.0 - c.E.x;
        spec = spec * through + c.env * c.E * c.k;
        diffuse *= through;
    }
    if (any(s.through > 0.0))
    {   // the sky and ground the far face looks at; the bake belongs to the near face
        float3 back = normalize(float3(-s.N.x, max(-s.N.y, 0.05), -s.N.z));
        diffuse += s.through * s.occlBack
                 * lerp(g.groundColor, SkyRadiance(back, max(levels - 5.0, 0.0)), saturate(0.5 - 0.5 * s.N.y));
    }
    return diffuse * DebugDiffuseScale() + spec;
}

// ---- full direct + ambient ------------------------------------------------------------
// The radiance a light's emitter shows toward wpos (light_desc.h), times level and shade: the cap for its reflection.
float3 LightEmitCap(PointLight L, float level, float shade)
{
    float r = LightSourceRadius(L, LIGHT_SOURCE_RADIUS);
    return L.color * (L.intensity * level * shade * LightSeenTransmit(L) / (PI * r * r));
}

// One point light on a surface, as ShadeLit adds it (without the shadow cube): for callers that must add or remove
// exactly what ShadeLit added for a light (e.g. light a shade glass takes back).
float3 PointLightRadiance(Surface s, PointLight L, float3 wpos, float3 V)
{
    float3 toL = L.pos - wpos;
    float d2 = dot(toL, toL);
    float fall = LightFalloff(L, d2);
    if (fall <= 0.0) return 0;
    float3 Ldir = toL * rsqrt(max(d2, 1e-8));
    float shade = LightShadeAt(L, -Ldir.x, -Ldir.y, -Ldir.z, wpos.y);
    float level = LightLevel(L);
    float3 E = L.color * (L.intensity * level * fall * shade);
    return LightBRDF(s, V, toL, E, LightSourceRadius(L, LIGHT_SOURCE_RADIUS), LightEmitCap(L, level, shade),
                     LightSeenTransmit(L));
}

// Specular images of every point light on one side of a pane (indoor or outdoor lights), with their real sizes and
// the emitter cap: street lamps mirrored in window glass from outside, the room's bulbs in the night-black pane from
// inside. s should be a smooth dielectric with albedo 0 (only the specular term is non-zero then).
float3 MirrorLights(Surface s, float3 wpos, float3 V, bool indoorLights, int exclude = -1)
{
    float3 c = 0;
    if (!DebugKeepDirect()) return c;
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    [loop] for (uint i = LightLoopBegin(indoorLights); i < LightLoopEnd(indoorLights); ++i)
    {
        if (int(i) == exclude) continue;
        if (g.debugLight >= 0 && int(i) != g.debugLight) continue;
        PointLight L = lights[i];
        if ((L.indoor > 0.5) != indoorLights) continue;
        c += PointLightRadiance(s, L, wpos, V);
    }
    return c;
}

// Share of a spherical lamp above the horizon of the surface itself (its geometric normal, not the normal map): 0 when
// the whole sphere is behind the face. Without it a bump that leans toward a lamp behind its face caught the lamp's
// highlight, which put white specks on faces turned away (2026-12-22). height is the lamp centre's distance in front of
// the face; radius the emitter's own, not LIGHT_SOURCE_RADIUS: that one only widens highlights, and would let the stair
// lamp 3 cm behind a window bar's side light it.
static const float LAMP_MIN_RADIUS = 0.02;   // m; a bare tube or bulb without a radius of its own
float LampAboveHorizon(float height, float radius)
{
    return saturate(0.5 + 0.5 * height / max(radius, LAMP_MIN_RADIUS));
}

// The normal of the face of a thin cloth that looks at the light.
float3 LitFace(float3 Ngeo, float3 toLight) { return dot(Ngeo, toLight) < 0.0 ? -Ngeo : Ngeo; }

float3 ShadeLit(Surface s, float3 wpos, float3 Ngeo, float3 V, float sunShadow, float2 pixel = float2(0, 0))
{
    float3 c = 0;
    if (DebugKeepDirect())
    {
        // Sun (no light from behind the geometric surface). A disc of 0.27 degrees.
        // Interiors are behind solid walls: no sun and no sky ambient (indoor ambient comes from the caller).
        // A lamp or the sun lights one face of a thin cloth: the near one through LightBRDF, or the far one, whose light
        // comes through as diffuse. One loop and one shadow lookup serve both (sunShadow is for the lit face, LitFace).
        // A second ShadeLit for the far face made the scene shader too slow to compile on WARP (2026-12-21).
        bool thin = any(s.through > 0.0);
        if (!s.indoor && dot(Ngeo, g.sunDir) > 0.0)
            c += LightBRDF(s, V, g.sunDir, g.sunColor * sunShadow, 0.0047, 0.0);
        else if (!s.indoor && thin)
            c += s.through * saturate(-dot(s.N, g.sunDir)) * g.sunColor * (sunShadow * DebugDiffuseScale());

        StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
        const uint lightEnd = s.slot ? 0u : LightLoopEnd(s.indoor);
        [loop] for (uint i = LightLoopBegin(s.indoor); i < lightEnd; ++i)
        {
            if (g.debugLight >= 0 && int(i) != g.debugLight) continue;
            PointLight L = lights[i];
            if (s.indoor && L.indoor < 0.5) continue;  // street and stair lights stay outside
            float3 toL = L.pos - wpos;
            float d2 = dot(toL, toL);
            float height = dot(Ngeo, toL);
            float fall = LightFalloff(L, d2)          // light_desc.h: range window, sphere or legacy clamp
                       * LampAboveHorizon(thin ? abs(height) : height, L.radius);   // cloth is lit from either side
            if (fall <= 0.0) continue;                // out of range or behind the face
            float3 Ldir = toL * rsqrt(max(d2, 1e-8));
            float shade = LightShadeAt(L, -Ldir.x, -Ldir.y, -Ldir.z, wpos.y);
            float level = LightLevel(L);
            float3 E = L.color * (L.intensity * level * fall * shade);
            if (L.shadowSlot > 0.5)
                E *= LampShadow(wpos, thin ? LitFace(Ngeo, toL) : Ngeo, pixel);
            if (thin) c += s.through * saturate(-dot(s.N, Ldir)) * E * DebugDiffuseScale();
            c += LightBRDF(s, V, toL, E, LightSourceRadius(L, LIGHT_SOURCE_RADIUS), LightEmitCap(L, level, shade),
                           LightSeenTransmit(L));
        }
    }
    if (!s.indoor && DebugKeepIndirect())
        c += AmbientLight(s, V, Ngeo);
    return c;
}

#endif

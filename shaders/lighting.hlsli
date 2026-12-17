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
};

Surface DefaultSurface()
{
    Surface s;
    s.albedo = 0.5; s.rough = 0.8; s.metal = 0.0; s.f0 = 0.04;
    s.N = float3(0, 1, 0); s.occl = 1.0; s.diffuseEnvBoost = 1.0; s.indoor = false; s.bake = 0;
    return s;
}

// ---- BRDF -----------------------------------------------------------------------------
float3 FresnelSchlick(float3 F0, float VoH)
{
    float f = pow(1.0 - saturate(VoH), 5.0);
    return F0 + (1.0 - F0) * f;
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

// Reflected radiance for one light with pi-premultiplied irradiance E (already times NoL? no).
float3 DirectBRDF(Surface s, float3 V, float3 L, float3 E, float alphaWiden)
{
    float NoL = saturate(dot(s.N, L));
    if (NoL <= 0.0) return 0;
    float3 H = normalize(V + L);
    float NoV = max(dot(s.N, V), 1e-4);
    float NoH = saturate(dot(s.N, H));
    float VoH = saturate(dot(V, H));
    float a = max(s.rough * s.rough, 0.002);
    a = saturate(a + alphaWiden);
    float3 F0 = lerp(s.f0.xxx, s.albedo, s.metal);
    float3 F = FresnelSchlick(F0, VoH);
    float3 spec = D_GGX(NoH, a) * V_SmithApprox(NoV, NoL, a) * F;
    float3 diff = s.albedo * (1.0 - s.metal) * (1.0 - F);
    return (diff + PI * spec) * E * NoL;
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

    // Specular: roughness-chosen mip in the reflection direction.
    float3 R = reflect(-V, s.N);
    float mip = sqrt(saturate(s.rough)) * max(levels - 4.0, 0.0);
    float3 env = SkyRadiance(R, mip);
    float horizon = saturate(1.0 + 1.2 * dot(R, Ngeo));
    horizon *= horizon;
    float urban = lerp(URBAN_HORIZON_OCCL, 1.0, smoothstep(-0.05, 0.45, R.y));
    float3 F0 = lerp(s.f0.xxx, s.albedo, s.metal);
    float so = SpecularOcclusion(NoV, s.occl, s.rough);
    float3 spec = env * EnvBRDFApprox(F0, s.rough, NoV) * (horizon * urban * so);
    return diffuse + spec;
}

// ---- full direct + ambient ------------------------------------------------------------
float3 ShadeLit(Surface s, float3 wpos, float3 Ngeo, float3 V, float sunShadow, float2 pixel = float2(0, 0))
{
    float3 c = 0;
    // Sun (no light from behind the geometric surface).
    // Interiors are behind solid walls: no sun and no sky ambient (indoor ambient comes from the caller).
    if (!s.indoor && dot(Ngeo, g.sunDir) > 0.0)
        c += DirectBRDF(s, V, g.sunDir, g.sunColor * sunShadow, 0.0);

    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    [loop] for (uint i = 0; i < g.lightCount; ++i)
    {
        if (g.debugLight >= 0 && int(i) != g.debugLight) continue;
        PointLight L = lights[i];
        if (s.indoor && L.indoor < 0.5) continue;  // street and stair lights stay outside
        float3 toL = L.pos - wpos;
        float d2 = dot(toL, toL);
        float fall = LightFalloff(L, d2);          // light_desc.h: range window, sphere or legacy clamp
        if (fall <= 0.0) continue;
        float dist = sqrt(d2);
        float3 Ldir = toL / max(dist, 1e-4);
        float shade = LightShade(L, -Ldir.x, -Ldir.y, -Ldir.z);
        float3 E = L.color * (L.intensity * LightFlicker(L.flickerChannel) * fall * shade);
        if (L.shadowSlot > 0.5)
            E *= LampShadow(wpos, Ngeo, pixel);
        c += DirectBRDF(s, V, Ldir, E, LightSourceRadius(L, LIGHT_SOURCE_RADIUS) / (2.0 * max(dist, 0.1)));
    }
    if (!s.indoor)
        c += AmbientLight(s, V, Ngeo);
    return c;
}

#endif

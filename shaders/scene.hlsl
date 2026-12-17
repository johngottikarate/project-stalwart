// scene.hlsl - main opaque pass (1) and transparent pass (6). Pulls vertices from SLOT_VERTICES, shades in linear HDR
// (radiance before exposure): GGX + Lambert, soft sun shadow, sky ambient, point lights,
// reveal-threshold weathering, snow, wetness, glass with interior mapping, emissive lamps,
// and exponential height fog with point-light in-scattering.
#include "interior.hlsli"
#include "statue.hlsli"   // statue agent: ShadeStatue
#include "life.hlsli"     // facade/courtyard-life agents: ShadeCloth
#include "interior_mat.hlsli" // interior track: modelled rooms, transparent glass
#include "street_mat.hlsli"   // street track: painted metal, snow banks

struct VSOut
{
    float4 pos        : SV_Position;
    float3 wpos       : WPOS;
    float3 N          : NORMAL;
    float3 T          : TANGENT;
    float3 B          : BITANGENT;
    float2 uv         : UV;
    float2 panelPos   : PANELPOS;
    float2 extra      : EXTRA;
    float  ao         : AO;
    nointerpolation float2 panelSize  : PANELSIZE;
    nointerpolation float4 windowRect : WINRECT;
    nointerpolation float  seed       : SEED;
    nointerpolation uint   flags      : FLAGS;
    nointerpolation uint   material   : MATERIAL;
    BakeInterp bake;                   // precomputed lighting carried to the pixel (bake.hlsli)
};

VSOut VSMain(uint vertexId : SV_VertexID)
{
    StructuredBuffer<Vertex> vb = ResourceDescriptorHeap[SLOT_VERTICES];
    Vertex v = vb[vertexId];
    VSOut o;
    o.pos = mul(float4(v.pos, 1.0), g.viewProj);
    o.wpos = v.pos;
    o.N = v.normal;
    o.T = v.tangent;
    o.B = v.bitangent;
    o.uv = v.uv;
    o.panelPos = v.panelPos;
    o.extra = v.extra;
    o.ao = v.ao;
    o.panelSize = v.panelSize;
    o.windowRect = v.windowRect;
    o.seed = v.seed;
    o.flags = v.flags;
    o.material = min(v.material, uint(MAT_COUNT - 1));
    o.bake = BakeVertex(vertexId, v);
    return o;
}

// The visible emitter takes its light's level and, when the light has an emitter radius, its radiance too
// (light_desc.h LightEmitterRadiance): the bulb you see is the light that lights the room. The nearest light
// within 2.5 m owns the surface; without one it keeps the material's emissive value, steady.
float3 EmitterRadiance(float3 wpos, float3 materialEmissive)
{
    StructuredBuffer<PointLight> lights = ResourceDescriptorHeap[SLOT_LIGHTS];
    float best = 6.25; // only lights within 2.5 m count
    int owner = -1;
    [loop] for (uint i = 0; i < g.lightCount; ++i)
    {
        float3 dv = lights[i].pos - wpos;
        float d2 = dot(dv, dv);
        if (d2 < best) { best = d2; owner = int(i); }
    }
    if (owner < 0) return materialEmissive;
    if (g.debugLight >= 0 && owner != g.debugLight) return 0;
    PointLight L = lights[owner];
    float level = LightFlicker(L.flickerChannel);
    return (L.radius > 0.0 ? L.color * LightEmitterRadiance(L) : materialEmissive) * level;
}

float4 PSMain(VSOut i) : SV_Target
{
    // Orthonormal frame (keeps the supplied bitangent's handedness).
    float3 Ng = normalize(i.N);
    float3 T = i.T - Ng * dot(Ng, i.T);
    T = dot(T, T) > 1e-8 ? normalize(T) : normalize(cross(abs(Ng.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0), Ng));
    float3 B = i.B - Ng * dot(Ng, i.B) - T * dot(T, i.B);
    B = dot(B, B) > 1e-8 ? normalize(B) : cross(Ng, T);

    float3 V = normalize(g.cameraPos - i.wpos);

    PixelIn pin;
    pin.wpos = i.wpos; pin.Ng = Ng; pin.T = T; pin.B = B;
    pin.uv = i.uv; pin.panelPos = i.panelPos; pin.panelSize = i.panelSize;
    pin.extra = i.extra; pin.windowRect = i.windowRect; pin.seed = i.seed;
    pin.flags = i.flags; pin.material = i.material; pin.ao = saturate(i.ao);

    // Sun shadow coordinates need derivatives: evaluate in uniform control flow.
    ShadowCoord sc = MakeShadowCoord(i.wpos, Ng);
    float sunShadow = SunShadow(sc, i.pos.xy);

    StructuredBuffer<MaterialGPU> mats = ResourceDescriptorHeap[SLOT_MATERIALS];
    MaterialGPU m = mats[i.material];

    // ---- textures ----
    float3 texAlb = 1.0;
    float3 tn = float3(0, 0, 1);
    float3 arm = float3(1.0, 1.0, 0.0);
    bool textured = m.texSet >= 0;
    if (textured)
    {
        uint base = SLOT_TEXSET_BASE + 3u * uint(m.texSet);
        Texture2D<float4> tAlb = ResourceDescriptorHeap[NonUniformResourceIndex(base + 0u)];
        Texture2D<float4> tNrm = ResourceDescriptorHeap[NonUniformResourceIndex(base + 1u)];
        Texture2D<float4> tArm = ResourceDescriptorHeap[NonUniformResourceIndex(base + 2u)];
        float2 tuv = float2(i.uv.x, -i.uv.y) / max(m.tileMeters, 0.01);
        // each precast slab gets its own crop of the scan (cast separately, breaks tiling)
        if ((i.flags & VF_FACADE) != 0u && i.material == MAT_PANEL)
            tuv += float2(HashF(i.seed + 0.13), HashF(i.seed + 0.17));
        texAlb = tAlb.Sample(sWrap, tuv).rgb;
        tn = tNrm.Sample(sWrap, tuv).xyz * 2.0 - 1.0;   // OpenGL: +green = +bitangent (up)
        arm = tArm.Sample(sWrap, tuv).rgb;
    }

    float3 nts = normalize(lerp(float3(0, 0, 1), tn, m.normalStrength));
    float3 N = normalize(T * nts.x + B * nts.y + Ng * nts.z);

    float3 albedo = textured ? texAlb * m.tint : m.tint;
    float rough = textured ? saturate(arm.g * m.roughScale) : saturate(m.roughScale);
    if ((i.flags & VF_ALBEDO_OVERRIDE) != 0u)
    {   // per-object colour from the generator (windowRect is free on non-facade surfaces)
        albedo = textured ? texAlb * i.windowRect.rgb : i.windowRect.rgb;
        if (i.windowRect.a > 0.0) rough = saturate(i.windowRect.a);
    }
    float metal = m.metalness < 0.0 ? arm.b : m.metalness;
    float texAO = textured ? arm.r : 1.0;

    // Transparent surfaces (pass 6): premultiplied radiance and coverage.
    if (m.kind == KIND_TRANSPARENT || (m.kind == KIND_GLASS && (i.flags & VF_REAL_INTERIOR) != 0u))
    {
        float4 tc = ShadeTransparent(pin, V, sunShadow, albedo, rough);
        float3 inscatter = ApplyFog(0.0, i.wpos);
        float3 trans = ApplyFog(1.0, i.wpos) - inscatter;
        return float4(max(tc.rgb * trans + inscatter * tc.a, 0.0), saturate(tc.a));
    }

    float3 rad;
    if (m.kind == KIND_GLASS)
    {
        rad = ShadeGlass(pin, V, sunShadow);
    }
    else
    {
        if (i.material == MAT_FRAME)
            ShadeFrame(pin, texAlb, albedo, rough, metal);
        if (i.material == MAT_STATUE)
            ShadeStatue(pin, texAlb, albedo, rough, metal, N);
        if (i.material == MAT_CLOTH)
            ShadeCloth(pin, albedo, rough);
        if (i.material >= MAT_PLASTER && i.material <= MAT_BULB)
            ShadeInteriorMaterial(pin, albedo, rough, metal, N);
        if (i.material == MAT_PAINTED_METAL || i.material == MAT_SNOW)
            ShadeStreetMaterial(pin, albedo, rough, metal, N);

        if (i.material == MAT_PANEL || i.material == MAT_CONCRETE)
        {
            if ((i.flags & VF_FACADE) != 0u)
                WeatherFacade(pin, albedo, rough, N);
            else
                WeatherGenericConcrete(pin, albedo, rough);
        }

        if (m.kind == KIND_SEALANT)
        {   // tar-like joint sealant, glossy when wet
            albedo *= lerp(0.8, 1.1, VNoise(i.uv * 6.0));
            rough = lerp(rough, 0.12, saturate(g.wetness * 0.9));
        }

        if (i.material == MAT_ASPHALT || i.material == MAT_DIRT || i.material == MAT_ROOF)
        {   // macro variation so a 3 m scan does not read as a grid over 140 m
            float mv = Fbm(i.wpos.xz * 0.045 + 7.0, 3);
            albedo *= lerp(0.8, 1.12, mv) * lerp(1.0, 0.85, Reveal(0.3 + 0.5 * VNoise(i.wpos.xz * 0.3), 0.3) * 0.6);
        }

        Surface s = DefaultSurface();
        s.albedo = albedo;
        s.rough = max(rough, 0.03);
        s.metal = saturate(metal);
        s.N = N;
        s.occl = saturate(i.ao) * texAO;
        s.indoor = (i.flags & VF_INDOOR) != 0u;
        s.bake = BakeDiffuse(i.bake, i.wpos, Ng);
        float snow = 0.0;
        if (!s.indoor)
        {
            snow = ApplySnow(pin, s);
            ApplyWetness(pin, s, snow, 1.0 - texAO);
        }
        if (i.material == MAT_ASPHALT || i.material == MAT_DIRT)
            s.N = dot(s.N, V) < 0.0 ? normalize(s.N + Ng * 0.5) : s.N; // no back-facing bumps

        rad = ShadeLit(s, i.wpos, Ng, V, sunShadow, i.pos.xy);
        if (s.indoor)
            rad += BakeIndoorAmbient(s.bake, s.albedo * (1.0 - s.metal), IndoorAmbient(s, pin, V));

        if (m.kind == KIND_EMISSIVE)
            rad += EmitterRadiance(i.wpos, m.emissive);
    }

    rad = ApplyFog(rad, i.wpos);
    return float4(max(rad, 0.0), 1.0);
}

// scene.hlsl - main opaque pass (1) and transparent pass (6). Pulls vertices from SLOT_VERTICES, shades in linear HDR
// (radiance before exposure): GGX + Lambert, soft sun shadow, sky ambient, point lights,
// reveal-threshold weathering, snow, wetness, glass with interior mapping, emissive lamps,
// and exponential height fog with point-light in-scattering.
#define STALWART_PANEL_SCAN_HOOK 1
#include "interior.hlsli"
#include "statue.hlsli"   // statue agent: ShadeStatue
#include "life.hlsli"     // facade/courtyard-life agents: ShadeCloth
#include "interior_mat.hlsli" // interior track: modelled rooms, transparent glass
#include "street_mat.hlsli"   // street track: painted metal, snow banks
#include "roof_floor.hlsli"   // shading track: roofs and walked floors (MAT_TREAD)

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
    precise float4 clip = mul(float4(v.pos, 1.0), g.viewProj);   // must equal shadow.hlsl pass 1 bit for bit
    o.pos = clip;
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

// ---- frosted bulb envelope (specular track, docs/agent-reports/specular.md "Soft bulbs") --------------------------
// A frosted or opal bulb is a glass envelope lit from inside by a filament at the light's centre. The glass at p
// receives E = I cos(theta_i) / d^2 from the filament (d = |p - centre|, theta_i between the glass normal and the ray
// from the centre) and sends it on through the etched surface in a lobe around that ray, the refracted direction of a
// rough interface (Walter et al. 2007). Seen from outside, the point of the globe that faces the camera looks down
// the lobe (bright core) and the limb looks across it (dim edge): limb darkening, as on a star.
//   Profile D(mu), mu = cos(exit ray, view): a broad lobe for the frost plus a narrow one for the filament blurred
//   through it. Each lobe is normalised over the projected hemisphere (integral of D(mu) 2 mu dmu = 1), so
//   (1) every point of the glass keeps its exitance, (2) a sphere keeps the intensity I * emitterTransmit toward every
//   direction (its disc averages to the old uniform radiance), and (3) by Gauss's theorem the flux through ANY
//   closed envelope, globe and neck alike, is the light's own. The reflection cap (lighting.hlsli LightEmitCap) is
//   the disc average, so mirrored and seen bulbs still agree; light_desc.h is unchanged.
static const float BULB_BROAD_N = 3.0;    // frost: (n + 2) / 2 mu^n
static const float BULB_CORE_N = 16.0;    // filament glow through the frost, half-width about 0.29 of the disc radius
static const float BULB_CORE_SHARE = 0.6; // share of the light in the core lobe
// Pixel prefilter: a lobe narrower than a pixel is replaced by its disc average (exactly 1), so a distant bulb neither
// sparkles nor changes its total brightness. Fade ranges in projected radius (pixels).
static const float2 BULB_CORE_KEEP = float2(3.0, 7.0);
static const float2 BULB_BROAD_KEEP = float2(1.0, 3.0);

float NormalisedLobe(float mu, float n) { return 0.5 * (n + 2.0) * pow(mu, n); }

// Radiance of the envelope at wpos (geometric normal Ng) toward V, relative to LightEmitterRadiance.
float BulbEnvelopeProfile(PointLight L, float3 wpos, float3 Ng, float3 V)
{
    float3 t = wpos - L.pos;
    float d2 = max(dot(t, t), 1e-10);
    t *= rsqrt(d2);
    float irr = saturate(dot(Ng, t)) * min(L.radius * L.radius / d2, 1.0);   // facets lie just inside the sphere
    float mu = saturate(dot(t, V));
    // Projected radius of the globe in pixels: the y scale of the projection over the view depth.
    float py = length(float3(g.viewProj[0][1], g.viewProj[1][1], g.viewProj[2][1]));
    float w = max(mul(float4(L.pos, 1.0), g.viewProj).w, 1e-3);
    float rpx = L.radius * py / w * 0.5 * g.screenSize.y;
    float core = BULB_CORE_SHARE * saturate((rpx - BULB_CORE_KEEP.x) / (BULB_CORE_KEEP.y - BULB_CORE_KEEP.x));
    float lobes = lerp(NormalisedLobe(mu, BULB_BROAD_N), NormalisedLobe(mu, BULB_CORE_N), core);
    return irr * lerp(1.0, lobes, saturate((rpx - BULB_BROAD_KEEP.x) / (BULB_BROAD_KEEP.y - BULB_BROAD_KEEP.x)));
}

// The visible emitter takes its light's level and, when the light has an emitter radius, its radiance too
// (light_desc.h LightEmitterRadiance): the bulb you see is the light that lights the room. The nearest light
// within 2.5 m owns the surface; without one it keeps the material's emissive value, steady. A bulb (MAT_BULB)
// spreads that radiance over its envelope as frosted glass does (BulbEnvelopeProfile); lenses stay uniform.
float3 EmitterRadiance(float3 wpos, float3 materialEmissive, float3 Ng, float3 V, bool bulb)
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
    float level = LightLevel(L);
    if (L.radius <= 0.0) return materialEmissive * level;
    float profile = bulb ? BulbEnvelopeProfile(L, wpos, Ng, V) : 1.0;
    return L.color * (LightEmitterRadiance(L) * level * profile);
}

// Runs after a depth prepass that has no pixel shader, at depth EQUAL (renderer.cpp). So this shader must keep every
// fragment it gets: no discard/clip, no SV_Depth and no UAV writes. A discard would leave the prepass's depth where
// nothing was shaded, and depth export or UAVs force late Z and give the saving back (perf.md, MJP reference).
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
    pin.panelHeight = 0.5;
    pin.flags = i.flags; pin.material = i.material; pin.ao = saturate(i.ao);

    // Sun shadow coordinates need derivatives: evaluate in uniform control flow. VF_INDOOR is set per primitive, so
    // the branch is uniform across each quad; indoor surfaces never read sunShadow (ShadeLit has no sun indoors and
    // indoor transparents take no sun), so they skip the 16-tap lookup (perf.md: 0.3 to 0.6 ms, bit-identical).
    float sunShadow = 1.0;
    if ((i.flags & VF_INDOOR) == 0u)
    {
        // cloth is thin: the lookup is for the face that looks at the sun (lighting.hlsli LitFace)
        ShadowCoord sc = MakeShadowCoord(i.wpos, i.material == MAT_CLOTH ? LitFace(Ng, g.sunDir) : Ng);
        if (i.material == MAT_CLOTH)
            sc.dzduv = ShadowPlaneOf(Ng);   // folds: no triangle edges in the soft shadow
        sunShadow = SunShadow(sc, i.pos.xy);
    }

    StructuredBuffer<MaterialGPU> mats = ResourceDescriptorHeap[SLOT_MATERIALS];
    MaterialGPU m = mats[i.material];

    // ---- textures ----
    float3 texAlb = 1.0;
    float3 tn = float3(0, 0, 1);
    float3 arm = float3(1.0, 1.0, 0.0);
    float treadH = 0.5;   // MAT_TREAD: the scan's height, for TreadWear
    float facadeRoof = pin.wpos.z > FAR_BLOCK_SPLIT_Z ? ROOF_Y_FAR : ROOF_Y_MAIN;
    bool facadeMastic = i.material == MAT_SEALANT && (i.flags & VF_INDOOR) == 0u &&
                        abs(Ng.y) < 0.1 && pin.wpos.y >= 1.15 && pin.wpos.y <= facadeRoof;
    uint buildingMetal = BuildingMetalScan(pin);
    bool metalScan = buildingMetal != TEXSET_MAX;
    bool textured = m.texSet >= 0 || facadeMastic || metalScan;
    int panelSet = mats[MAT_PANEL].texSet;
    bool hasPanelScan = panelSet == TEXSET_CONCRETE_PANELS || panelSet == TEXSET_PRECONCRETE;
    bool panelScan = hasPanelScan && textured &&
        ((i.material == MAT_PANEL && (i.flags & (VF_FACADE | VF_LOGGIA)) != 0u) || BuildingCastConcrete(pin));
    if (panelScan)
        ShadePanelScan(pin, uint(panelSet), m.tileMeters, texAlb, tn, arm);
    else if (facadeMastic)
        ShadeFacadeMastic(pin, texAlb, tn, arm);
    else if (metalScan)
        ShadeBuildingMetal(pin, buildingMetal, texAlb, tn, arm);
    else if (i.material == MAT_FRAME && textured)
        ShadeFrameScan(pin, texAlb, tn, arm);   // painted-wood scan, grain along each member (weathering.hlsli)
    else if (i.material == MAT_PVC_FRAME && textured)
        ShadePvcScan(pin, texAlb, tn, arm);     // the scan's low-frequency colour only (weathering.hlsli)
    else if (i.material == MAT_TREAD && textured)
        ShadeTreadScan(pin, uint(m.texSet), m.tileMeters, texAlb, tn, arm, treadH);
    else if (i.material == MAT_DIRT && i.panelSize.y < -0.5 && textured)
    {   // FINISH_POTTING_SOIL: the dirt scan over its own mean, so windowRect.rgb is the soil's mean albedo
        float2 suv = float2(i.uv.x, -i.uv.y) / 0.8 + i.seed * 7.0;
        texAlb = TexSetAlbedo(TEXSET_DIRT, suv) /
                 max(TexSetMap(TEXSET_DIRT, TEXMAP_ALBEDO).SampleLevel(sWrap, suv, 16.0).rgb, 0.01);
        tn = TexSetNormalMap(TEXSET_DIRT, suv);
        arm = TexSetArm(TEXSET_DIRT, suv);
    }
    else if (textured)
    {
        uint set = uint(m.texSet);
        float2 tuv = float2(i.uv.x, -i.uv.y) / max(m.tileMeters, 0.01);
        texAlb = TexSetAlbedo(set, tuv);
        tn = TexSetNormalMap(set, tuv);
        arm = TexSetArm(set, tuv);
    }

    float3 nts = normalize(lerp(float3(0, 0, 1), tn, (facadeMastic || metalScan) ? 1.0 : m.normalStrength));
    float3 N = normalize(T * nts.x + B * nts.y + Ng * nts.z);
    // Specular anti-aliasing (uniform control flow): how far the shading normal turns across the pixel.
    float specAA = SpecularAAVariance(N);

    float3 albedo = textured ? texAlb * m.tint : m.tint;
    float rough = textured ? saturate(arm.g * m.roughScale) : saturate(m.roughScale);
    if ((i.flags & VF_ALBEDO_OVERRIDE) != 0u)
    {   // per-object colour from the generator (windowRect is free on non-facade surfaces)
        albedo = textured ? texAlb * i.windowRect.rgb : i.windowRect.rgb;
        if (i.windowRect.a > 0.0) rough = saturate(i.windowRect.a * (metalScan ? lerp(0.65, 1.35, arm.g) : 1.0));
    }
    float metal = (metalScan || m.metalness < 0.0) ? arm.b : m.metalness;
    float texAO = textured ? arm.r : 1.0;

    // Transparent surfaces (pass 6): premultiplied radiance and coverage.
    if (m.kind == KIND_TRANSPARENT || (m.kind == KIND_GLASS && (i.flags & VF_REAL_INTERIOR) != 0u))
    {
#ifndef SW_TRANSPARENT_ONLY
        // The opaque list never holds these (scene_build.cpp), so their shading lives in scene.transparent.ps alone: it
        // brings four more copies of ShadeLit, which every compiler of this shader paid for. Magenta: a broken split.
        return float4(1.0, 0.0, 1.0, 1.0);
#else
        float4 tc = ShadeTransparent(pin, V, sunShadow, albedo, rough);
        if (DebugScene()) return float4(max(tc.rgb, 0.0), saturate(tc.a));
        // The surface's radiance is attenuated; the fog in front of it is added in proportion to its coverage.
        float trans;
        float3 inscatter;
        FogSplit(i.wpos, trans, inscatter);
        return float4(max(tc.rgb * trans + inscatter * tc.a, 0.0), saturate(tc.a));
#endif
    }

#ifdef SW_TRANSPARENT_ONLY
    // The transparent index buffer holds only the materials handled above (scene_build.cpp: MAT_GLASSWARE, and
    // MAT_GLASS with VF_REAL_INTERIOR). Anything else here is a split that no longer matches this branch: draw it
    // opaque magenta, so it is seen at once instead of vanishing (claude-2, 2026-12-21).
    return float4(1.0, 0.0, 1.0, 1.0);
#else
    // HDR alpha: the mirrored-puddle tag (ppr_shared.h). Neutral 1 unless PPR is on outside the debug views.
    bool pprOn = g.ppr.pprGrid.w != 0u && !DebugScene();
    float tag = PPR_TAG_NEUTRAL;
    float3 rad;
    if (m.kind == KIND_GLASS)
    {
        rad = ShadeGlass(pin, V, sunShadow);
        if (DebugScene() && !DebugKeepEmissive())   // interior-mapped panes count as emission in the debug views
            rad = g.debugView == DEBUG_ALBEDO ? m.tint : 0.0;
    }
    else
    {
        if (i.material == MAT_FRAME)
            ShadeFrame(pin, texAlb, arm.gb, albedo, rough, metal);
        if (i.material == MAT_PVC_FRAME)
            ShadePvc(pin, albedo, rough);
        float2 barkRelief = 0.0;
        if (i.material == MAT_BARK)
            ShadeBark(pin, albedo, rough, texAO, N, V, barkRelief);
        if (i.material == MAT_STATUE)
            ShadeStatue(pin, texAlb, albedo, rough, metal, N);
        ClothOptics cloth = NoCloth();
        if (i.material == MAT_CLOTH)
            cloth = ShadeCloth(pin, albedo, rough, N);
        if (i.material >= MAT_PLASTER && i.material <= MAT_BULB)
            ShadeInteriorMaterial(pin, albedo, rough, metal, N);
        if ((i.material == MAT_PAINTED_METAL && !metalScan) || i.material == MAT_SNOW)
            ShadeStreetMaterial(pin, albedo, rough, metal, N);

        if (i.material == MAT_PANEL || i.material == MAT_CONCRETE)
        {
            if (panelScan)
                WeatherFacade(pin, albedo, rough, N);
            else
                WeatherGenericConcrete(pin, albedo, rough);
        }

        if (i.material == MAT_TREAD)
            TreadWear(pin, treadH, texAlb, albedo, rough, metal, N);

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
        s.specAA = specAA;
        s.slot = InPanelJoint(pin);
        MaterialSpecular(pin, s, V);   // f0, glaze, sheen, metal edge (weathering.hlsli)
        if (i.material == MAT_CLOTH)
        {
            s.sheen = cloth.sheen;
            s.sheenRough = cloth.sheenRough;
            s.f0 = cloth.sheen > 0.0 ? 0.0 : 0.04;   // polythene, rubber, paint and paper keep a plain dielectric base
        }
        float snow = 0.0;
        if (!s.indoor)
        {
            snow = i.material == MAT_BARK ? BarkSnow(pin, s, barkRelief) : ApplySnow(pin, s);
            if (i.material == MAT_SNOW && (int)round(i.extra.y) == SNOW_KIND_CAR)
            {
                snow = 1.0;
                s.glint = 0.4;
            }
            SnowGlints(pin, s);
            ApplyWetness(pin, s, snow, 1.0 - texAO);
            if (i.material == MAT_CLOTH)
                s.coat *= cloth.film;   // cotton and pile drink the rain film
        }
        // Mirrored puddles: the active disc's water is still while PPR is on (weathering.hlsli).
        bool receiver = pprOn && PprReceiver(pin);
        if (receiver)
            StillWater(s);
        if (i.material == MAT_ASPHALT || i.material == MAT_DIRT)
            s.N = dot(s.N, V) < 0.0 ? normalize(s.N + Ng * 0.5) : s.N; // no back-facing bumps
        if (g.debugView == DEBUG_ALBEDO)
            return float4(s.albedo, 1.0);

        if (i.material == MAT_CLOTH && !s.indoor)
            ClothThrough(pin, s, cloth);
        rad = ShadeLit(s, i.wpos, Ng, V, sunShadow, i.pos.xy);
        if (s.indoor && DebugKeepIndirect() && g.debugView != DEBUG_SPECULAR)
            rad += BakeIndoorAmbient(s.bake, s.albedo * (1.0 - s.metal), IndoorAmbient(s, pin, V));

        if (m.kind == KIND_EMISSIVE && DebugKeepEmissive())
        {
            float3 emit = EmitterRadiance(i.wpos, m.emissive, Ng, V, i.material == MAT_BULB);
            rad += emit;
            if (pprOn && any(emit > 0.0))   // a lit bulb or lens is never a reflection source
                tag = PPR_TAG_EMITTER;
        }
        if (receiver)
        {   // weight = the share of the still-water sky in the fogged pixel (the resolve swaps it for the reflection)
            float fogTrans;
            float3 fogScatter;
            FogSplit(i.wpos, fogTrans, fogScatter);
            tag = PprEncodeReceiver(PprWaterWeight(s, V, Ng, fogTrans));
        }
    }

    if (!DebugScene())   // the scene's own debug views show the surface terms without fog
        rad = ApplyFog(rad, i.wpos);
    return float4(max(rad, 0.0), tag);
#endif
}

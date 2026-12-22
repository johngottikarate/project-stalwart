// CPU checks for the point-light reflection contract and the specular half of mirrored puddles (HDR alpha tags, the
// receiver disc, the factored coat sky). The numeric cases use the shared light and PPR helpers. Source checks tie the reference arithmetic to the HLSL
// composition and callers, without a device, shader dispatch or game launch.
#include "geometry/facade_life.h"
#include "geometry/scenery.h"
#include "shared/cloth_shared.h"
#include "shared/roof_shared.h"
#include "shared/shader_shared.h"
#include "shared/light_desc.h"
#include "shared/ppr_shared.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;

int checks = 0;
int failures = 0;

void Check(bool ok, std::string_view name)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %.*s\n", static_cast<int>(name.size()), name.data());
    }
}

void Near(float actual, float expected, std::string_view name)
{
    const bool ok = std::fabs(actual - expected) <= 1e-5f * std::max(std::fabs(expected), 1e-4f);
    Check(ok, name);
    if (!ok) std::printf("      got %.9g, expected %.9g\n", actual, expected);
}

// Model one color channel at the BRDF composition boundary. The inputs are
// already-evaluated lobes, so the cases isolate transmission from lobe shape.
float Reflected(float base, float coat, float irradiance, float seen, float emitter, float fresnel)
{
    const float raw = sw::kLightPi * (base + coat) * (irradiance * seen);
    return emitter > 0.0f ? std::min(raw, emitter * std::max(fresnel, 0.02f)) : raw;
}

void CheckRadiance()
{
    sw::PointLight lamp{};
    lamp.intensity = 8.0f;
    lamp.range = 12.0f;
    lamp.radius = 0.16f;
    constexpr float shade = 0.6f, level = 0.8f, fresnel = 0.08f, diffuse = 0.4f;
    const float fullIrradiance = lamp.intensity * shade * level * sw::LightFalloff(lamp, 4.0f);
    const float fullEmitter = sw::LightEmitterRadiance(lamp) * shade * level;
    const float legacyEmitter = lamp.intensity * shade * level / (sw::kLightPi * 0.18f * 0.18f);
    const struct { const char* name; float base, coat; } lobes[] = {
        {"GGX base", 0.24f, 0.0f}, {"water or glaze coat", 0.0f, 0.18f},
        {"cloth sheen", 0.12f, 0.0f}, {"base plus coat", 0.24f, 0.18f}
    };
    for (const float transmit : {0.0f, 1.0f, 0.02f, 0.014f})
    {
        lamp.emitterTransmit = transmit;
        const float expected = transmit > 0.0f ? transmit : 1.0f;
        const float seen = sw::LightSeenTransmit(lamp);
        const float emitter = sw::LightEmitterRadiance(lamp) * shade * level;
        const float irradiance = lamp.intensity * shade * level * sw::LightFalloff(lamp, 4.0f);
        Near(seen, expected, "unset, bare or shaded emitter share");
        Near(emitter, fullEmitter * expected, "visible emitter and reflection cap scale together");
        Near(diffuse * irradiance, diffuse * fullIrradiance, "diffuse retains full irradiance");
        for (const auto& lobe : lobes)
        {
            const float bare = Reflected(lobe.base, lobe.coat, fullIrradiance, 1.0f, 0.0f, fresnel);
            Check(bare > 0.0f && bare < fullEmitter * fresnel, "fixture exercises the uncapped lobe");
            Near(Reflected(lobe.base, lobe.coat, irradiance, seen, emitter, fresnel), bare * expected, lobe.name);
        }
        Near(Reflected(16.0f, 4.0f, irradiance, seen, emitter, fresnel), fullEmitter * fresnel * expected,
             "bright reflection stays bounded by the seen emitter times Fresnel");
        sw::PointLight legacy = lamp;
        legacy.radius = 0.0f;
        const float legacyRadius = sw::LightSourceRadius(legacy, 0.18f);
        Near(legacy.intensity * sw::LightSeenTransmit(legacy) * shade * level / (sw::kLightPi * legacyRadius * legacyRadius),
             legacyEmitter * expected, "fallback radius keeps transmission in the cap");
    }
}

// Strip comments and whitespace so formatting or a comment containing the old
// expression can't decide whether the production shader passes these checks.
std::string Compact(std::string_view text)
{
    std::string result;
    for (size_t i = 0; i < text.size();)
    {
        if (text.substr(i, 2) == "//")
        {
            i = text.find('\n', i);
            if (i == text.npos) break;
        }
        else if (text.substr(i, 2) == "/*")
        {
            i = text.find("*/", i + 2);
            if (i == text.npos) break;
            i += 2;
        }
        else
        {
            if (!std::isspace(static_cast<unsigned char>(text[i]))) result += text[i];
            ++i;
        }
    }
    return result;
}

std::string_view Function(std::string_view shader, std::string_view signature)
{
    const auto signatureAt = shader.find(signature);
    if (signatureAt == shader.npos) return {};
    const auto open = shader.find('{', signatureAt);
    if (open == shader.npos) return {};
    int depth = 1;
    for (size_t i = open + 1; i < shader.size(); ++i)
    {
        if (shader[i] == '{') ++depth;
        if (shader[i] == '}' && --depth == 0) return shader.substr(open + 1, i - open - 1);
    }
    return {};
}

constexpr std::string_view kLobeScale = "specRad=PI*(spec+coatSpec)*(E*seen);";
constexpr std::string_view kCapScale = "L.intensity*level*shade*LightSeenTransmit(L)";
constexpr std::string_view kPointCall =
    "LightBRDF(s,V,toL,E,LightSourceRadius(L,LIGHT_SOURCE_RADIUS),LightEmitCap(L,level,shade),LightSeenTransmit(L))";

bool Contains(std::string_view text, std::string_view fragment)
{
    return text.find(fragment) != text.npos;
}

void CheckShader(const std::string& shader)
{
    const auto brdf = Function(shader, "float3LightBRDF(");
    Check(Contains(brdf, kLobeScale), "LightBRDF scales all reflection lobes before the cap");
    Check(Contains(brdf, "specRad=min(specRad,emit*max(max(Fb,Fc),0.02));"), "LightBRDF caps the reflection using Fresnel");
    Check(Contains(brdf, "returndiff*E*DebugDiffuseScale()+specRad;"), "LightBRDF combines reflection and unscaled diffuse");
    Check(Contains(Function(shader, "float3LightEmitCap("), kCapScale), "emitter cap uses LightSeenTransmit");
    constexpr std::string_view fullIrradiance = "float3E=L.color*(L.intensity*level*fall*shade);";
    const auto point = Function(shader, "float3PointLightRadiance(");
    const auto direct = Function(shader, "float3ShadeLit(");
    Check(Contains(point, kPointCall), "point reflection path passes LightSeenTransmit");
    Check(Contains(direct, kPointCall), "direct surface path passes LightSeenTransmit");
    Check(Contains(direct, "floatfall=LightFalloff(L,d2)*LampAboveHorizon(thin?abs(height):height,L.radius);if(fall<=0.0)continue;"),
          "a lamp behind the face is skipped; cloth is lit from either side");
    Check(Contains(Function(shader, "floatLampAboveHorizon("), "returnsaturate(0.5+0.5*height/max(radius,LAMP_MIN_RADIUS));"),
          "lighting.hlsli LampAboveHorizon is the function tested here");
    const auto Above = [](float height, float radius) { return std::clamp(0.5f + 0.5f * height / std::max(radius, 0.02f), 0.0f, 1.0f); };
    Near(Above(2.0f, 0.1f), 1.0f, "a lamp in front of a face lights it fully");
    Near(Above(0.0f, 0.1f), 0.5f, "a lamp cut by the horizon lights it by half");
    Near(Above(-0.1f, 0.1f), 0.0f, "a lamp just behind the face does not light it");
    Near(Above(-0.03f, 0.0f), 0.0f, "the stair lamp 3 cm behind a window bar's side does not light it");
    Near(Above(-3.0f, 0.1f), 0.0f, "a lamp far behind the face does not light it, whatever the normal map says");
    Check(Contains(point, fullIrradiance) && Contains(direct, fullIrradiance),
          "both paths pass irradiance before emitter transmission");
    Check(Contains(Function(shader, "float3MirrorLights("), "PointLightRadiance(s,L,wpos,V)"), "mirrors use the point reflection path");
}

std::string ReadShader(const char* executable, const char* name = "lighting.hlsli")
{
    // Tests can be run from the build folder or by absolute executable path.
    for (auto root : {fs::current_path(), fs::absolute(executable).parent_path()})
    {
        for (;; root = root.parent_path())
        {
            std::ifstream input(root / "shaders" / name, std::ios::binary);
            if (input) return {std::istreambuf_iterator<char>(input), {}};
            if (root == root.parent_path()) break;
        }
    }
    return {};
}

fs::path FindSceneConfig(const char* executable)
{
    for (auto root : {fs::current_path(), fs::absolute(executable).parent_path()})
        for (;; root = root.parent_path())
        {
            if (fs::is_regular_file(root / "data" / "scene.cfg")) return root / "data" / "scene.cfg";
            if (root == root.parent_path()) break;
        }
    return "data/scene.cfg";
}

// ---- mirrored puddles (docs/design/puddles-ppr.md): HDR alpha tags, the receiver disc, the factored coat sky ----------
// Scalar C++ copies of the HLSL helpers the coat sky uses (lighting.hlsli), for the old-versus-factored comparison.
float Sat(float x) { return std::min(std::max(x, 0.0f), 1.0f); }
float SmoothStep(float a, float b, float x)
{
    const float t = Sat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
float SpecAlpha(float rough, float specAA)
{
    const float a = std::max(rough * rough, 0.002f);
    return std::sqrt(std::min(a * a + specAA, 1.0f));
}
float EnvBRDFApprox(float f0, float rough, float NoV)
{
    const float r[4] = {rough * -1.0f + 1.0f, rough * -0.0275f + 0.0425f, rough * -0.572f + 1.04f, rough * 0.022f - 0.04f};
    const float a004 = std::min(r[0] * r[0], std::exp2(-9.28f * NoV)) * r[0] + r[1];
    const float ax = a004 * -1.04f + r[2], ay = a004 * 1.04f + r[3];
    return f0 * ax + ay;
}
float SpecOcclusion(float NoV, float ao, float rough)
{
    return Sat(std::pow(NoV + ao, std::exp2(-16.0f * rough - 1.0f)) - 1.0f + ao);
}
struct Vec { float x, y, z; };
float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec Reflect(Vec i, Vec n) { const float d = 2.0f * Dot(i, n); return {i.x - d * n.x, i.y - d * n.y, i.z - d * n.z}; }
Vec Norm(Vec v) { const float l = std::sqrt(Dot(v, v)); return {v.x / l, v.y / l, v.z / l}; }
constexpr float kUrban = 0.35f;   // any value: both forms take the same constant
float SkyStub(Vec r, float mip) { return 0.3f + 0.5f * r.y + 0.07f * r.x - 0.02f * mip; }   // stands in for SkyRadiance

// The inline coat term AmbientLight had before the factoring (one channel).
float OldCoatSky(Vec N, float f0, float rough, float coat, float specAA, float occl, Vec V, Vec Ng, float levels)
{
    const float NoVc = std::max(Dot(N, V), 1e-4f);
    const float roughC = std::sqrt(SpecAlpha(rough, specAA));
    const Vec Rc = Reflect({-V.x, -V.y, -V.z}, N);
    const float hc = Sat(1.0f + 1.2f * Dot(Rc, Ng));
    const float uc = kUrban + (1.0f - kUrban) * SmoothStep(-0.05f, 0.45f, Rc.y);
    const float Ec = EnvBRDFApprox(f0, roughC, NoVc) * coat;
    const float envC = SkyStub(Rc, std::sqrt(Sat(roughC)) * std::max(levels - 4.0f, 0.0f));
    return envC * Ec * (hc * hc * uc * SpecOcclusion(NoVc, occl, roughC));
}
struct CoatSky { float env, E, k; };
CoatSky CoatSkyReflection(Vec N, float f0, float rough, float coat, float specAA, float occl, Vec V, Vec Ng, float levels)
{
    CoatSky o;
    const float NoVc = std::max(Dot(N, V), 1e-4f);
    const float roughC = std::sqrt(SpecAlpha(rough, specAA));
    const Vec Rc = Reflect({-V.x, -V.y, -V.z}, N);
    const float hc = Sat(1.0f + 1.2f * Dot(Rc, Ng));
    const float uc = kUrban + (1.0f - kUrban) * SmoothStep(-0.05f, 0.45f, Rc.y);
    o.E = EnvBRDFApprox(f0, roughC, NoVc) * coat;
    o.env = SkyStub(Rc, std::sqrt(Sat(roughC)) * std::max(levels - 4.0f, 0.0f));
    o.k = hc * hc * uc * SpecOcclusion(NoVc, occl, roughC);
    return o;
}

// FP16 storage of an HDR alpha value (round to nearest even at 11 significant bits; the tags lie in [-1, 3]).
float Half(float x)
{
    if (x == 0.0f) return 0.0f;
    int e;
    const float m = std::frexp(x, &e);                 // x = m * 2^e, 0.5 <= |m| < 1
    const float q = std::nearbyint(m * 2048.0f) / 2048.0f;
    return std::ldexp(q, e);
}

// What the opaque pass writes into HDR alpha (scene.hlsl), with the receiver decision of weathering.hlsli.
float Tag(bool pprOn, bool emitter, bool water, Vec p, const float disc[4], float tol, float weight)
{
    if (!pprOn) return PPR_TAG_NEUTRAL;
    if (emitter) return PPR_TAG_EMITTER;
    if (water && sw::PprOnDisc(p.x, p.y, p.z, disc[0], disc[1], disc[2], disc[3], tol)) return sw::PprEncodeReceiver(weight);
    return PPR_TAG_NEUTRAL;
}

float ShaderConstant(const std::string& compact, const char* name)
{
    const std::string key = std::string("staticconstfloat") + name + "=";
    const auto at = compact.find(key);
    return at == compact.npos ? -1.0f : std::strtof(compact.c_str() + at + key.size(), nullptr);
}

void CheckPpr(const std::string& lighting, const std::string& weathering, const std::string& scene)
{
    // 1. The factored coat sky equals the old inline term on a sweep of views, normals, roughness and coverage.
    int sweep = 0;
    float worst = 0.0f;
    for (float vy : {0.02f, 0.1f, 0.35f, 0.7f, 1.0f})
        for (float vx : {-0.8f, 0.0f, 0.5f})
            for (float tilt : {0.0f, 0.03f, -0.2f})
                for (float rough : {0.02f, 0.09f, 0.22f})
                    for (float coat : {0.0f, 0.4f, 1.0f})
                        for (float specAA : {0.0f, 0.01f})
                        {
                            const Vec V = Norm({vx, vy, 0.3f}), N = Norm({tilt, 1.0f, -tilt}), Ng{0, 1, 0};
                            const float old = OldCoatSky(N, 0.02f, rough, coat, specAA, 0.8f, V, Ng, 9.0f);
                            const CoatSky c = CoatSkyReflection(N, 0.02f, rough, coat, specAA, 0.8f, V, Ng, 9.0f);
                            worst = std::max(worst, std::fabs(c.env * c.E * c.k - old));
                            ++sweep;
                        }
    Check(worst == 0.0f, "factored CoatSkyReflection equals the old inline coat sky (bit-exact)");
    std::printf("spectest: coat sky sweep %d cases, max difference %g\n", sweep, worst);
    // The HLSL holds the same expressions, and AmbientLight uses them in the old order.
    const auto fn = Function(lighting, "CoatSkyCoatSkyReflection(");
    for (const char* e : {"floatNoVc=max(dot(coatN,V),1e-4);", "floatroughC=sqrt(SpecAlpha(coatRough,specAA));",
                          "float3Rc=reflect(-V,coatN);", "floathc=saturate(1.0+1.2*dot(Rc,Ngeo));",
                          "floatuc=lerp(URBAN_HORIZON_OCCL,1.0,smoothstep(-0.05,0.45,Rc.y));",
                          "o.E=EnvBRDFApprox(coatF0.xxx,roughC,NoVc)*coat;",
                          "o.env=SkyRadiance(Rc,sqrt(saturate(roughC))*max(levels-4.0,0.0));",
                          "o.k=hc*hc*uc*SpecularOcclusion(NoVc,occl,roughC);"})
        Check(Contains(fn, e), std::string("CoatSkyReflection: ") + e);
    const auto amb = Function(lighting, "float3AmbientLight(");
    Check(Contains(amb, "CoatSkyc=CoatSkyReflection(s.coatN,s.coatF0,s.coatRough,s.coat,s.specAA,s.occl,V,Ngeo,levels);") &&
          Contains(amb, "spec=spec*through+c.env*c.E*c.k;") && Contains(amb, "floatthrough=1.0-c.E.x;"),
          "AmbientLight adds the factored coat sky as before");
    // The receiver weight is that same term (from the same surface and Ngeo) times the fog transmittance, and the
    // resolve's StillWaterSky is the same function at the still-water inputs.
    Check(Contains(Function(weathering, "floatPprWaterWeight("),
                   "CoatSkyc=CoatSkyReflection(s.coatN,s.coatF0,s.coatRough,s.coat,s.specAA,s.occl,V,Ngeo,SkyMipCount());returnc.E.x*c.k*fogTrans;"),
          "PprWaterWeight is AmbientLight's coat term times fog transmittance");
    Check(Contains(Function(weathering, "float3StillWaterSky("),
                   "CoatSkyReflection(STILL_WATER_N,STILL_WATER_F0,WATER_ROUGH,1.0,0.0,1.0,V,STILL_WATER_N,SkyMipCount()).env"),
          "StillWaterSky evaluates the still-water coat");
    Check(Contains(Function(weathering, "voidStillWater("), "s.coatN=STILL_WATER_N;s.specAA=0.0;"),
          "receivers use the horizontal normal and no normal-variance widening");
    Check(Contains(weathering, "staticconstfloat3STILL_WATER_N=float3(0,1,0);"), "still-water normal is (0, 1, 0)");
    // Still water on a receiver: the weight seen through the full pipeline equals E * k of the still coat.
    {
        const Vec up{0, 1, 0};
        for (float vy : {0.05f, 0.3f, 0.9f})
        {
            const Vec V = Norm({0.4f, vy, -0.2f});
            const CoatSky c = CoatSkyReflection(up, 0.02f, 0.02f, 1.0f, 0.0f, 1.0f, V, up, 9.0f);
            const float w = c.E * c.k;
            Check(w > 0.0f && w < 1.0f, "still-water weight lies in (0, 1)");
            const float decoded = sw::PprReceiverWeight(Half(sw::PprEncodeReceiver(w)));
            Check(std::fabs(decoded - w) <= 1.0f / 1024.0f, "receiver weight survives FP16 to 2^-10");
        }
    }

    // 2. Tags: every weight the receiver can produce round-trips through FP16 HDR alpha.
    int badTag = 0;
    for (int i = 0; i <= 4096; ++i)
    {
        const float w = static_cast<float>(i) / 4096.0f;
        const float a = Half(sw::PprEncodeReceiver(w));
        badTag += !sw::PprTagIsReceiver(a) || sw::PprTagIsEmitter(a) || std::fabs(sw::PprReceiverWeight(a) - w) > 1.0f / 1024.0f;
    }
    Check(badTag == 0, "receiver tags round-trip through FP16 for weights 0..1");
    Check(sw::PprTagIsReceiver(Half(sw::PprEncodeReceiver(0.0f))) && sw::PprReceiverWeight(Half(sw::PprEncodeReceiver(0.0f))) == 0.0f,
          "weight 0 still marks a receiver and decodes to 0");
    Check(sw::PprTagIsEmitter(Half(PPR_TAG_EMITTER)) && !sw::PprTagIsReceiver(Half(PPR_TAG_EMITTER)), "emitter tag");
    Check(!sw::PprTagIsEmitter(Half(PPR_TAG_NEUTRAL)) && !sw::PprTagIsReceiver(Half(PPR_TAG_NEUTRAL)) &&
          sw::PprReceiverWeight(PPR_TAG_NEUTRAL) == 0.0f, "neutral tag is neither and has weight 0");

    // 3. The receiver disc: rim and just outside, and the level tolerance the shader uses.
    const float tol = ShaderConstant(weathering, "PPR_WATER_LEVEL_TOL");
    Check(tol >= 0.0005f && tol <= 0.005f, "PPR_WATER_LEVEL_TOL within 0.5..5 mm (float precision .. dip depth)");
    const float disc[4] = {10.8f, -0.0100f, -6.6f, 1.2f};   // entrance_2_approach, streettest section 11
    int badDisc = 0;
    for (int k = 0; k < 20; ++k)   // the street disc is a 20-gon inscribed in the circle: toward each rim vertex
    {
        const float a = 6.2831853f * static_cast<float>(k) / 20.0f;
        const float cx = std::cos(a), cz = std::sin(a);
        const Vec inside{disc[0] + cx * disc[3] * 0.9999f, disc[1], disc[2] + cz * disc[3] * 0.9999f};
        const Vec outside{disc[0] + cx * (disc[3] + 0.001f), disc[1], disc[2] + cz * (disc[3] + 0.001f)};
        const float w = 0.5f;
        badDisc += Tag(true, false, true, inside, disc, tol, w) != sw::PprEncodeReceiver(w);
        badDisc += Tag(true, false, true, outside, disc, tol, w) != PPR_TAG_NEUTRAL;
        badDisc += sw::PprReceiverWeight(Tag(true, false, true, outside, disc, tol, w)) != 0.0f;
    }
    Check(badDisc == 0, "receiver inside the rim, neutral (weight 0) 1 mm outside it");
    const Vec c{disc[0], disc[1], disc[2]};
    Check(Tag(true, false, true, {c.x, c.y + 0.9f * tol, c.z}, disc, tol, 0.5f) != PPR_TAG_NEUTRAL &&
          Tag(true, false, true, {c.x, c.y - 0.9f * tol, c.z}, disc, tol, 0.5f) != PPR_TAG_NEUTRAL,
          "receiver within the level tolerance");
    Check(Tag(true, false, true, {c.x, c.y + 1.5f * tol, c.z}, disc, tol, 0.5f) == PPR_TAG_NEUTRAL &&
          Tag(true, false, true, {c.x, c.y - 0.0135f, c.z}, disc, tol, 0.5f) == PPR_TAG_NEUTRAL,
          "not a receiver above the tolerance or at the dip floor (1.35 cm below)");
    Check(Tag(true, false, false, c, disc, tol, 0.5f) == PPR_TAG_NEUTRAL, "non-water at the disc centre stays neutral");
    Check(Tag(false, true, true, c, disc, tol, 0.5f) == PPR_TAG_NEUTRAL, "PPR off: neutral everywhere");
    Check(Tag(true, false, true, c, disc, tol, 0.0f) != PPR_TAG_NEUTRAL &&
          sw::PprReceiverWeight(Tag(true, false, true, c, disc, tol, 0.0f)) == 0.0f, "coverage 0 gives weight 0");

    // 4. scene.hlsl writes the tags only while PPR is on, and the model above is what it does.
    const auto ps = Function(scene, "float4PSMain(");
    Check(Contains(ps, "boolpprOn=g.ppr.pprGrid.w!=0u&&!DebugScene();floattag=PPR_TAG_NEUTRAL;"), "tag starts neutral, PPR gate");
    Check(Contains(ps, "boolreceiver=pprOn&&PprReceiver(pin);if(receiver)StillWater(s);"), "receiver decided and made still");
    Check(Contains(ps, "if(pprOn&&any(emit>0.0))tag=PPR_TAG_EMITTER;"), "lit emitter pixels tag -1");
    Check(Contains(ps, "tag=PprEncodeReceiver(PprWaterWeight(s,V,Ng,fogTrans));"), "receiver tag carries the weight");
    Check(Contains(ps, "returnfloat4(max(rad,0.0),tag);"), "opaque output alpha is the tag");
    Check(Contains(Function(weathering, "boolPprReceiver("),
                   "if(g.ppr.pprGrid.w==0u||pin.material!=MAT_SNOW||(int)round(pin.extra.y)!=2)returnfalse;"),
          "receiver: street standing water only, PPR on");
    Check(Contains(Function(weathering, "boolPprReceiver("), "returnPprOnDisc(pin.wpos.x,pin.wpos.y,pin.wpos.z,d.x,d.y,d.z,d.w,PPR_WATER_LEVEL_TOL);"),
          "receiver: PprOnDisc against g.ppr.planeDisc");
}

// ---- the rain film's place in the coat (weathering.hlsli ApplyWetness) --------------------------------------------
// The film's roughness, f0 and normal are mixed in by its share of the resulting coat. Mixed by coverage instead, a
// 6.75 % film on a door came out at roughness 0.061 instead of 0.22 and mirrored the lamp as a ruled disc.
float FilmShare(float coat, float film)
{
    const float added = film * (1.0f - coat);
    return added / std::max(coat + added, 1e-4f);
}

void CheckFilm(const std::string& weathering)
{
    const auto Mix = [](float a, float b, float t) { return a + (b - a) * t; };
    constexpr float kBareRough = 0.05f, kDamp = 0.22f, kGlazeRough = 0.03f;   // DefaultSurface, WET_FILM_ROUGH_DAMP
    for (float film : {0.01f, 0.05f, 0.0675f, 0.5f, 1.0f})
        Near(Mix(kBareRough, kDamp, FilmShare(0.0f, film)), kDamp, "bare surface: a thin film has the film's own roughness");
    for (float film : {0.05f, 0.5f, 1.0f})
        Near(Mix(kGlazeRough, kDamp, FilmShare(1.0f, film)), kGlazeRough, "full glaze keeps its own roughness");
    Near(FilmShare(0.0f, 0.0f), 0.0f, "no film, no share");
    Near(FilmShare(0.5f, 1.0f), 0.5f, "half glazed under a full film: half the coat is film");
    float last = -1.0f;
    bool rising = true;
    for (int i = 0; i <= 20; ++i)
    {
        const float s = FilmShare(0.3f, i / 20.0f);
        rising &= s > last && s >= 0.0f && s <= 1.0f;
        last = s;
    }
    Check(rising, "the share rises with the film and stays in 0..1");

    // Rain by facing: walls and up-facing faces unchanged, undersides dry, no step between them.
    const auto Reach = [](float ngY) {
        const float t = std::clamp((-ngY - 0.1f) / 0.5f, 0.0f, 1.0f);
        return 1.0f - t * t * (3.0f - 2.0f * t);
    };
    Near(Reach(0.0f), 1.0f, "a vertical wall keeps its rain film");
    Near(Reach(1.0f), 1.0f, "level ground keeps its rain film");
    Near(Reach(-1.0f), 0.0f, "a face turned down gets no rain film");
    float step = 0.0f;
    for (int i = 0; i < 100; ++i) step = std::max(step, std::fabs(Reach(-0.01f * i) - Reach(-0.01f * (i + 1))));
    Check(step < 0.04f, "the rain fades over the slopes between");
    Check(Contains(Function(weathering, "floatRainReach("), "return1.0-smoothstep(0.1,0.6,-ngY);"),
          "weathering.hlsli RainReach is the function tested here");
    Check(Contains(Function(weathering, "voidApplyWetness("), "*(1.0-snow)*RainReach(pin.Ng.y);"),
          "ApplyWetness takes the rain by the geometric normal");

    Check(Contains(Function(weathering, "floatFilmShare("), "floatadded=film*(1.0-coat);returnadded/max(coat+added,1e-4);"),
          "weathering.hlsli FilmShare is the function tested here");
    const auto wet = Function(weathering, "voidApplyWetness(");
    Check(Contains(wet, "floatshare=FilmShare(s.coat,film);s.coatRough=lerp(s.coatRough,filmRough,share);"
                        "s.coatF0=lerp(s.coatF0,0.02,share);s.coatN=normalize(lerp(s.coat>0.0?s.coatN:filmN,filmN,share));"
                        "s.coat=max(s.coat,film);"),
          "ApplyWetness mixes the film's roughness, f0 and normal by its share, before the coverage grows");
    Check(Contains(wet, "s.coatRough=lerp(s.coatRough,WET_FILM_ROUGH_FULL,edge*share);"), "a puddle's edge smooths only the film");
}

// ---- the scene shader stays small enough to compile (2026-12-21) ---------------------------------------------------
// WARP (hosted CI) turns the scene shader into processor code at its first use. At 315 KB it no longer finished within
// 300 s; at 246 KB it takes about as long as before. What made it grow were further inlined copies of ShadeLit.
constexpr uintmax_t kSceneShaderMaxBytes = 275000;
bool ShaderFits(uintmax_t bytes) { return bytes > 0 && bytes <= kSceneShaderMaxBytes; }

void CheckSceneShaderSize(const char* executable, std::string_view scene)
{
    size_t lit = 0;
    for (size_t at = scene.find("ShadeLit("); at != std::string_view::npos; at = scene.find("ShadeLit(", at + 1)) ++lit;
    Check(lit == 1, "scene.hlsl lights an opaque pixel with one ShadeLit");
    // Six inlined copies of the glints, and one early exit more in the snow, took WARP from 98 s to over 300 s for the same
    // size of shader (docs/agent-reports/engine.md, 2026-12-22): one call, in scene.hlsl, after all snow is laid.
    size_t glints = 0;
    for (const char* name : {"scene.hlsl", "snow.hlsli", "bark.hlsli", "street_mat.hlsli", "weathering.hlsli"})
    {
        const std::string text = Compact(ReadShader(executable, name));
        for (size_t at = text.find("SnowGlints("); at != std::string::npos; at = text.find("SnowGlints(", at + 1)) ++glints;
    }
    Check(glints == 2, "the snow's glints are defined once and worked out once per pixel");
    Check(scene.find("#ifndefSW_TRANSPARENT_ONLYreturnfloat4(1.0,0.0,1.0,1.0);#elsefloat4tc=ShadeTransparent(") !=
              std::string_view::npos, "see-through shading is compiled into scene.transparent.ps alone");
    std::error_code ec;
    const uintmax_t bytes = fs::file_size(fs::absolute(executable).parent_path() / "shaders" / "scene.ps.cso", ec);
    if (ec) { std::puts("spectest: scene.ps.cso not beside the test, size not checked"); return; }
    std::printf("spectest: scene.ps.cso %ju bytes (limit %ju)\n", bytes, kSceneShaderMaxBytes);
    Check(ShaderFits(bytes), "scene.ps.cso is small enough for the software renderer");
    Check(!ShaderFits(315356), "mutation: the size that stopped CI is refused");
}
} // namespace

// ---- cloth (src/shared/cloth_shared.h) -----------------------------------------------------------------------------
// Each rule is a function of the thing it judges, so the same rule can be shown a planted mistake and must refuse it.
using sw::ClothDye;
using sw::float3;
struct Hung { float seed, width; };   // a garment on a line; width 0: the shader is not told it

using DyeFn = ClothDye (*)(float, float);
using KindFn = sw::uint (*)(float, sw::uint, float, float);

bool RuleAlbedo(const std::vector<Hung>& all, DyeFn dye)
{
    for (const Hung& c : all)
    {
        const ClothDye d = dye(c.seed, c.width);
        for (const float3& a : {d.ground, d.ink})
            if (std::min({a.x, a.y, a.z}) < CLOTH_Y_MIN || std::max({a.x, a.y, a.z}) > CLOTH_Y_MAX) return false;
        if (d.white && sw::ClLuma(d.ground) < CLOTH_WHITE_Y_MIN) return false;
    }
    return true;
}
bool LooksWhite(const float3& a)   // judged from the colour, not from the flag
{
    const float hi = std::max({a.x, a.y, a.z}), lo = std::min({a.x, a.y, a.z});
    return sw::ClLuma(a) >= CLOTH_WHITE_Y_MIN && lo > 0.62f * hi;
}
float WhiteShare(const std::vector<Hung>& all, DyeFn dye)
{
    size_t n = 0;
    for (const Hung& c : all) n += LooksWhite(dye(c.seed, c.width).ground) ? 1u : 0u;
    return all.empty() ? 0.0f : static_cast<float>(n) / static_cast<float>(all.size());
}
bool RuleNeighbours(const std::vector<Hung>& all, DyeFn dye)
{
    for (size_t i = 0; i + 1 < all.size(); ++i)
    {
        const float3 a = dye(all[i].seed, all[i].width).ground, b = dye(all[i + 1].seed, all[i + 1].width).ground;
        if (all[i].seed != all[i + 1].seed && std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 1e-6f) return false;
    }
    return true;
}
bool RuleRanges(KindFn kind)
{
    for (int i = 0; i < 1000; ++i)
    {
        const float s = (static_cast<float>(i) + 0.5f) / 1000.0f;
        const sw::uint want = s < 0.85f ? CLOTH_LAUNDRY : s < 0.92f ? CLOTH_ROPE : CLOTH_RUG;
        if (kind(s, VF_NO_SNOW, 9.0f, 0.0f) != want || kind(s, VF_NO_SNOW | VF_LOGGIA, 9.0f, -1.0f) != want) return false;
        for (sw::uint k = 0; k < CLOTH_KINDS; ++k)   // the explicit seed wins whatever the surface looks like
            if (kind(sw::ClothSeed(k, s), VF_VEHICLE, 0.1f, 1.0f) != k || kind(sw::ClothSeed(k, s), VF_NO_SNOW, 20.0f, 0.0f) != k) return false;
    }
    return kind(sw::ClothSeed(CLOTH_FLOWER, 1.0f), 0u, 0.0f, 0.0f) == CLOTH_FLOWER;
}
// A pattern seen from far away must equal its own average seen close: otherwise it shimmers or changes colour.
using WeaveFn = float3 (*)(ClothDye, float, float, float, float, float);
bool RuleFilter(const std::vector<Hung>& all, WeaveFn weave)
{
    for (size_t i = 0; i < all.size(); i += 7)
    {
        const ClothDye d = sw::ClothDyeOf(all[i].seed, 0.0f);
        if (d.weave == WEAVE_PLAIN || d.weave == WEAVE_BANDS) continue;
        double near = 0;
        constexpr int n = 160;
        const float span = 8.0f * d.period;
        for (int a = 0; a < n; ++a)
            for (int b = 0; b < n; ++b)
                near += sw::ClLuma(weave(d, span * (static_cast<float>(a) + 0.5f) / n, 0.2f + span * (static_cast<float>(b) + 0.5f) / n, 1e-4f, 1e-4f, 0.0f));
        near /= n * n;
        for (float u : {0.103f, 0.107f, 0.119f})
            if (std::fabs(sw::ClLuma(weave(d, u, 0.311f, 0.2f, 0.2f, 0.0f)) - near) > 0.025 * near + 0.002) return false;
    }
    return true;
}

// 4x MSAA does not smooth an edge drawn inside a triangle, so no edge of a pattern may be sharper than the pixel: a
// quarter-pixel move changes a stripe, a check or a rug's border by well under half its contrast. fpShown is the
// footprint the pattern is told; the real pixel is fp.
bool RuleSoftEdges(const std::vector<Hung>& all, float fpShown = 0.0f)
{
    float worst = 0.0f;
    for (float fp : {0.0015f, 0.006f, 0.025f, 0.08f})
    {
        const float f = fpShown > 0.0f ? fpShown : fp, step = 0.25f * fp;
        auto see = [&](auto colour, float contrast) {
            for (float line : {0.021f, 0.093f, 0.402f})
                for (int i = 0; i < 1200; ++i)
                {
                    const float t = 0.02f + 0.001f * static_cast<float>(i);
                    worst = std::max(worst, std::fabs(sw::ClLuma(colour(t + step, line)) - sw::ClLuma(colour(t, line))) / contrast);
                    worst = std::max(worst, std::fabs(sw::ClLuma(colour(line, t + step)) - sw::ClLuma(colour(line, t))) / contrast);
                }
        };
        for (float seed : {0.93f, 0.97f})
            for (float size : {0.0f, 1.9f})   // the running field, and the rug with its border
                see([&](float u, float v) { return sw::ClothRug(seed, u, v, size, 0.7f * size, f); }, 0.40f);
        for (size_t i = 0; i < all.size(); i += 401)
        {
            const ClothDye d = sw::ClothDyeOf(all[i].seed, 0.0f);
            const float contrast = std::max(std::fabs(sw::ClLuma(d.ground) - sw::ClLuma(d.ink)), 0.25f * sw::ClLuma(d.ground));
            see([&](float u, float v) { return sw::ClothWeave(d, u, v, f, f, 1.0f); }, contrast);
        }
    }
    if (fpShown <= 0.0f) std::printf("spectest cloth: sharpest pattern edge, %.2f of its contrast per quarter pixel\n", worst);
    return worst < 0.45f;
}

// How the washing hangs (src/geometry/hung_cloth.cpp), judged on the emitted pieces alone.
using Lines = std::vector<sw::geo::LaundryLine>;
bool IsWashing(const sw::geo::LaundryCloth& c) { return c.pegs > 0 || c.lineRow > 0; }   // rugs have neither
// Cloth does not stretch: along every row, folds and all, it is as long as it is wide.
bool RuleKeepsWidth(const Lines& lines, float spread = 1.0f)
{
    double sum = 0;
    size_t rows = 0;
    float worst = 0;
    for (const auto& l : lines)
        for (const auto& c : l.cloths)
        {
            if (!IsWashing(c) || c.openCells || c.cols < 4) continue;
            for (int j = 0; j <= c.rows; ++j, ++rows)
            {
                float len = 0;
                for (int i = 1; i <= c.cols; ++i)
                {
                    sw::geo::V3 d = c.rest[static_cast<size_t>(j * (c.cols + 1) + i)] - c.rest[static_cast<size_t>(j * (c.cols + 1) + i - 1)];
                    const sw::geo::V3 depth = c.side * Dot(d, c.side);
                    len += Length((d - depth) * spread + depth);
                }
                worst = std::max(worst, std::fabs(len / c.width - 1.0f));
                sum += std::fabs(len / c.width - 1.0f);
            }
        }
    return rows > 500 && sum / static_cast<double>(rows) < 0.012 && worst < 0.05f;
}
// The top edge hangs between its pegs and the hem waves in depth. flatten 0: a board.
bool RuleDrapes(const Lines& lines, float flatten = 1.0f)
{
    size_t judged = 0, good = 0;
    for (const auto& l : lines)
        for (const auto& c : l.cloths)
        {
            if (!IsWashing(c) || c.openCells || c.lineRow || c.width < 0.4f) continue;
            float hi = -1e9f, lo = 1e9f, front = -1e9f, rear = 1e9f;
            for (int i = 0; i <= c.cols; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(c.cols);
                const auto &top = c.rest[static_cast<size_t>(i)], &hem = c.rest[static_cast<size_t>(c.rows * (c.cols + 1) + i)];
                const auto &a = c.rest[static_cast<size_t>(c.rows * (c.cols + 1))], &b = c.rest.back();
                const float below = (l.points.front().y - top.y) * flatten, z = Dot(hem - Lerp(a, b, t), c.side) * flatten;
                hi = std::max(hi, -below); lo = std::min(lo, -below);
                front = std::max(front, z); rear = std::min(rear, z);
            }
            ++judged;
            good += hi - lo > 0.015f && front - rear > 0.006f;
        }
    return judged > 100 && static_cast<float>(good) > 0.95f * static_cast<float>(judged);
}
// Everything leans with the scene's one wind (roof_shared.h).
bool RuleWind(const Lines& lines, float windX = SCENE_WIND_TO_X, float windZ = SCENE_WIND_TO_Z)
{
    size_t judged = 0;
    for (const auto& l : lines)
        for (const auto& c : l.cloths)
        {
            if (!IsWashing(c) || c.openCells || c.lineRow || c.length < 0.4f) continue;
            float lean = 0;
            for (int i = 0; i <= c.cols; ++i)
                lean += Dot(c.rest[static_cast<size_t>(c.rows * (c.cols + 1) + i)] - c.rest[static_cast<size_t>(i)], c.side);
            lean /= static_cast<float>(c.cols + 1);
            const float into = windX * c.side.x + windZ * c.side.z;
            if (std::fabs(lean) < 0.03f) continue;   // the folds' own offset
            ++judged;
            if (lean * into < 0) return false;
        }
    return judged > 20;
}

void CheckClothScene(const sw::Config& cfg)
{
    using namespace sw;
    SceneGeometry scene;
    geo::MeshBuilder b(scene.mesh);
    auto sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (const auto& s : sections) blocks.push_back(geo::BuildBlock(cfg, s, blocks.empty(), b, scene));
    b.xf = geo::Xform{};
    const auto& vs = scene.mesh.vertices;
    std::vector<geo::LaundryLine> lines;
    geo::BuildFacadeLife(cfg, blocks, b, scene, &lines);
    const size_t facadeEnd = vs.size();
    b.xf = geo::Xform{};
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    geo::BuildScenery(cfg, blocks, b, scene);

    auto kindAt = [&](size_t i) { return ClothKindOf(vs[i].seed, vs[i].flags, vs[i].extra.x, vs[i].normal.y); };
    std::vector<Hung> garments;
    size_t rugs = 0, ropes = 0, wrong = 0, unpaired = 0;
    float lowest = 1e9f;
    for (const auto& line : lines)
    {
        for (uint32_t i = 0; i < line.vertexCount; ++i) wrong += kindAt(line.firstVertex + i) != CLOTH_ROPE;
        ropes += line.ownTube;
        for (const auto& c : line.cloths)
        {
            const bool rug = kindAt(c.firstVertex) == CLOTH_RUG;
            rugs += rug;
            if (!rug) garments.push_back({c.seed, 0.0f});
            const uint32_t half = c.vertexCount / 2;
            for (uint32_t i = 0; i < c.vertexCount; ++i)
            {
                lowest = std::min(lowest, vs[c.firstVertex + i].pos.y);
                wrong += kindAt(c.firstVertex + i) != (rug ? CLOTH_RUG : CLOTH_LAUNDRY);
            }
            for (uint32_t i = 0; i < half; ++i)   // equal uv and seed on both faces: every pattern matches front to back
            {
                const Vertex &f = vs[c.firstVertex + i], &k = vs[c.firstVertex + half + i];
                unpaired += f.uv.x != k.uv.x || f.uv.y != k.uv.y || f.seed != k.seed;
            }
        }
    }
    size_t courtyard = 0, tarp = 0, astray = 0, flowers = 0, hanging = 0;
    float highest = -1e9f;   // courtyard cloth that could be mistaken for the facade's
    for (size_t i = facadeEnd; i < vs.size(); ++i)
    {
        if (vs[i].material != MAT_CLOTH) continue;
        ++courtyard;
        const uint k = kindAt(i);
        const bool vehicle = (vs[i].flags & VF_VEHICLE) != 0u;
        tarp += k == CLOTH_TARP;
        flowers += k == CLOTH_FLOWER;
        hanging += k == CLOTH_LAUNDRY;
        if ((vs[i].flags & VF_NO_SNOW) != 0u && vs[i].seed < 1.0f && !vehicle) highest = std::max(highest, vs[i].extra.x);
        astray += vehicle != (k == CLOTH_TARP) || (vs[i].seed < 1.0f && (k == CLOTH_RUG || k == CLOTH_ROPE));
    }
    size_t tris = 0, pegs = 0, overLine = 0, cut = 0, thick = 0;
    bool pegged = true;
    for (const auto& line : lines)
    {
        tris += line.indexCount / 3;
        thick += line.radius > 0.0025f;
        for (const auto& c : line.cloths)
        {
            tris += (c.indexCount + c.pegIndexCount) / 3;
            pegs += static_cast<size_t>(c.pegs);
            overLine += c.lineRow > 0;
            cut += c.openCells > 0;
            pegged = pegged && c.pegs <= 4 && (c.pegs == 0 || c.pegs == static_cast<int>(ClothPegs(c.width)));
        }
    }
    std::printf("spectest cloth: %zu pegs, %zu pieces thrown over the line, %zu shirts and trousers; %zu triangles\n", pegs, overLine, cut, tris);
    Check(pegged && pegs > garments.size() && overLine > 5 && cut > 30, "cloth: one to four pegs a piece, some thrown over the line, shirts and trousers among them");
    Check(thick == 0, "cloth: every washing line is a cord of 5 mm or less");
    // 30k over the flat boards (25.5k) for everything; the loggia cords and the yard take 5.5k of it.
    Check(tris <= 50500, "cloth: washing, lines and pegs stay within the triangle budget");
    Check(RuleKeepsWidth(lines), "cloth: a row of cloth keeps its width through every fold");
    Check(!RuleKeepsWidth(lines, 1.08f), "cloth: planted mistake, cloth stretched by 8 percent, is caught");
    Check(RuleDrapes(lines), "cloth: the top edge sags between the pegs and the hem waves in depth");
    Check(!RuleDrapes(lines, 0.1f), "cloth: planted mistake, a stiff board, is caught");
    Check(RuleWind(lines), "cloth: the washing leans with the scene's wind");
    Check(!RuleWind(lines, -SCENE_WIND_TO_X, -SCENE_WIND_TO_Z), "cloth: planted mistake, a lean against the wind, is caught");
    const float white = WhiteShare(garments, ClothDyeOf);
    std::printf("spectest cloth: %zu garments (%.0f%% white), %zu lines, %zu rugs, lowest %.2f m; courtyard up to %.2f m, %zu vertices: %zu car cover, "
                "%zu flower, %zu hanging\n", garments.size(), 100.0f * white, ropes, rugs, lowest, std::max(highest, 0.0f), courtyard, tarp, flowers, hanging);
    Check(garments.size() > 100 && rugs > 0 && ropes > 0 && courtyard > 0, "cloth: the shipped scene hangs washing, lines and rugs");
    Check(wrong == 0, "cloth: every facade garment, line and rug is read as what it was built as");
    Check(unpaired == 0, "cloth: both faces of every sheet carry the same uv and seed");
    Check(astray == 0, "cloth: courtyard cloth is never read as facade cloth, and only cars wear covers");
    Check(highest < CLOTH_FACADE_Y - 0.03f && lowest > CLOTH_FACADE_Y + 0.03f, "cloth: CLOTH_FACADE_Y separates the two with 3 cm to spare");
    Check(flowers > 0, "cloth: the monument's wreath keeps its red");
    Check(white >= 0.5f, "cloth: at least half of the hung garments are white or off-white");
    Check(RuleAlbedo(garments, ClothDyeOf), "cloth: the hung garments stay in the measured cotton range");
    Check(RuleNeighbours(garments, ClothDyeOf), "cloth: no two garments side by side share a colour");
}

void CheckCloth()
{
    std::vector<Hung> all, wide, ulps;
    for (int i = 0; i < 8000; ++i)
    {
        const float s = 0.849f * (static_cast<float>(i) + 0.5f) / 8000.0f;
        all.push_back({s, 0.0f});
        wide.push_back({s, 1.4f});
    }
    float s = 0.3f;
    for (int i = 0; i < 2000; ++i) { ulps.push_back({s, 0.0f}); s = std::nextafter(s, 1.0f); }

    Check(RuleRanges(sw::ClothKindOf), "cloth: every seed range and every explicit seed maps to its kind");
    Check(!RuleRanges([](float seed, sw::uint f, float h, float up) { return sw::ClothKindOf(seed + 0.01f, f, h, up); }),
          "cloth: planted mistake, ranges shifted by 0.01, is caught");
    Check(RuleAlbedo(all, sw::ClothDyeOf) && RuleAlbedo(wide, sw::ClothDyeOf), "cloth: dyes and inks stay in the measured cotton range");
    Check(!RuleAlbedo(all, [](float x, float w) { ClothDye d = sw::ClothDyeOf(x, w); if (d.white) d.ground = sw::ClScale(d.ground, 1.12f); return d; }),
          "cloth: planted mistake, brighter than bleached cotton, is caught");
    Check(WhiteShare(all, sw::ClothDyeOf) >= 0.5f, "cloth: at least half of all seeds are white or off-white");
    Check(WhiteShare(wide, sw::ClothDyeOf) >= 0.85f, "cloth: sheets are nearly always white");
    Check(WhiteShare(all, [](float x, float) { ClothDye d = sw::ClothDyeOf(x, 0.0f); if (sw::ClHash(x, 77u) < 0.4f) d.ground = {0.55f, 0.30f, 0.28f}; return d; }) < 0.5f,
          "cloth: planted mistake, the old pink on every third piece, is caught");
    Check(RuleNeighbours(all, sw::ClothDyeOf) && RuleNeighbours(ulps, sw::ClothDyeOf), "cloth: neighbouring seeds never share a colour");
    Check(!RuleNeighbours(all, [](float x, float w) { return sw::ClothDyeOf(std::floor(x * 1000.0f) / 1000.0f, w); }),
          "cloth: planted mistake, a seed rounded to three digits, is caught");
    Check(RuleFilter(all, sw::ClothWeave), "cloth: a woven pattern fades to its own average with distance");
    Check(!RuleFilter(all, [](ClothDye d, float u, float v, float, float, float l) { return sw::ClothWeave(d, u, v, 1e-4f, 1e-4f, l); }),
          "cloth: planted mistake, an unfiltered stripe, is caught");
    Check(RuleSoftEdges(all), "cloth: no stripe, check, band or rug border is sharper than the pixel");
    Check(!RuleSoftEdges(all, 1e-4f), "cloth: planted mistake, edges drawn without the footprint, is caught");
    // The rug fades to its own mean too, and stays a dark red.
    for (float seed : {0.93f, 0.96f, 0.99f})
    {
        double r = 0, g = 0, c = 0;
        constexpr int n = 240;
        for (int a = 0; a < n; ++a)
            for (int b = 0; b < n; ++b)
            {
                const float3 t = sw::ClothRug(seed, 0.96f * (a + 0.5f) / n, 0.68f * (b + 0.5f) / n, 0.0f, 0.0f, 1e-3f);
                r += t.x; g += t.y; c += t.z;
            }
        r /= n * n; g /= n * n; c /= n * n;
        const float3 far = sw::ClothRug(seed, 0.31f, 0.17f, 0.0f, 0.0f, 0.3f);
        std::printf("spectest cloth: rug %.2f mean %.3f %.3f %.3f, far %.3f %.3f %.3f\n", seed, r, g, c, far.x, far.y, far.z);
        Check(std::fabs(far.x - r) < 0.02 && std::fabs(far.y - g) < 0.02 && std::fabs(far.z - c) < 0.02 && r > 1.4 * g && r < 0.35,
              "cloth: a rug's far colour is its near average, a deep red");
    }
    float last = -1.0f;
    bool drains = true;
    const ClothDye wet = [] { ClothDye d = sw::ClothDyeOf(0.4f, 0.0f); d.wet = 1.0f; return d; }();
    for (int i = 0; i <= 40; ++i)
    {
        const float d = sw::ClothDamp(wet, 0.025f * static_cast<float>(i), 0.5f);
        drains = drains && d >= last;
        last = d;
    }
    Check(drains && last > 0.8f, "cloth: water only increases toward the hem");
}

void CheckClothShader(std::string_view life, std::string_view scene)
{
    Check(life.find("ClothKindOf(pin.seed,pin.flags,pin.extra.x,pin.Ng.y)") != std::string_view::npos &&
          life.find("ClothWeave(d,") != std::string_view::npos && life.find("ClothRug(pin.seed,") != std::string_view::npos,
          "cloth: the shader takes kinds, weave and rug from cloth_shared.h");
    Check(scene.find("cloth=ShadeCloth(pin,albedo,rough,N);") != std::string_view::npos &&
          scene.find("ClothThrough(pin,s,cloth);rad=ShadeLit(s,i.wpos,Ng,V,sunShadow,i.pos.xy);") != std::string_view::npos,
          "cloth: the scene pass shades cloth and hands the light through it to ShadeLit");
    Check(life.find("ShadeLit(") == std::string_view::npos, "cloth: no second ShadeLit for the far face");
    Check(scene.find("MakeShadowCoord(i.wpos,i.material==MAT_CLOTH?LitFace(Ng,g.sunDir):Ng)") != std::string_view::npos,
          "cloth: the sun lookup is for the face that looks at the sun");
}

int main(int argc, char** argv)
{
    if (argc != 1) return 2;
    const std::string shader = ReadShader(argv[0]);
    if (shader.empty())
    {
        std::puts("spectest: shaders/lighting.hlsli not found or empty");
        return 2;
    }
    const std::string weathering = ReadShader(argv[0], "weathering.hlsli"), scene = ReadShader(argv[0], "scene.hlsl");
    if (weathering.empty() || scene.empty())
    {
        std::puts("spectest: shaders/weathering.hlsli or shaders/scene.hlsl not found or empty");
        return 2;
    }
    CheckRadiance();
    CheckShader(Compact(shader));
    CheckPpr(Compact(shader), Compact(weathering), Compact(scene));
    CheckFilm(Compact(weathering));
    CheckCloth();
    CheckClothShader(Compact(ReadShader(argv[0], "life.hlsli")), Compact(scene));
    sw::Config cfg;
    std::string error;
    const fs::path cfgPath = FindSceneConfig(argv[0]);
    if (cfg.Load(cfgPath.string(), &error)) CheckClothScene(cfg);
    else Check(false, "cloth: data/scene.cfg loads");
    CheckSceneShaderSize(argv[0], Compact(scene));
    std::printf("spectest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

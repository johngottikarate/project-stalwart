// CPU checks for the point-light reflection contract and the specular half of mirrored puddles (HDR alpha tags, the
// receiver disc, the factored coat sky). The numeric cases use the shared light and PPR helpers. Source checks tie the reference arithmetic to the HLSL
// composition and callers, without a device, shader dispatch or game launch.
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
    CheckSceneShaderSize(argv[0], Compact(scene));
    std::printf("spectest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

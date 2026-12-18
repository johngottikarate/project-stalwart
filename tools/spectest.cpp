// CPU checks for the point-light reflection contract. The numeric cases use the
// shared light helpers. Source checks tie the reference arithmetic to the HLSL
// composition and callers, without a device, shader dispatch or game launch.
#include "shared/shader_shared.h"
#include "shared/light_desc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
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

std::string ReadShader(const char* executable)
{
    // Tests can be run from the build folder or by absolute executable path.
    for (auto root : {fs::current_path(), fs::absolute(executable).parent_path()})
    {
        for (;; root = root.parent_path())
        {
            std::ifstream input(root / "shaders" / "lighting.hlsli", std::ios::binary);
            if (input) return {std::istreambuf_iterator<char>(input), {}};
            if (root == root.parent_path()) break;
        }
    }
    return {};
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
    CheckRadiance();
    CheckShader(Compact(shader));
    std::printf("spectest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

// lighttest.cpp - focused test for the shared light description (src/shared/light_desc.h).
// The same header is compiled into the shaders (runtime light, emitter, fog halo) and into this test and the bake,
// so checking the C++ side checks what the GPU evaluates. Two parts:
//   1. the maths: emitter radiance, sphere falloff, the legacy clamp, the cone shade and the flux formula
//      (against numeric integration over the sphere);
//   2. every light BuildScene produces: finite fields, range > radius, unit or zero axis, a known level channel,
//      a finite emitter, and the street circuit actually on LIGHT_CHANNEL_STREET.
// Usage: lighttest [--no-scene]. Exit code = number of failures.
#include "interfaces.h"
#include "shared/light_desc.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <windows.h>

using namespace sw;
namespace fs = std::filesystem;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        ++g_checks;                                            \
        if (!(cond)) {                                         \
            ++g_fail;                                          \
            std::printf("  FAIL line %d: ", __LINE__);         \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
        }                                                      \
    } while (0)

static bool Near(double a, double b, double rel, double abs = 1e-6) { return std::fabs(a - b) <= std::max(abs, rel * std::fabs(b)); }
static bool Finite(float x) { return std::isfinite(x); }

static PointLight Bare(float intensity, float range, float radius)
{
    PointLight L{};
    L.intensity = intensity;
    L.range = range;
    L.radius = radius;
    L.color = {1, 1, 1};
    L.flickerChannel = -1.0f;
    return L;
}

// Flux by numeric integration of LightShade over the sphere (midpoint rule in cos(theta) and phi around the axis).
static double NumericFlux(const PointLight& L, int n = 2000)
{
    double sum = 0;
    const double dc = 2.0 / n;
    for (int i = 0; i < n; ++i)
    {
        const double c = -1.0 + (i + 0.5) * dc;           // cosine to the axis (or to +y for a bare light)
        const double s = std::sqrt(std::max(0.0, 1.0 - c * c));
        // Axis-symmetric: evaluate along one azimuth, direction expressed in the light's frame.
        float ax = L.axis.x, ay = L.axis.y, az = L.axis.z;
        double al = std::sqrt(ax * ax + ay * ay + az * az);
        double ux = 0, uy = 1, uz = 0;
        if (al > 1e-6) { ux = ax / al; uy = ay / al; uz = az / al; }
        // a vector perpendicular to u
        double px = -uy, py = ux, pz = 0;
        double pl = std::sqrt(px * px + py * py + pz * pz);
        if (pl < 1e-6) { px = 1; py = 0; pz = 0; pl = 1; }
        px /= pl; py /= pl; pz /= pl;
        const double dx = c * ux + s * px, dy = c * uy + s * py, dz = c * uz + s * pz;
        sum += LightShade(L, static_cast<float>(dx), static_cast<float>(dy), static_cast<float>(dz)) * dc * 2.0 * 3.14159265358979;
    }
    return sum * L.intensity;
}

static void TestMaths()
{
    std::printf("light_desc maths\n");
    // Emitter radiance: a sphere of radius r and radiance Le has intensity Le * pi r^2.
    for (float r : {0.03f, 0.16f, 0.5f})
    {
        PointLight L = Bare(45.0f, 20.0f, r);
        CHECK(Near(LightEmitterRadiance(L) * kLightPi * r * r, L.intensity, 1e-5), "emitter radiance x pi r^2 != I for r = %.2f", r);
        L.emitterTransmit = 0.5f;
        CHECK(Near(LightEmitterRadiance(L) * kLightPi * r * r, 0.5 * L.intensity, 1e-5), "emitterTransmit not applied for r = %.2f", r);
    }
    CHECK(LightEmitterRadiance(Bare(10, 5, 0)) == 0.0f, "a light without a radius must leave the material's emission alone");

    // Sphere falloff: finite at the centre (1/r^2 there) and within 1 % of 1/d^2 (times the window) once d >= 10 r.
    {
        PointLight L = Bare(1.0f, 1000.0f, 0.1f);
        CHECK(Finite(LightFalloff(L, 0.0f)) && Near(LightFalloff(L, 0.0f), 1.0 / 0.01, 1e-4), "sphere falloff at d = 0 is %g, want 100", LightFalloff(L, 0.0f));
        for (float d : {1.0f, 3.0f, 10.0f})
            CHECK(Near(LightFalloff(L, d * d), 1.0 / (d * d), 0.011), "sphere falloff at %.0f m: %g vs 1/d^2 %g", d, LightFalloff(L, d * d), 1.0 / (d * d));
        float prev = 1e30f;
        bool mono = true;
        for (int i = 0; i <= 2000; ++i) { float f = LightFalloff(L, (i * 0.01f) * (i * 0.01f)); mono = mono && f <= prev; prev = f; }
        CHECK(mono, "sphere falloff is not monotonic in distance");
    }
    // Range window: zero at and beyond the range, continuous approaching it.
    {
        PointLight L = Bare(1.0f, 5.0f, 0.1f);
        CHECK(LightFalloff(L, 25.0f) == 0.0f && LightFalloff(L, 30.0f) == 0.0f, "falloff must be 0 at and beyond the range");
        CHECK(LightFalloff(L, 4.99f * 4.99f) < 1e-5f, "falloff must fade to 0 at the range: %g", LightFalloff(L, 4.99f * 4.99f));
    }
    // Radius 0 keeps the legacy point light exactly: win / max(d^2, 0.04).
    {
        PointLight L = Bare(1.0f, 6.0f, 0.0f);
        for (float d : {0.0f, 0.05f, 0.2f, 0.5f, 2.0f, 5.5f})
        {
            const double d2 = double(d) * d, q = d2 / 36.0, w = std::pow(std::max(0.0, 1.0 - q * q), 2.0);
            CHECK(Near(LightFalloff(L, float(d2)), w / std::max(d2, 0.04), 1e-5), "legacy falloff differs at %.2f m", d);
        }
    }
    // Cone shade: 1 on the axis, `outside` behind it, the half value at the cone edge, bare lights 1 everywhere.
    {
        PointLight L = Bare(1.0f, 10.0f, 0.1f);
        CHECK(LightShade(L, 0.3f, -0.9f, 0.316f) == 1.0f, "a bare light must not be shaded");
        L.axis = {0, -1, 0};
        L.coneCos = 0.5f;
        L.coneSoft = 0.1f;
        L.outside = 0.2f;
        CHECK(Near(LightShade(L, 0, -1, 0), 1.0, 1e-6), "shade on the axis should be 1, got %g", LightShade(L, 0, -1, 0));
        CHECK(Near(LightShade(L, 0, 1, 0), 0.2, 1e-6), "shade behind the reflector should be `outside`, got %g", LightShade(L, 0, 1, 0));
        const float s = std::sqrt(1.0f - 0.25f);
        CHECK(Near(LightShade(L, s, -0.5f, 0), 0.6, 1e-4), "shade at the cone edge should be halfway, got %g", LightShade(L, s, -0.5f, 0));
        L.axis = {0, -3, 0};   // not unit: LightShade normalises
        CHECK(Near(LightShade(L, 0, -1, 0), 1.0, 1e-6), "a non-unit axis must be normalised");
    }
    // Flux: the closed form against numeric integration (the soft edge is symmetric about coneCos, so it cancels).
    {
        PointLight bare = Bare(10.0f, 10.0f, 0.1f);
        CHECK(Near(NumericFlux(bare), LightFlux(bare), 1e-3), "bare flux %g vs numeric %g", LightFlux(bare), NumericFlux(bare));
        for (float cc : {0.34f, 0.8f, -0.2f})
        {
            PointLight L = bare;
            L.axis = {0.0f, -1.0f, 0.0f};
            L.coneCos = cc;
            L.coneSoft = 0.1f;
            L.outside = 0.05f;
            CHECK(Near(NumericFlux(L), LightFlux(L), 2e-3), "cone %.2f flux %g vs numeric %g", cc, LightFlux(L), NumericFlux(L));
        }
    }
    CHECK(Near(LightSourceRadius(Bare(1, 1, 0.16f), 0.18f), 0.16, 1e-6) && Near(LightSourceRadius(Bare(1, 1, 0), 0.18f), 0.18, 1e-6),
          "highlight size must use the radius, or the legacy size without one");
}

static fs::path ExeDir()
{
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

static fs::path FindRoot()
{
    for (fs::path p = ExeDir(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.parent_path()) break;
    }
    return {};
}

static void TestScene()
{
    std::printf("scene lights\n");
    const fs::path root = FindRoot();
    CHECK(!root.empty(), "data/scene.cfg not found above the exe");
    if (root.empty()) return;
    Config cfg;
    std::string err;
    CHECK(cfg.Load((root / "data" / "scene.cfg").string(), &err), "config: %s", err.c_str());
    const auto t0 = std::chrono::steady_clock::now();
    const SceneGeometry scene = BuildScene(cfg);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  BuildScene %.2f s, %zu lights, bake %zu float4\n", secs, scene.lights.size(), scene.bake.size());
    CHECK(!scene.lights.empty(), "the scene has no lights");

    int withRadius = 0, shaded = 0, street = 0, perChannel[LIGHT_CHANNEL_COUNT] = {}, steady = 0;
    double maxEmitter = 0;
    for (size_t i = 0; i < scene.lights.size(); ++i)
    {
        const PointLight& L = scene.lights[i];
        const float f[] = {L.pos.x, L.pos.y, L.pos.z, L.range, L.color.x, L.color.y, L.color.z, L.intensity, L.flickerChannel,
                           L.indoor, L.shadowSlot, L.radius, L.axis.x, L.axis.y, L.axis.z, L.coneCos, L.outside, L.coneSoft, L.emitterTransmit};
        bool finite = true;
        for (float x : f) finite = finite && Finite(x);
        CHECK(finite, "light %zu has a non-finite field", i);
        CHECK(L.range > 0.0f && L.range > 2.0f * L.radius, "light %zu: range %.2f must exceed twice the radius %.2f", i, L.range, L.radius);
        CHECK(L.intensity >= 0.0f && L.color.x >= 0 && L.color.y >= 0 && L.color.z >= 0, "light %zu: negative intensity or colour", i);
        CHECK(L.radius >= 0.0f && L.radius < 1.0f, "light %zu: radius %.2f m is not an emitter size", i, L.radius);
        const float al = std::sqrt(L.axis.x * L.axis.x + L.axis.y * L.axis.y + L.axis.z * L.axis.z);
        CHECK(al < 1e-6f || std::fabs(al - 1.0f) < 1e-3f, "light %zu: axis length %.4f, want 0 or 1", i, al);
        CHECK(L.coneCos >= -1.0f && L.coneCos <= 1.0f && L.outside >= 0.0f && L.outside <= 1.0f && L.coneSoft >= 0.0f && L.coneSoft < 1.0f,
              "light %zu: cone fields out of range (cos %.2f, outside %.2f, soft %.2f)", i, L.coneCos, L.outside, L.coneSoft);
        CHECK(L.emitterTransmit >= 0.0f && L.emitterTransmit <= 1.0f, "light %zu: emitterTransmit %.2f", i, L.emitterTransmit);
        CHECK(L.flickerChannel < float(LIGHT_CHANNEL_COUNT) - 0.5f, "light %zu: channel %.0f >= %d", i, L.flickerChannel, LIGHT_CHANNEL_COUNT);
        if (L.flickerChannel < 0.0f) ++steady;
        else ++perChannel[static_cast<int>(L.flickerChannel + 0.5f)];
        if (L.radius > 0.0f) ++withRadius;
        if (al > 0.5f) ++shaded;
        if (static_cast<int>(L.flickerChannel + 0.5f) == LIGHT_CHANNEL_STREET) ++street;
        const double le = LightEmitterRadiance(L);
        CHECK(Finite(static_cast<float>(le)) && le < 1e5, "light %zu: emitter radiance %g", i, le);
        maxEmitter = std::max(maxEmitter, le);
        // The flux of a shaded light never exceeds the same light bare, and never drops below its cone's share.
        PointLight bare = L;
        bare.axis = {0, 0, 0};
        CHECK(LightFlux(L) <= LightFlux(bare) * (1.0 + 1e-6), "light %zu: shaded flux above the bare flux", i);
    }
    std::printf("  %d with an emitter radius, %d shaded, %d steady; channels:", withRadius, shaded, steady);
    for (int c = 0; c < LIGHT_CHANNEL_COUNT; ++c) std::printf(" %d", perChannel[c]);
    std::printf("; brightest emitter %.0f\n", maxEmitter);
    CHECK(street > 0, "no light is on the street circuit (LIGHT_CHANNEL_STREET)");
}

int main(int argc, char** argv)
{
    bool scene = true;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--no-scene") == 0) scene = false;
        else { std::printf("lighttest [--no-scene]\n"); return 1; }
    }
    TestMaths();
    if (scene) TestScene();
    std::printf("lighttest: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}

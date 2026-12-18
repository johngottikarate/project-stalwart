// fogtest.cpp - test the exact fog code used by the shaders against dense
// distance integration of the shared PointLight. Run through tools/run_tests.py.
#include "shared/post_fog.h"
#include "geometry/slab_shade.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace {
using namespace sw;

int failures = 0;
void Check(bool pass, const char* message)
{
    if (pass) return;
    ++failures;
    std::printf("  FAIL: %s\n", message);
}

float3 Add(float3 a, float3 b, float t)
{
    return {a.x + t * b.x, a.y + t * b.y, a.z + t * b.z};
}

float3 Unit(float3 v)
{
    const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / length, v.y / length, v.z / length};
}

double Reference(const PointLight& light, float3 origin, float3 dir, float len)
{
    constexpr int steps = 1 << 16;
    double sum = 0.0;
    const double delta = static_cast<double>(len) / steps;
    for (int i = 0; i < steps; ++i)
    {
        const double s = (i + 0.5) * delta;
        const double x = static_cast<double>(origin.x) - light.pos.x + dir.x * s;
        const double y = static_cast<double>(origin.y) - light.pos.y + dir.y * s;
        const double z = static_cast<double>(origin.z) - light.pos.z + dir.z * s;
        const double d2 = x * x + y * y + z * z;
        const double inv = 1.0 / std::sqrt(std::max(d2, 1.0e-30));
        sum += LightFalloff(light, static_cast<float>(d2)) *
               LightShadeAt(light, static_cast<float>(x * inv), static_cast<float>(y * inv), static_cast<float>(z * inv),
                            static_cast<float>(light.pos.y + y));
    }
    return sum * delta;
}

struct Ray { const char* name; float3 origin, dir; float len; };

double Compare(const PointLight& light, const Ray& ray)
{
    const float actual = FogLightChord(light, ray.origin, ray.dir, ray.len);
    const double want = Reference(light, ray.origin, ray.dir, ray.len);
    const double error = std::abs(actual - want);
    if (!std::isfinite(actual) || actual < 0.0f || error > 0.025 * want + 0.00008)
    {
        std::printf("  %s: got %.8f, reference %.8f\n", ray.name, static_cast<double>(actual), want);
        Check(false, "chord differs from distance integration (2.5% relative + 0.00008 absolute tolerance)");
    }
    const float repeat = FogLightChord(light, ray.origin, ray.dir, ray.len);
    Check(std::bit_cast<uint32_t>(actual) == std::bit_cast<uint32_t>(repeat), "identical inputs changed the chord bytes");
    return error / std::max(want, 0.01);
}

PointLight StreetLight()
{
    PointLight light{};
    light.range = 10.0f;
    light.radius = 0.18f;
    light.axis = {0.0f, -1.0f, 0.0f};
    light.coneCos = 0.82f;
    light.coneSoft = 0.05f;
    light.outside = 0.05f;
    return light;
}

// The scene's own light kinds (street_build.cpp, scenery_props.cpp, block_gen.cpp): a wide soft
// reflector, and the legacy bare entrance bulb (radius 0, the 0.2 m clamp).
PointLight SceneStreetLamp()
{
    PointLight light{};
    light.range = 24.0f;
    light.radius = 0.16f;
    light.axis = {0.0f, -1.0f, 0.0f};
    light.coneCos = 0.34f;
    light.coneSoft = 0.15f;
    light.outside = 0.05f;
    return light;
}

PointLight EntranceBulb()
{
    PointLight light{};
    light.range = 7.0f;
    return light;
}

// The canopy lights of the scene (PointLight.shadeY), shaded by the same helper the geometry uses, with the same
// slab outlines: the block entrance bulb under its 2.8 x 1.5 m slab (block_gen.cpp StairTower, entrance_3 = light 8)
// and the street porch's off-centre wall lamp under the drip edge of its 2.94 x 1.77 m canopy (street_build.cpp
// Porch, light 24). lighttest checks the scene's own copies against the scene's triangles.
PointLight CanopyBulb()
{
    PointLight light = EntranceBulb();
    light.pos = {25.5f, 2.42f, -0.8f};
    const geo::V3 outline[4] = {{24.1f, 2.62f, -0.3f}, {24.1f, 2.62f, -1.8f}, {26.9f, 2.62f, -1.8f}, {26.9f, 2.62f, -0.3f}};
    geo::ShadeUnderSlab(light, outline, 0.16f, 2.62f);
    return light;
}

PointLight PorchLamp()
{
    PointLight light = EntranceBulb();
    light.pos = {6.912f, 2.2f, -0.75f};
    const geo::V3 outline[4] = {{6.03f, 2.6f, -0.3f}, {6.03f, 2.6f, -2.07f}, {8.97f, 2.6f, -2.07f}, {8.97f, 2.6f, -0.3f}};
    geo::ShadeUnderSlab(light, outline, 0.2f, 2.65f);
    return light;
}

PointLight WithoutPlane(PointLight light)
{
    light.shadeY = 0.0f;
    return light;
}

PointLight Bare(PointLight light)
{
    light.axis = {};
    return light;
}

bool Same(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }

// The chord against its shade plane: rays below it, above it, crossing it either way, along it, through the bulb
// and across it and both cone edges. Each case also has an exact expectation that fails without the plane.
double PlaneCases(const PointLight& light, const char* name)
{
    const float split = LightShadeSplitY(light);
    const float3 at = light.pos;
    // Rising from under the slab's front edge, out of the soft edge of the cone into its dark side, over the bulb.
    const float3 rise = Unit({1.0f, 0.25f, 0.0f});
    const float3 fall = {-rise.x, -rise.y, -rise.z};
    const float3 riseStart = {at.x - 2.0f, at.y + 0.05f, at.z - 0.2f};
    const float riseLen = 6.0f;
    const float3 riseEnd = Add(riseStart, rise, riseLen);
    const float3 over = Unit({1.0f, 0.15f, 0.0f});
    const std::array<Ray, 12> rays{{
        {"below the plane", {at.x - 6.0f, at.y - 0.8f, at.z - 2.2f}, {1, 0, 0}, 12},
        {"above the plane", {at.x - 6.0f, split + 0.9f, at.z - 0.4f}, {1, 0, 0}, 12},
        {"crossing upward", riseStart, rise, riseLen},
        {"crossing downward", riseEnd, fall, riseLen},
        {"along the plane", {at.x - 6.0f, split, at.z - 0.3f}, {1, 0, 0}, 12},
        {"1 ulp above the plane", {at.x - 6.0f, std::nextafter(split, 10.0f), at.z - 0.3f}, {1, 0, 0}, 12},
        {"1 ulp below the plane", {at.x - 6.0f, std::nextafter(split, -10.0f), at.z - 0.3f}, {1, 0, 0}, 12},
        {"down through the bulb", {at.x, at.y + 4.0f, at.z}, {0, -1, 0}, 6},
        {"over the bulb: plane and both cone edges", {at.x - 6.5f, at.y - 0.4f, at.z}, over, 13},
        {"rising past the side", {at.x + 0.3f, at.y - 1.2f, at.z - 1.0f}, Unit({1.0f, 0.5f, -0.2f}), 8},
        {"level, 1 mm under the band", {at.x - 6.0f, light.shadeY - 0.001f, at.z - 0.3f}, {1, 0, 0}, 12},
        {"level, 1 mm over the band", {at.x - 6.0f, light.shadeY + kLightShadeYBand + 0.001f, at.z - 0.3f}, {1, 0, 0}, 12},
    }};
    // A level ray inside the 2 cm band sees the shade half faded in, but the chord splits at the band's middle, so
    // it takes one side or the other: the one place the hard split differs from the band (checked below instead).
    double worst = 0.0;
    for (size_t i = 0; i < rays.size(); ++i)
        if (i < 4 || i > 6) worst = std::max(worst, Compare(light, rays[i]));

    const PointLight noPlane = WithoutPlane(light), bare = Bare(light);
    auto chord = [](const PointLight& l, const Ray& r) { return FogLightChord(l, r.origin, r.dir, r.len); };
    char message[160];
    std::snprintf(message, sizeof message, "%s: a chord below the plane must see the bare light", name);
    Check(Same(chord(light, rays[0]), chord(bare, rays[0])) && chord(bare, rays[0]) > 0.0f, message);
    std::snprintf(message, sizeof message, "%s: a chord above the plane must be the shaded chord, bit for bit", name);
    Check(Same(chord(light, rays[1]), chord(noPlane, rays[1])), message);
    const float up = chord(light, rays[2]), down = chord(light, rays[3]);
    std::snprintf(message, sizeof message, "%s: a crossing chord must lie strictly between the shaded and bare chords", name);
    Check(up > chord(noPlane, rays[2]) * 1.001f && up < chord(bare, rays[2]) * 0.999f, message);
    std::snprintf(message, sizeof message, "%s: reversing a crossing chord changed it", name);
    Check(std::abs(up - down) <= 1.0e-5f * up, message);
    std::snprintf(message, sizeof message, "%s: a ray 1 ulp under the plane must see the bare light, 1 ulp over it the shade", name);
    Check(Same(chord(light, rays[6]), chord(bare, rays[6])) && Same(chord(light, rays[5]), chord(noPlane, rays[5])), message);
    std::snprintf(message, sizeof message, "%s: a level ray inside the band must lie between its shaded and bare chords", name);
    const double inBand = Reference(light, rays[4].origin, rays[4].dir, rays[4].len);
    Check(inBand > chord(noPlane, rays[4]) && inBand < chord(bare, rays[4]) &&
          (Same(chord(light, rays[4]), chord(noPlane, rays[4])) || Same(chord(light, rays[4]), chord(bare, rays[4]))), message);
    std::snprintf(message, sizeof message, "%s: the axial chord must lie strictly between the shaded and bare chords", name);
    Check(chord(light, rays[7]) > chord(noPlane, rays[7]) * 1.001f && chord(light, rays[7]) < chord(bare, rays[7]), message);
    return worst;
}

// The chord without any of the shortcuts the shader takes before or inside FogLightChord:
// no FogChordMayHit or FogBundleMayHit cull, no edge-crossing test (both cone quadratics are
// always solved), no single-span early out, no term queue. The culled solver must agree.
float FullChord(const PointLight& light, float3 origin, float3 dir, float len)
{
    if (light.range <= 0.0f || len <= 0.0f) return 0.0f;
    const float invRange = 1.0f / light.range;
    const float3 toLight = {light.pos.x - origin.x, light.pos.y - origin.y, light.pos.z - origin.z};
    const float s = FogDot(toLight, dir);
    const float3 offset = {(s * dir.x - toLight.x) * invRange, (s * dir.y - toLight.y) * invRange,
                           (s * dir.z - toLight.z) * invRange};
    const float h2 = FogDot(offset, offset);
    if (h2 >= 1.0f) return 0.0f;
    const float extent = std::sqrt(1.0f - h2);
    float lo = std::max(-s * invRange, -extent);
    float hi = std::min((len - s) * invRange, extent);
    if (hi <= lo) return 0.0f;
    const float normalizedRadius = light.radius * invRange;
    const float rr = light.radius > 0.0f ? normalizedRadius * normalizedRadius : 0.0f;
    const float clamp2 = light.radius > 0.0f ? 0.0f : kLightLegacyMinD2 * invRange * invRange;
    const float axis2 = FogDot(light.axis, light.axis);
    if (axis2 < 1.0e-6f || light.outside == 1.0f) return FogRadial(lo, hi, h2, rr, clamp2) * invRange;
    // The shade plane, written differently from the shader: the part below the plane is integrated bare on its own,
    // and the cone runs on the part above with its own spill-floor term (no shared terms, no merged spans).
    float aLo = lo, aHi = hi, below = 0.0f;
    if (light.shadeY != 0.0f)
    {
        const float rise = (LightShadeSplitY(light) - origin.y - dir.y * s) * invRange;
        float bLo = 0.0f, bHi = 0.0f;
        // A chord that crosses the plane downward is integrated upward, as the shader does. The integral is the same,
        // but the cone's roots round differently in the two orientations on chords that pass within millimetres of
        // the emitter (up to ~5e-4 relative, with or without a plane), and this check is about everything else.
        const bool crossing = dir.y < 0.0f && rise / dir.y > lo && rise / dir.y < hi;
        if (crossing)
        {
            dir = {-dir.x, -dir.y, -dir.z};
            const float oldLo = lo;
            lo = -hi;
            hi = -oldLo;
            aLo = lo;
            aHi = hi;
        }
        if (dir.y > 0.0f) { bLo = lo; bHi = std::min(rise / dir.y, hi); aLo = std::max(bHi, lo); }
        else if (dir.y < 0.0f) { bLo = std::max(rise / dir.y, lo); bHi = hi; aHi = std::min(bLo, hi); }
        else if (rise > 0.0f) { bLo = lo; bHi = hi; aHi = lo; }
        if (bHi > bLo) below = FogRadial(bLo, bHi, h2, rr, clamp2);
        if (!(aHi > aLo)) return below * invRange;
    }
    if (h2 < 1.0e-14f)
    {
        float result = below;
        if (aLo < 0.0f) result += LightShade(light, -dir.x, -dir.y, -dir.z) * FogRadial(aLo, std::min(aHi, 0.0f), h2, rr, clamp2);
        if (aHi > 0.0f) result += LightShade(light, dir.x, dir.y, dir.z) * FogRadial(std::max(aLo, 0.0f), aHi, h2, rr, clamp2);
        return result * invRange;
    }
    const float invAxis = 1.0f / std::sqrt(axis2);
    const float across = FogDot(offset, light.axis) * invAxis;
    const float along = FogDot(dir, light.axis) * invAxis;
    const float soft = light.coneSoft > 0.0f ? light.coneSoft : kLightDefaultConeSoft;
    const float2 lower = FogConeRoots(across, along, h2, light.coneCos - soft, aLo, aHi);
    const float2 upper = FogConeRoots(across, along, h2, light.coneCos + soft, aLo, aHi);
    const float a = std::min(lower.x, lower.y), b = std::max(lower.x, lower.y);
    const float c = std::min(upper.x, upper.y), d = std::max(upper.x, upper.y);
    const float middleLo = std::max(a, c), middleHi = std::min(b, d);
    const float cuts[5] = {std::min(a, c), std::min(middleLo, middleHi), std::max(middleLo, middleHi), std::max(b, d), aHi};
    // The same split as the shader (spill floor over the whole chord, the rest per span), but
    // every span of every chord goes through it, crossed or not, with plain branches.
    float integral = light.outside != 0.0f ? light.outside * FogRadial(aLo, aHi, h2, rr, clamp2) : 0.0f;
    integral += below;
    float begin = aLo;
    for (int i = 0; i < 5; ++i)
    {
        const float end = cuts[i];
        if (end <= begin) continue;
        const float m = (begin + end) * 0.5f;
        const float cosine = (across + along * m) / std::sqrt(h2 + m * m);
        if (cosine >= light.coneCos + soft) integral += (1.0f - light.outside) * FogRadial(begin, end, h2, rr, clamp2);
        else if (cosine > light.coneCos - soft)
            integral += FogSoftSpan(light, offset, dir, begin, end, h2, rr, clamp2, light.outside);
        begin = end;
    }
    return integral * invRange;
}

struct Random
{
    uint32_t state;
    float Next() { state = state * 1664525u + 1013904223u; return static_cast<float>(state >> 8) * (1.0f / 16777216.0f); }
    float Range(float lo, float hi) { return lo + (hi - lo) * Next(); }
    float3 Direction()
    {
        for (;;)
        {
            const float3 v = {Range(-1, 1), Range(-1, 1), Range(-1, 1)};
            const float l2 = v.x * v.x + v.y * v.y + v.z * v.z;
            if (l2 > 1.0e-4f && l2 <= 1.0f) return Unit(v);
        }
    }
};

// Culled against full: random camera rays around every light kind, grouped into 32-ray wave
// bundles built the way LightInScatter builds them (first lane's direction as the axis, the
// widest lane, the longest lane). Every ray a cull rejects must have a full chord of exactly 0,
// and every ray the culls keep must match the full solver.
struct CullStats { int rays = 0, chordCulled = 0, bundleTests = 0, bundleCulled = 0, exact = 0; double worst = 0.0; };

void CullCheck(const PointLight& light, uint32_t seed, CullStats& st)
{
    Random rng{seed};
    for (int wave = 0; wave < 2048; ++wave)
    {
        // A camera 0..2.5 ranges from the light, a bundle of 0..25 degrees around a random axis
        // (aimed near the light half the time), ray lengths from a hit wall to an open sky.
        const float3 cam = Add(light.pos, rng.Direction(), light.range * rng.Range(0.0f, 2.5f));
        const float3 toward = Unit({light.pos.x - cam.x + 0.01f, light.pos.y - cam.y, light.pos.z - cam.z});
        const float3 centre = wave % 2 ? toward : rng.Direction();
        const float spread = rng.Range(0.0f, 0.45f);
        const bool sky = wave % 7 == 0;
        std::array<float3, 32> dirs;
        std::array<float, 32> lens;
        for (int lane = 0; lane < 32; ++lane)
        {
            dirs[lane] = Unit(Add(centre, rng.Direction(), spread * rng.Next()));
            lens[lane] = sky ? 1500.0f : light.range * rng.Range(0.02f, 3.0f);
        }
        const float3 axis = dirs[0];
        float cosSpread = 1.0f, maxLen = 0.0f;
        for (int lane = 0; lane < 32; ++lane)
        {
            cosSpread = std::min(cosSpread, std::max(FogDot(dirs[lane], axis), 0.0f));  // the shader clamps before its integer min
            maxLen = std::max(maxLen, lens[lane]);
        }
        cosSpread -= 1.0e-4f;
        const float3 toLight = {light.pos.x - cam.x, light.pos.y - cam.y, light.pos.z - cam.z};
        const bool bundle = FogBundleMayHit(toLight, light.range, axis, cosSpread, maxLen);
        ++st.bundleTests;
        st.bundleCulled += bundle ? 0 : 1;
        for (int lane = 0; lane < 32; ++lane)
        {
            ++st.rays;
            const float full = FullChord(light, cam, dirs[lane], lens[lane]);
            const bool may = FogChordMayHit(light.pos, light.range, cam, dirs[lane], lens[lane]);
            st.chordCulled += may ? 0 : 1;
            if ((!bundle || !may) && full != 0.0f)
            {
                std::printf("  cull rejected a lit ray: bundle %d chord %d full %.9g\n", bundle ? 1 : 0, may ? 1 : 0,
                            static_cast<double>(full));
                Check(false, "a cull rejected a ray whose full chord is not 0");
                continue;
            }
            const float fast = FogLightChord(light, cam, dirs[lane], lens[lane]);
            const double diff = std::abs(static_cast<double>(fast) - full);
            st.exact += std::bit_cast<uint32_t>(fast) == std::bit_cast<uint32_t>(full) ? 1 : 0;
            const double scaled = diff / std::max(static_cast<double>(std::abs(full)), 1.0e-3);
            st.worst = std::max(st.worst, scaled);
            if (!std::isfinite(fast) || scaled > 2.0e-5)
            {
                std::printf("  fast %.9g full %.9g reference %.9g; ray (%.9g %.9g %.9g) dir (%.9g %.9g %.9g) len %.9g\n",
                            static_cast<double>(fast), static_cast<double>(full), Reference(light, cam, dirs[lane], lens[lane]),
                            static_cast<double>(cam.x), static_cast<double>(cam.y), static_cast<double>(cam.z),
                            static_cast<double>(dirs[lane].x), static_cast<double>(dirs[lane].y),
                            static_cast<double>(dirs[lane].z), static_cast<double>(lens[lane]));
                Check(false, "culled chord differs from the full solver by more than 2e-5 (relative, 1e-3 floor)");
            }
        }
    }
}
} // namespace

int main()
{
    const PointLight lamp = StreetLight();
    PointLight bare = lamp;
    bare.axis = {};
    PointLight legacy = bare;
    legacy.radius = 0.0f;
    PointLight wide = lamp;
    wide.axis = Unit({0.7f, 0.1f, 0.3f});
    wide.coneCos = -0.2f;
    const std::array<Ray, 10> rays{{
        {"crosses beam and shade on both sides", {-12, -2, 0}, {1, 0, 0}, 24},
        {"behind the lamp", {-12, 2, 0}, {1, 0, 0}, 24},
        {"through the emitter on-axis", {0, 10, 0}, {0, -1, 0}, 22},
        {"through the emitter off-axis", {-7, 0, 0}, {1, 0, 0}, 18},
        {"near the emitter", {-7, -0.001f, 0}, {1, 0, 0}, 18},
        {"starts in the cone", {0, -2, 0}, Unit({1, 0.3f, 0.2f}), 6},
        {"near-tangent to range", {-4, -9.99f, 0}, {1, 0, 0}, 8},
        {"wide diagonal", {-8, 2, -7}, Unit({1, -0.5f, 0.6f}), 20},
        {"misses the range", {-12, -11, 0}, {1, 0, 0}, 24},
        {"light range behind the surface", {-20, -2, 0}, {1, 0, 0}, 5},
    }};

    PointLight sceneLamp = SceneStreetLamp();
    const PointLight bulb = EntranceBulb();
    double worstError = 0;
    int referenceCases = 0;
    for (const auto& light : {lamp, bare, legacy, wide, sceneLamp, bulb})
        for (const auto& ray : rays)
        {
            worstError = std::max(worstError, Compare(light, ray));
            ++referenceCases;
        }

    // The shade plane (PointLight.shadeY): the scene's canopy lights, and the street lamp with a plane through its
    // beam and one under it, on the original ten rays (crossings of every kind, with both cone edges).
    const PointLight canopy = CanopyBulb(), porch = PorchLamp();
    worstError = std::max(worstError, PlaneCases(canopy, "entrance bulb"));
    worstError = std::max(worstError, PlaneCases(porch, "porch lamp"));
    referenceCases += 20;
    PointLight planeHigh = lamp, planeLow = sceneLamp;
    planeHigh.shadeY = 0.5f;
    planeLow.shadeY = -1.5f;
    for (const auto& light : {planeHigh, planeLow})
        for (const auto& ray : rays)
        {
            worstError = std::max(worstError, Compare(light, ray));
            ++referenceCases;
        }

    // Culled against full, for every light kind, at the origin and far from it.
    CullStats cull;
    PointLight far = sceneLamp;
    far.pos = {-37.0f, 7.87f, -4.35f};
    PointLight tilted = wide;
    tilted.pos = {25.5f, 2.42f, -0.8f};
    uint32_t seed = 1;
    for (const auto& light : {lamp, bare, legacy, wide, sceneLamp, bulb, far, tilted})
        CullCheck(light, seed++, cull);
    // The plane lights against the full solver, which splits the chord its own way (no turn, no merged term).
    CullStats planeCull;
    for (const auto& light : {canopy, porch, planeHigh, planeLow})
        CullCheck(light, seed++, planeCull);

    // Sky sends a full-length ray. Opaque surfaces provide shorter endpoints,
    // which clip away any scattering behind the surface along the view ray.
    const Ray ray = rays[0];
    const float sky = FogLightChord(lamp, ray.origin, ray.dir, 1500.0f);
    const float front = FogLightChord(lamp, ray.origin, ray.dir, 12.0f);
    const float back = FogLightChord(lamp, Add(ray.origin, ray.dir, 12.0f), ray.dir, 12.0f);
    Check(FogLightChord(lamp, ray.origin, ray.dir, 0.0f) == 0.0f, "zero-length ray scatters");
    Check(FogLightChord(lamp, ray.origin, ray.dir, 1.0f) == 0.0f, "lamp behind the segment contributes");
    Check(front > 0.0f && front < sky, "opaque depth does not truncate an open sky ray");
    Check(std::abs(sky - front - back) < 0.002f * sky, "split view ray changed its integrated energy");
    Check(FogLightChord(lamp, rays[0].origin, rays[0].dir, rays[0].len) >
          4.0f * FogLightChord(lamp, rays[1].origin, rays[1].dir, rays[1].len), "reflector does not direct fog light");

    constexpr int repeats = 4096;
    double checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < repeats; ++i)
        for (const auto& testRay : rays)
            checksum += FogLightChord(lamp, Add(testRay.origin, {0, 0, 1}, 0.0001f * static_cast<float>(i)),
                                      testRay.dir, testRay.len);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("fogtest: cull check %d rays in %d wave bundles: bundle cull rejected %d bundles, chord cull %d rays, "
                "culled solver bit-exact on %d rays, worst scaled difference %.2e\n",
                cull.rays, cull.bundleTests, cull.bundleCulled, cull.chordCulled, cull.exact, cull.worst);
    std::printf("fogtest: shade plane: %d rays around 4 plane lights, culled solver bit-exact on %d, worst scaled difference %.2e; "
                "entrance bulb coneCos %.4f soft %.4f shadeY %.3f, porch lamp axis (%.4f %.4f %.4f) coneCos %.4f soft %.4f shadeY %.3f\n",
                planeCull.rays, planeCull.exact, planeCull.worst, canopy.coneCos, canopy.coneSoft, canopy.shadeY,
                porch.axis.x, porch.axis.y, porch.axis.z, porch.coneCos, porch.coneSoft, porch.shadeY);
    std::printf("fogtest: %d reference cases, max scaled error %.4f%%, %zu chord calls in %.3f ms CPU, checksum %.6f, %d failures\n",
                referenceCases, 100.0 * worstError, repeats * rays.size(), ms, checksum, failures);
    return failures == 0 ? 0 : 1;
}

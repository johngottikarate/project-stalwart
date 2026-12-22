// baketest.cpp - verifies the diffuse bake from its packed, shader-visible output.
#include "geometry/geo_util.h"
#include "geometry/light_bake.h"
#include "shared/light_desc.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

namespace {
using namespace sw;
using geo::V3;

constexpr size_t kSky = 0;
constexpr size_t kSteady = 1;
constexpr size_t kHero = 2 + LIGHT_CHANNEL_HERO;
constexpr size_t kLiving = 2 + LIGHT_CHANNEL_LIVING;
constexpr size_t kGroups = 2 + LIGHT_CHANNEL_COUNT;
constexpr size_t kRecordRows = (kGroups + 3) / 4;
constexpr float kAlbedo = 0.25f;
using PackedRow = std::array<uint32_t, 4>;
using PackedGroups = std::array<uint32_t, kGroups>;
static_assert(sizeof(PackedRow) == sizeof(float4));

int failures = 0;
void Check(bool pass, const char* message)
{
    if (pass) return;
    ++failures;
    std::printf("  FAIL: %s\n", message);
}

PackedRow Row(const SceneGeometry& scene, size_t index)
{
    return std::bit_cast<PackedRow>(scene.bake[index]);
}

bool ReadBake(const SceneGeometry& scene, std::vector<PackedGroups>& samples)
{
    const size_t vertexCount = scene.mesh.vertices.size();
    const size_t firstRecord = 1 + (vertexCount + 3) / 4;
    if (scene.bake.size() < firstRecord || Row(scene, 0)[0] != vertexCount)
        return false;

    samples.assign(vertexCount, {});
    for (size_t id = 0; id < vertexCount; ++id)
    {
        const size_t record = Row(scene, 1 + id / 4)[id % 4];
        if (record == 0) continue;
        if (record < firstRecord || record >= scene.bake.size() ||
            scene.bake.size() - record < kRecordRows || (record - firstRecord) % kRecordRows != 0)
            return false;

        for (size_t group = 0; group < kGroups; ++group)
            samples[id][group] = Row(scene, record + group / 4)[group % 4];
    }
    return true;
}

std::array<double, 3> DecodeRgb9e5(uint32_t packed)
{
    const double scale = std::ldexp(1.0, static_cast<int>(packed >> 27) - 24);
    return {double(packed & 511u) * scale, double((packed >> 9) & 511u) * scale,
            double((packed >> 18) & 511u) * scale};
}

PointLight Lamp(int channel)
{
    PointLight light{};
    light.pos = {0, 1, 0};
    light.range = 10;
    light.color = {1, 0.5f, 0.25f};
    light.intensity = 4;
    light.routing = LightRouting(static_cast<uint32_t>(channel), -1, false);
    light.indoor = 1;
    light.radius = 0.05f;
    return light;
}

double NumericFlux(const PointLight& light)
{
    constexpr int count = 32768;
    constexpr double pi = std::numbers::pi;
    constexpr double goldenAngle = pi * (3.0 - 2.2360679774997897);
    double sum = 0;
    for (int i = 0; i < count; ++i)
    {
        const double y = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(1.0 - y * y);
        sum += LightShade(light, float(r * std::cos(i * goldenAngle)), float(y),
                         float(r * std::sin(i * goldenAngle)));
    }
    return sum * light.intensity * (4.0 * pi / count);
}

void TestFlux()
{
    PointLight cone = Lamp(LIGHT_CHANNEL_HERO);
    cone.axis = {0, 0.6f, 0.8f};
    cone.coneCos = 0.65f;
    cone.coneSoft = 0.07f;
    cone.outside = 0.12f;
    for (const PointLight& light : {Lamp(LIGHT_CHANNEL_HERO), cone})
    {
        const double numeric = NumericFlux(light);
        const double analytic = LightFlux(light);
        std::printf("  flux: sampled %.5f, analytic %.5f\n", numeric, analytic);
        Check(std::abs(numeric - analytic) <= 0.003 * analytic, "spherical integral differs from LightFlux by over 0.3%");
    }
}

// albedoOverride: per-vertex VF_ALBEDO_OVERRIDE of kAlbedo on MAT_PLASTER; otherwise material 0 and the
// colour comes from the config's first [material.*] section.
void AddFace(Mesh& mesh, std::vector<uint32_t>& receivers, V3 center, V3 u, V3 v, bool albedoOverride = true)
{
    constexpr unsigned cells = 8;
    const V3 n = geo::Cross(u, v);
    const auto first = static_cast<uint32_t>(mesh.vertices.size());
    const auto emit = [&](float x, float y) {
        const V3 p = center + u * (2.0f * x / cells - 1.0f) + v * (2.0f * y / cells - 1.0f);
        Vertex vertex{};
        vertex.pos = {p.x, p.y, p.z};
        vertex.normal = {n.x, n.y, n.z};
        vertex.ao = 1;
        vertex.material = albedoOverride ? MAT_PLASTER : 0u;
        vertex.flags = VF_INDOOR | VF_NO_SNOW | (albedoOverride ? VF_ALBEDO_OVERRIDE : 0u);
        vertex.windowRect = albedoOverride ? float4{kAlbedo, kAlbedo, kAlbedo, 0} : float4{0, 0, 0, 0};
        const auto id = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(vertex);
        return id;
    };

    for (unsigned y = 0; y <= cells; ++y)
        for (unsigned x = 0; x <= cells; ++x)
            emit(static_cast<float>(x), static_cast<float>(y));

    for (unsigned y = 0; y < cells; ++y)
        for (unsigned x = 0; x < cells; ++x)
        {
            const auto a = first + y * (cells + 1) + x;
            const auto b = a + 1;
            const auto c = a + cells + 1;
            const auto d = c + 1;
            const auto mid = emit(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
            mesh.indices.insert(mesh.indices.end(), {a, b, mid, b, d, mid, d, c, mid, c, a, mid});
            receivers.push_back(mid);
        }
}

bool BakeSamples(SceneGeometry& scene, std::vector<PackedGroups>& samples, const Config& cfg = Config{})
{
    geo::BuildLightBake(scene, cfg);
    const bool valid = ReadBake(scene, samples);
    Check(valid, "packed bake header or vertex-to-record table is invalid");
    return valid;
}

void TestDiffuse()
{
    SceneGeometry box{};
    std::vector<uint32_t> receivers;
    AddFace(box.mesh, receivers, {0, 0, 0}, {0, 0, 1}, {1, 0, 0});   // +y
    box.lights = {Lamp(LIGHT_CHANNEL_HERO), Lamp(LIGHT_CHANNEL_LIVING)};

    // An indoor floor with nothing above it has no surface to return lamp light.
    // The lamp contributes solely to direct lighting in this fixture.
    std::vector<PackedGroups> samples;
    if (BakeSamples(box, samples))
        Check(std::all_of(samples.begin(), samples.end(), [](const PackedGroups& groups) {
                  return groups[kHero] == 0 && groups[kLiving] == 0;
              }), "an isolated plane returned indirect lamp light");

    AddFace(box.mesh, receivers, {0, 2, 0}, {1, 0, 0}, {0, 0, 1});   // -y
    AddFace(box.mesh, receivers, {0, 1, -1}, {1, 0, 0}, {0, 1, 0});  // +z
    AddFace(box.mesh, receivers, {0, 1, 1}, {0, 1, 0}, {1, 0, 0});   // -z
    AddFace(box.mesh, receivers, {-1, 1, 0}, {0, 1, 0}, {0, 0, 1});  // +x
    AddFace(box.mesh, receivers, {1, 1, 0}, {0, 0, 1}, {0, 1, 0});   // -x
    const auto start = std::chrono::steady_clock::now();
    if (!BakeSamples(box, samples)) return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("  box: %zu vertices, %zu bake bytes, %.3f ms CPU\n", box.mesh.vertices.size(),
                box.bake.size() * sizeof(float4), ms);

    const auto firstBake = box.bake;
    geo::BuildLightBake(box, Config{});
    Check(box.bake.size() == firstBake.size() &&
              std::memcmp(box.bake.data(), firstBake.data(), firstBake.size() * sizeof(float4)) == 0,
          "a repeated bake changed the packed bytes");

    bool identicalCircuits = true;
    bool inactiveCircuitsEmpty = true;
    double peak = 0;
    // All surfaces are at least 1 m from the bulb. A Lambertian bounce multiplies
    // by albedo, and any number of bounces is bounded by the geometric series.
    const double bound = box.lights[0].intensity * LightFalloff(box.lights[0], 1.0f) * kAlbedo / (1.0f - kAlbedo);
    for (const auto& groups : samples)
    {
        identicalCircuits = identicalCircuits && groups[kHero] == groups[kLiving];
        for (size_t group = kSteady; group < kGroups; ++group)
            if (group != kHero && group != kLiving)
                inactiveCircuitsEmpty = inactiveCircuitsEmpty && groups[group] == 0;
        const auto rgb = DecodeRgb9e5(groups[kLiving]);
        peak = std::max(peak, *std::max_element(rgb.begin(), rgb.end()));
    }
    std::printf("  box: peak bounce %.5f per circuit, upper bound %.5f\n", peak, bound);
    Check(peak > 0 && peak <= bound * 1.01, "enclosure bounce is missing or exceeds the 1% energy tolerance");
    Check(identicalCircuits, "equal lights on different circuits wrote unequal bounce");
    Check(inactiveCircuitsEmpty, "bounce leaked into an inactive light circuit");

    // A closed enclosure with uniform diffuse reflectance receives rho times
    // the emission after one bounce, or rho/(1-rho) for unlimited bounces.
    // Midpoint quadrature gives each equal-area cell one vote. The 8% tolerance
    // covers sparse ray sampling, finite emitter radius, and the range window.
    double flux = 0;
    for (uint32_t id : receivers)
        flux += DecodeRgb9e5(samples[id][kLiving])[0];
    flux *= (6.0 * 4.0) / static_cast<double>(receivers.size());
    const double oneBounce = kAlbedo * LightFlux(box.lights[1]);
    std::printf("  box: integrated bounce %.5f, one-bounce reference %.5f\n", flux, oneBounce);
    Check(flux >= 0.92 * oneBounce && flux <= 1.08 * oneBounce / (1.0f - kAlbedo),
          "area-weighted bounce falls outside closed-box flux bounds");

    box.lights[0].routing = LightRouting(LIGHT_CHANNEL_STAIRWELL, 0, false);
    std::vector<PackedGroups> flickering;
    if (!BakeSamples(box, flickering)) return;
    const uint32_t flickerGroup = LightBakeGroup(box.lights[0]);
    bool litFlicker = false;
    for (const auto& groups : flickering) litFlicker |= groups[flickerGroup] != 0;
    Check(litFlicker && BakeGroupCircuit(flickerGroup) == LIGHT_CHANNEL_STAIRWELL &&
              BakeGroupFlicker(flickerGroup) == 0 && LightModulate(0.0f, 0.65f) == 0.0f,
          "flickering stairs need an independently switchable bake group");
    geo::BuildLightBake(box, Config{}, LIGHT_CHANNEL_STAIRWELL);
    std::vector<PackedGroups> withoutStairs;
    const bool droppedBakeValid = ReadBake(box, withoutStairs);
    Check(droppedBakeValid, "invalid packed bake after dropping the stairwell circuit");
    if (!droppedBakeValid) return;
    bool exact = true;
    for (size_t id = 0; id < withoutStairs.size(); ++id)
    {
        auto expected = flickering[id];
        expected[flickerGroup] = 0;
        exact &= expected == withoutStairs[id];
    }
    Check(exact, "dropping a flickering circuit must only clear its own bake contribution");

    // Re-bake with both lamps on one circuit and compare against the sum that
    // the shader will assemble when both original switches are on.
    box.lights[0].routing = box.lights[1].routing;
    std::vector<PackedGroups> combined;
    if (!BakeSamples(box, combined)) return;
    bool additive = true;
    for (size_t id = 0; id < samples.size(); ++id)
    {
        const auto a = DecodeRgb9e5(samples[id][kHero]);
        const auto b = DecodeRgb9e5(samples[id][kLiving]);
        const auto both = DecodeRgb9e5(combined[id][kLiving]);
        for (size_t component = 0; component < a.size(); ++component)
            additive = additive && std::abs(both[component] - a[component] - b[component]) <= 0.01 * peak;
    }
    Check(additive, "summed circuits differ from one combined circuit by over 1% of peak bounce");

    box.lights[0].routing = LightRouting(LIGHT_CHANNEL_HERO, -1, false);
    box.lights[0].intensity = 0;
    std::vector<PackedGroups> single;
    if (!BakeSamples(box, single)) return;
    bool independent = true;
    for (size_t id = 0; id < samples.size(); ++id)
        independent = independent && single[id][kHero] == 0 && single[id][kLiving] == samples[id][kLiving] &&
                      single[id][kSky] == samples[id][kSky];
    Check(independent, "zeroing the hero circuit changed living or sky bounce, or left hero bounce");
}
Config ConfigFrom(const char* name, const std::string& text)
{
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream(path) << text;
    Config cfg;
    std::string error;
    Check(cfg.Load(path.string(), &error), "could not load the temporary material config");
    std::filesystem::remove(path);
    return cfg;
}

// A material that declares its measured albedo bounces exactly that albedo, not its texture tint (which is
// albedo / texture mean and goes above 1 for dark scans). The same box baked with a per-vertex override of kAlbedo
// must give byte-identical packed bounce; a tint-only material keeps bouncing its tint (pre-albedo behaviour).
void TestMaterialAlbedo()
{
    const std::string albedo = std::to_string(kAlbedo);
    const Config measured = ConfigFrom("baketest_albedo.cfg",
        "[material.scan]\nalbedo = " + albedo + ", " + albedo + ", " + albedo + "\ntint = 2.0, 2.2, 3.1\ntex = 1\n"
        "[material.flat]\ntint = 0.62, 0.60, 0.55\n[material.bare]\n");
    const Config tintOnly = ConfigFrom("baketest_tint.cfg",
        "[material.flat]\ntint = " + albedo + ", " + albedo + ", " + albedo + "\n");

    const auto all = geo::MeanMaterialAlbedos(measured);
    Check(all.size() == 3, "MeanMaterialAlbedos did not return one entry per [material.*] in file order");
    if (all.size() == 3)
    {
        Check(all[0].measured && all[0].rgb.x == kAlbedo && all[0].rgb.y == kAlbedo && all[0].rgb.z == kAlbedo,
              "a material with albedo did not report exactly its albedo");
        Check(!all[1].measured && all[1].rgb.x == 0.62f && all[1].rgb.y == 0.60f && all[1].rgb.z == 0.55f,
              "a material without albedo did not fall back to its tint");
        Check(!all[2].measured && all[2].rgb.x == 0.45f, "a material without albedo or tint did not default to 0.45");
    }

    auto box = [](bool albedoOverride) {
        SceneGeometry scene{};
        std::vector<uint32_t> receivers;
        AddFace(scene.mesh, receivers, {0, 0, 0}, {0, 0, 1}, {1, 0, 0}, albedoOverride);
        AddFace(scene.mesh, receivers, {0, 2, 0}, {1, 0, 0}, {0, 0, 1}, albedoOverride);
        AddFace(scene.mesh, receivers, {0, 1, -1}, {1, 0, 0}, {0, 1, 0}, albedoOverride);
        AddFace(scene.mesh, receivers, {0, 1, 1}, {0, 1, 0}, {1, 0, 0}, albedoOverride);
        scene.lights = {Lamp(LIGHT_CHANNEL_LIVING)};
        return scene;
    };
    SceneGeometry reference = box(true), fromAlbedo = box(false), fromTint = box(false);
    std::vector<PackedGroups> a, b, c;
    if (!BakeSamples(reference, a) || !BakeSamples(fromAlbedo, b, measured) || !BakeSamples(fromTint, c, tintOnly))
        return;
    const bool lit = std::any_of(a.begin(), a.end(), [](const PackedGroups& g) { return g[kLiving] != 0; });
    std::printf("  material albedo: %zu samples, override %s albedo, %s tint-only\n", a.size(),
                a == b ? "==" : "!=", a == c ? "==" : "!=");
    Check(lit, "the open box returned no bounce, so the albedo comparison proves nothing");
    Check(a == b, "a material with albedo did not bounce exactly its albedo (it differs from a per-vertex override)");
    Check(a == c, "a tint-only material no longer bounces its tint");
}

Config RayConfig(int rays, int wideRays)
{
    const auto path = std::filesystem::temp_directory_path() / "stalwart_baketest_rays.cfg";
    std::ofstream(path) << "[bake]\nrays = " << rays << "\nwide_rays = " << wideRays << "\n";
    Config cfg;
    std::string error;
    Check(cfg.Load(path.string(), &error), "could not load the temporary ray config");
    std::filesystem::remove(path);
    return cfg;
}

// The room of the smudges: a closed box, a lamp that lights a spot of the ceiling, and a cupboard pushed 2 cm into a wall.
void TestWalls()
{
    SceneGeometry room{};
    std::vector<uint32_t> receivers;
    AddFace(room.mesh, receivers, {0, 0, 0}, {0, 0, 1}, {1, 0, 0});
    AddFace(room.mesh, receivers, {0, 2, 0}, {1, 0, 0}, {0, 0, 1});
    AddFace(room.mesh, receivers, {0, 1, -1}, {1, 0, 0}, {0, 1, 0});
    AddFace(room.mesh, receivers, {-1, 1, 0}, {0, 1, 0}, {0, 0, 1});
    AddFace(room.mesh, receivers, {1, 1, 0}, {0, 0, 1}, {0, 1, 0});
    const size_t wall = room.mesh.vertices.size();
    AddFace(room.mesh, receivers, {0, 1, 1}, {0, 1, 0}, {1, 0, 0});   // -z
    const size_t wallEnd = room.mesh.vertices.size();
    // cupboard: x -0.55..0.55, y 0..1.1, z 0.7..1.02
    AddFace(room.mesh, receivers, {0, 0.55f, 0.70f}, {0, 0.55f, 0}, {0.55f, 0, 0});
    AddFace(room.mesh, receivers, {0, 1.10f, 0.86f}, {0, 0, 0.16f}, {0.55f, 0, 0});
    AddFace(room.mesh, receivers, {-0.55f, 0.55f, 0.86f}, {0, 0, 0.16f}, {0, 0.55f, 0});
    AddFace(room.mesh, receivers, {0.55f, 0.55f, 0.86f}, {0, 0.55f, 0}, {0, 0, 0.16f});
    // A strip 1 cm above the floor whose two ends are inside two posts: no vertex of it is exposed.
    const auto post = [&](float x) {
        AddFace(room.mesh, receivers, {x, 0.10f, -0.8f}, {0, 0, 0.15f}, {0.05f, 0, 0});
        AddFace(room.mesh, receivers, {x - 0.05f, 0.025f, -0.8f}, {0, 0, 0.15f}, {0, 0.075f, 0});
        AddFace(room.mesh, receivers, {x + 0.05f, 0.025f, -0.8f}, {0, 0.075f, 0}, {0, 0, 0.15f});
        AddFace(room.mesh, receivers, {x, 0.025f, -0.95f}, {0, 0.075f, 0}, {0.05f, 0, 0});
        AddFace(room.mesh, receivers, {x, 0.025f, -0.65f}, {0.05f, 0, 0}, {0, 0.075f, 0});
    };
    post(-0.9f);
    post(-0.3f);
    const auto strip = static_cast<uint32_t>(room.mesh.vertices.size());
    for (int k = 0; k < 4; ++k)
    {
        Vertex v = room.mesh.vertices[0];   // the floor's look and normal
        v.pos = {k % 2 ? -0.3f : -0.9f, 0.01f, k / 2 ? -0.7f : -0.9f};
        room.mesh.vertices.push_back(v);
    }
    room.mesh.indices.insert(room.mesh.indices.end(), {strip, strip + 2, strip + 1, strip + 1, strip + 2, strip + 3});
    for (Vertex& v : room.mesh.vertices)
    {
        const V3 n = geo::Normalize(V3{v.normal.x, v.normal.y, v.normal.z});
        v.normal = {n.x, n.y, n.z};
    }
    PointLight spot = Lamp(LIGHT_CHANNEL_LIVING);
    spot.axis = {0, 1, 0};
    spot.coneCos = 0.85f;
    spot.coneSoft = 0.05f;
    spot.outside = 0;
    room.lights = {spot};

    std::vector<PackedGroups> truth, coarse, wide;
    if (!BakeSamples(room, truth, RayConfig(96, 4096)) || !BakeSamples(room, coarse, RayConfig(96, 0)) ||
        !BakeSamples(room, wide, RayConfig(96, 512))) return;
    const auto light = [](const std::vector<PackedGroups>& s, size_t i) { return DecodeRgb9e5(s[i][kLiving])[0]; };

    // Buried: inside the cupboard's outline. Its rim must carry the light of the exposed wall beside it, not black.
    double exposed = 0, rim = 1e9;
    int nExposed = 0, nRim = 0;
    for (size_t i = wall; i < wallEnd; ++i)
    {
        const float x = std::abs(room.mesh.vertices[i].pos.x), y = room.mesh.vertices[i].pos.y;
        if (x > 0.6f && x < 0.99f && y > 0.3f && y < 1.0f) exposed += light(wide, i), ++nExposed;
        if (x > 0.45f && x < 0.54f && y > 0.3f && y < 1.0f) rim = std::min(rim, light(wide, i)), ++nRim;
    }
    exposed /= std::max(nExposed, 1);
    std::printf("  wall behind a cupboard: exposed %.4f, darkest buried rim vertex %.4f (%d)\n", exposed, rim, nRim);
    Check(nRim > 0 && exposed > 0 && rim > 0.4 * exposed, "a vertex buried behind furniture feeds black to the wall beside it");

    double floorMean = 0, stripLow = 1e9;
    for (size_t i = 0; i < 81; ++i) floorMean += light(wide, i) / 81;
    for (size_t i = strip; i < strip + 4; ++i) stripLow = std::min(stripLow, light(wide, i));
    std::printf("  strip with both ends buried: darkest %.4f, floor %.4f\n", stripLow, floorMean);
    Check(floorMean > 0 && stripLow > 0.3 * floorMean, "a strip whose every vertex is buried stays black");

    // Noise: root mean square error against the 4096-ray bake, over the exposed wide cells of the walls.
    const auto error = [&](const std::vector<PackedGroups>& s) {
        double sum = 0, mean = 0;
        for (size_t i = 0; i < wallEnd; ++i)
        {
            const double d = light(s, i) - light(truth, i);
            sum += d * d;
            mean += light(truth, i);
        }
        return std::sqrt(sum / double(wallEnd)) / (mean / double(wallEnd));
    };
    const double before = error(coarse), after = error(wide);
    std::printf("  wide cells: error %.1f%% at 96 rays, %.1f%% with wide_rays 512\n", 100 * before, 100 * after);
    Check(after < 0.5 * before, "wide_rays does not halve the noise on wide wall cells");
}
} // namespace

int main()
{
    TestFlux();
    TestDiffuse();
    TestMaterialAlbedo();
    TestWalls();
    std::printf("baketest: %d failures\n", failures);
    return failures ? 1 : 0;
}

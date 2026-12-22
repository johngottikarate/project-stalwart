#include "geometry/light_bake.h"
#include "geometry/ao_bake.h"
#include "shared/light_desc.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <thread>
#include <unordered_map>

namespace sw::geo {
namespace {
constexpr unsigned kGroups = LIGHT_CHANNEL_COUNT + 2;
constexpr uint32_t kRecords = 3;
constexpr float kBias = 0.003f;
using Groups = std::array<V3, kGroups>;

V3 Vec(float3 v) { return {v.x, v.y, v.z}; }
V3 Modulate(V3 a, V3 b) { return {a.x*b.x, a.y*b.y, a.z*b.z}; }
bool Indoor(const Vertex& v) { return (v.flags & VF_INDOOR) != 0; }

// Unsigned shared-exponent RGB. Each channel has nine mantissa bits.
uint32_t Pack(V3 v)
{
    v = Min(Max(v, {}), {65408, 65408, 65408});
    const float largest = std::max({v.x, v.y, v.z});
    if (largest == 0.0f) return 0;
    int exp = 0;
    static_cast<void>(std::frexp(largest, &exp));   // only the exponent is needed; the mantissa is unused
    exp = std::max(exp, -15);
    float quantum = std::ldexp(1.0f, exp - 9);
    if (largest / quantum >= 511.5f && exp < 16)
    {
        ++exp;
        quantum *= 2.0f;
    }
    auto mantissa = [quantum](float x) { return std::min(511u, static_cast<uint32_t>(x / quantum + 0.5f)); };
    return mantissa(v.x) | (mantissa(v.y) << 9) | (mantissa(v.z) << 18) |
           (static_cast<uint32_t>(exp + 15) << 27);
}

float Bits(uint32_t bits) { return std::bit_cast<float>(bits); }

// Bounce reflectance of one vertex. The 0.9 cap is a physical safety limit (no measured diffuse white exceeds it:
// fresh snow 0.85-0.90, white paint 0.75-0.85); with measured albedos it binds only on flat
// colours (tint or per-vertex override) above 0.9.
V3 Diffuse(const Vertex& v, const std::vector<V3>& albedos)
{
    V3 colour = v.material < albedos.size() ? albedos[v.material] : V3{0.45f, 0.45f, 0.45f};
    if (v.flags & VF_ALBEDO_OVERRIDE) colour = {v.windowRect.x, v.windowRect.y, v.windowRect.z};
    if (v.material == MAT_METAL || v.material == MAT_GLASS) colour = colour * 0.15f;
    if (v.material == MAT_SNOW) colour = Min(colour, {0.76f, 0.79f, 0.82f});
    return Min(Max(colour, {}), {0.9f, 0.9f, 0.9f});
}

V3 Unpack(uint32_t packed)   // BakeUnpack in bake.hlsli
{
    const float scale = std::exp2(static_cast<float>(packed >> 27) - 24.0f);
    return V3{static_cast<float>(packed & 511u), static_cast<float>((packed >> 9) & 511u),
              static_cast<float>((packed >> 18) & 511u)} * scale;
}

// Indoor vertices whose triangles are wide (walls, ceilings, floors in 25 cm cells): one unlucky sample there is a
// smudge as large as a hand, so they get [bake] wide_rays. Props with small triangles average their noise away.
std::vector<uint8_t> WideCells(const Mesh& mesh)
{
    constexpr float kArea = 0.01f;   // m2, a third of a 25 cm cell's triangle
    std::vector<uint8_t> wide(mesh.vertices.size(), 0);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
    {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        if (!Indoor(a)) continue;
        const V3 p = Vec(a.pos);
        const float twice = Length(Cross(Vec(mesh.vertices[mesh.indices[i+1]].pos) - p, Vec(mesh.vertices[mesh.indices[i+2]].pos) - p));
        if (twice > 2.0f * kArea)
            for (int k = 0; k < 3; ++k) wide[mesh.indices[i+k]] = 1;
    }
    return wide;
}

// A wall runs on behind the furniture and into the next wall, and its vertices there lie inside them: no light reaches
// them, and interpolation carried that black up to a cell (25 cm) out onto the wall one sees, as sooty smudges
// (2026-12-22). Such a vertex takes the mean of the exposed vertices of its own surface it shares a triangle with.
// Where there is none (a strip of wall between a door frame and the corner has both edges buried) it takes the light at the
// middle of its own triangles: middle(triangle, groups) gathers there, false when that is buried too.
template <class Middle>
void FillBuried(SceneGeometry& scene, const std::vector<uint32_t>& offsets, std::vector<uint8_t>& buried, const Middle& middle)
{
    const Mesh& mesh = scene.mesh;
    std::vector<size_t> touched;   // triangles with a buried vertex
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
        if (buried[mesh.indices[i]] || buried[mesh.indices[i+1]] || buried[mesh.indices[i+2]]) touched.push_back(i);
    struct Sum { Groups light{}; float n = 0; };
    for (int ring = 0; ring < 2; ++ring)   // the second reaches the point where two buried edges cross
    {
        std::unordered_map<uint32_t, Sum> sums;
        for (const size_t i : touched)
            for (int to = 0; to < 3; ++to)
            {
                const uint32_t target = mesh.indices[i + to];
                if (!buried[target]) continue;
                for (int step = 1; step < 3; ++step)
                {
                    const uint32_t from = mesh.indices[i + (to + step) % 3];
                    if (buried[from] || offsets[from] == 0 ||
                        Dot(Vec(mesh.vertices[from].normal), Vec(mesh.vertices[target].normal)) < 0.9f) continue;
                    Sum& s = sums[target];
                    for (unsigned g = 0; g < kGroups; ++g)
                        s.light[g] += Unpack(std::bit_cast<uint32_t>((&scene.bake[offsets[from] + g / 4].x)[g % 4]));
                    s.n += 1.0f;
                }
            }
        for (const auto& [target, s] : sums)
        {
            for (unsigned g = 0; g < kGroups; ++g)
                (&scene.bake[offsets[target] + g / 4].x)[g % 4] = Bits(Pack(s.light[g] * (1.0f / s.n)));
            buried[target] = 0;
        }
    }
    std::unordered_map<uint32_t, Sum> sums;
    for (const size_t i : touched)
    {
        if (!buried[mesh.indices[i]] || !buried[mesh.indices[i+1]] || !buried[mesh.indices[i+2]]) continue;
        Groups light{};
        if (!middle(i, light)) continue;
        for (int k = 0; k < 3; ++k)
        {
            Sum& s = sums[mesh.indices[i+k]];
            for (unsigned g = 0; g < kGroups; ++g) s.light[g] += light[g];
            s.n += 1.0f;
        }
    }
    for (const auto& [target, s] : sums)
        for (unsigned g = 0; g < kGroups; ++g)
            (&scene.bake[offsets[target] + g / 4].x)[g % 4] = Bits(Pack(s.light[g] * (1.0f / s.n)));
}

float RadicalInverse(uint32_t n)
{
    n = ((n & 0x55555555u) << 1) | ((n >> 1) & 0x55555555u);
    n = ((n & 0x33333333u) << 2) | ((n >> 2) & 0x33333333u);
    n = ((n & 0x0f0f0f0fu) << 4) | ((n >> 4) & 0x0f0f0f0fu);
    n = ((n & 0x00ff00ffu) << 8) | ((n >> 8) & 0x00ff00ffu);
    n = (n << 16) | (n >> 16);
    return static_cast<float>(n >> 8) * (1.0f / 16777216.0f);
}

Groups Gather(const SceneGeometry& scene, const MeshRayCaster& rays, const std::vector<V3>& albedos,
              const Vertex& receiver, unsigned count, V3 sky, float reach, uint32_t droppedCircuit,
              bool& buried)
{
    Groups sum{};
    unsigned backs = 0;   // rays that meet a back face first: they started inside something
    const V3 pos = Vec(receiver.pos), n = Normalize(Vec(receiver.normal));
    const V3 t = AnyPerp(n), b = Cross(n, t);
    const V3 origin = pos + n * kBias;
    const uint64_t seed = HashU(std::bit_cast<uint32_t>(pos.x), std::bit_cast<uint32_t>(pos.y),
                                std::bit_cast<uint32_t>(pos.z));
    const float rotation = Hash01(seed, 0);
    for (unsigned i = 0; i < count; ++i)
    {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float phi = 2.0f * kPi * (RadicalInverse(i) + rotation);
        const V3 direction = (t * std::cos(phi) + b * std::sin(phi)) * std::sqrt(u) + n * std::sqrt(1.0f-u);
        MeshRayHit hit{};
        if (!rays.Closest(origin, direction, reach, hit))
        {
            // Outdoor sky still comes from the environment; the indoor group represents window entry.
            if (Indoor(receiver) && direction.y > 0.0f) sum[0] += sky * 0.84f;
            continue;
        }
        const Mesh& mesh = scene.mesh;
        const size_t index = static_cast<size_t>(hit.triangle) * 3;
        const Vertex& a = mesh.vertices[mesh.indices[index]];
        const Vertex& v = mesh.vertices[mesh.indices[index+1]];
        const Vertex& w = mesh.vertices[mesh.indices[index+2]];
        const V3 facing = Normalize(Cross(Vec(v.pos) - Vec(a.pos), Vec(w.pos) - Vec(a.pos)));
        if (Dot(facing, direction) >= 0.0f)
        {
            ++backs;
            continue;
        }
        const float aw = 1.0f - hit.u - hit.v;
        const V3 albedo = Diffuse(a, albedos) * aw + Diffuse(v, albedos) * hit.u + Diffuse(w, albedos) * hit.v;
        const V3 p = origin + direction * hit.distance;
        for (const auto& light : scene.lights)
        {
            if (LightCircuit(light) == droppedCircuit || (Indoor(a) && light.indoor < 0.5f)) continue;
            const V3 to = Vec(light.pos) - p;
            const float d2 = Dot(to, to);
            if (d2 <= 1e-8f) continue;
            const float falloff = LightFalloff(light, d2);
            if (falloff <= 0.0f) continue;
            const float dist = std::sqrt(d2);
            const V3 l = to * (1.0f / dist);
            const float cosine = Dot(l, facing);
            if (cosine <= 0.0f) continue;
            const float shade = LightShadeAt(light, -l.x, -l.y, -l.z, p.y);
            if (shade <= 0.0f || rays.Occluded(p + facing * kBias, l, dist - LightSourceRadius(light, 0.0f) - kBias))
                continue;
            const unsigned group = LightBakeGroup(light);
            const V3 contribution = Modulate(albedo, Vec(light.color)) * (light.intensity * falloff * shade * cosine);
            sum[group] += contribution;
            // Preserve the legacy steady-light sum and RGB9E5 rounding when
            // street and stairs share a level. The split groups handle independent control.
            if (group == 1u || group == 9u) sum[4] += contribution;
        }
    }
    for (auto& light : sum) light = light * (1.0f / static_cast<float>(count));
    buried = Indoor(receiver) && backs * 4 > count;
    return sum;
}
} // namespace

MaterialAlbedo MeanMaterialAlbedo(const Config& cfg, const std::string& section)
{
    if (cfg.Has(section, "albedo")) return {cfg.Vec3(section, "albedo"), true};
    return {cfg.Vec3(section, "tint", {0.45f, 0.45f, 0.45f}), false};
}

std::vector<MaterialAlbedo> MeanMaterialAlbedos(const Config& cfg)
{
    std::vector<MaterialAlbedo> out;
    for (const auto& section : cfg.SectionsWithPrefix("material.")) out.push_back(MeanMaterialAlbedo(cfg, section));
    return out;
}

void BuildLightBake(SceneGeometry& scene, const Config& cfg, uint32_t droppedCircuit)
{
    scene.bake.clear();
    if (!cfg.Int("bake", "enabled", 1) || scene.mesh.vertices.empty() || scene.mesh.indices.empty()) return;
    const auto started = std::chrono::steady_clock::now();
    const unsigned count = static_cast<unsigned>(std::clamp(cfg.Int("bake", "rays", 16), 1, 128));
    const unsigned wideCount = std::max(count, static_cast<unsigned>(std::clamp(cfg.Int("bake", "wide_rays", 0), 0, 4096)));
    const float reach = std::clamp(cfg.Num("bake", "reach", 8.0f), 0.5f, 30.0f);
    const V3 sky = Vec(cfg.Vec3("bake", "sky_radiance", {0.34f, 0.42f, 0.56f}));
    const float courtyardRadius = std::clamp(cfg.Num("bake", "courtyard_radius", 20.0f), 4.0f, 100.0f);
    const auto approach = std::find_if(scene.markers.begin(), scene.markers.end(),
                                       [](const auto& marker) { return marker.name == "entrance_2"; });
    auto courtyardWeight = [&](const Vertex& v) {
        if (Indoor(v) || approach == scene.markers.end()) return 1.0f;
        const V3 delta = Vec(v.pos) - Vec(approach->pos);
        return Clamp((courtyardRadius - Length(delta)) / 4.0f, 0.0f, 1.0f);
    };
    std::vector<V3> albedos;
    for (const MaterialAlbedo& material : MeanMaterialAlbedos(cfg)) albedos.push_back(Vec(material.rgb));
    std::vector<const PointLight*> street;
    for (const auto& light : scene.lights)
        if (LightBakeAnchor(light) && light.indoor < 0.5f) street.push_back(&light);
    const auto& vertices = scene.mesh.vertices;
    std::vector<uint32_t> selected;
    std::vector<uint32_t> offsets((vertices.size() + 3) / 4 * 4);
    const auto first = static_cast<uint32_t>(1 + offsets.size() / 4);
    for (uint32_t i = 0; i < vertices.size(); ++i)
    {
        const Vertex& v = vertices[i];
        if (v.material == MAT_LAMP || v.material == MAT_BULB || v.material == MAT_GLASSWARE) continue;
        const auto near = [&](const PointLight* light) {
            const V3 d = Vec(v.pos) - Vec(light->pos);
            const float limit = light->range + 2.0f;
            return Dot(d,d) < limit * limit;
        };
        if (!Indoor(v) && (courtyardWeight(v) == 0.0f || !std::any_of(street.begin(), street.end(), near))) continue;
        offsets[i] = first + static_cast<uint32_t>(selected.size()) * kRecords;
        selected.push_back(i);
    }
    if (selected.empty()) return;
    scene.bake.resize(first + selected.size() * kRecords);
    scene.bake[0] = {Bits(static_cast<uint32_t>(vertices.size())), 0, 0, 0};
    for (size_t i = 0; i < offsets.size(); i += 4)
        scene.bake[1 + i / 4] = {Bits(offsets[i]), Bits(offsets[i+1]), Bits(offsets[i+2]), Bits(offsets[i+3])};

    const MeshRayCaster rays(scene.mesh, true);
    std::vector<uint8_t> buried(vertices.size(), 0);
    const std::vector<uint8_t> wide = wideCount > count ? WideCells(scene.mesh) : std::vector<uint8_t>(vertices.size(), 0);
    std::atomic<size_t> wideDone{0};
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (;;)
        {
            const size_t start = next.fetch_add(64, std::memory_order_relaxed);
            if (start >= selected.size()) break;
            for (size_t sample = start; sample < std::min(start + 64, selected.size()); ++sample)
            {
                const Vertex& v = vertices[selected[sample]];
                bool inside = false;
                auto groups = Gather(scene, rays, albedos, v, count, sky, reach, droppedCircuit, inside);
                if (wide[selected[sample]] && !inside)
                {
                    groups = Gather(scene, rays, albedos, v, wideCount, sky, reach, droppedCircuit, inside);
                    ++wideDone;
                }
                buried[selected[sample]] = inside;
                const float weight = courtyardWeight(v);
                auto at = [&](size_t i) { return Bits(Pack(groups[i] * weight)); };
                const size_t row = first + sample * kRecords;
                scene.bake[row] = {at(0), at(1), at(2), at(3)};
                scene.bake[row+1] = {at(4), at(5), at(6), at(7)};
                scene.bake[row+2] = {at(8), at(9), 0, 0};
            }
        }
    };
    // Every hardware thread, as the AO bake: each row depends on its own vertex only, so the count cannot change the result.
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::jthread> pool;
    for (unsigned i = 1; i < threads; ++i) pool.emplace_back(worker);
    worker();
    pool.clear();
    FillBuried(scene, offsets, buried, [&](size_t i, Groups& light) {
        const Vertex &a = vertices[scene.mesh.indices[i]], &b = vertices[scene.mesh.indices[i+1]], &c = vertices[scene.mesh.indices[i+2]];
        Vertex v = a;
        const V3 p = (Vec(a.pos) + Vec(b.pos) + Vec(c.pos)) * (1.0f / 3.0f);
        v.pos = {p.x, p.y, p.z};
        bool inside = false;
        light = Gather(scene, rays, albedos, v, std::min(count, 16u), sky, reach, droppedCircuit, inside);   // most are buried
        if (!inside) light = Gather(scene, rays, albedos, v, count, sky, reach, droppedCircuit, inside);
        return !inside;
    });
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::printf("[light bake] %zu/%zu vertices, %u rays (%u on %zu wide cells), %.2f MB, %.2f s\n", selected.size(), vertices.size(),
                count, wideCount, wideDone.load(), static_cast<double>(scene.bake.size() * sizeof(float4)) / 1e6, elapsed);
}
} // namespace sw::geo

// cartest.cpp - checks the parked cars (src/geometry/car_model.cpp) in the real scene, against the published figures.
//
//   cartest [--verbose]
//
// Builds the blocks and BuildScenery exactly as BuildScene does (no AO bake), collecting each car's CarBuild, then:
//   dims        body length, width, height, wheelbase and both tracks within 1 % of the cited figures
//               (car_model.cpp kRefs, street.md "Parked cars" C1-C6); tyre radius and width from the tyre mesh
//   contact     each tyre's lowest vertex sits on the ground at its contact point within 2 mm, nothing below it
//   wheel-body  no tyre vertex comes within 10 mm of the body shell, and the tyre's top lies outside the shell
//   gaps        rays across every panel joint find a groove 3-5 mm wide and at least 8 mm deep where car_model says
//               one is (bonnet, boot, four door cuts per side; door bottoms and the bonnet/boot side seams by scan)
//   closed      parts marked closed weld into shells with every edge used by exactly two triangles
//   bays        a car in a marked bay lies inside the bay's box with >= 10 cm at both ends and both sides
//   budget      triangles per car <= 30000; total car triangles reported
//   seeds       every car's vertex seed is distinct from the other cars'
//   normals     unit normals, no NaN anywhere in the car ranges
//   vehicle     every MAT_GLASS vertex of a car carries VF_VEHICLE (clear glass is on), and no car vertex
//               carries a building window's flags
//   spray       paint vertices decode to a valid panel id and road spray 0..1; on every driven car the lowest band
//               (below 0.3 m) carries spray (>= 0.4 somewhere) and nothing above 1.0 m does (< 0.05)
// Exit code = number of failed checks.
#include "config.h"
#include "geometry/block_gen.h"
#include "geometry/car_model.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery.h"
#include "interfaces.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using namespace sw;
using geo::V3;

namespace {

fs::path FindRoot(const char* argv0)
{
    std::vector<fs::path> starts;
    std::error_code ec;
    starts.push_back(fs::absolute(fs::path(argv0), ec).parent_path());
    starts.push_back(fs::current_path(ec));
    for (fs::path p : starts)
        for (int i = 0; i < 8 && !p.empty(); ++i, p = p.parent_path())
        {
            if (fs::exists(p / "data" / "scene.cfg", ec)) return p;
            if (p == p.parent_path()) break;
        }
    return {};
}

struct Result
{
    std::string name;
    int fails = 0;
    std::string detail;
};
std::vector<Result> g_results;
bool g_verbose = false;

void Report(const std::string& name, int fails, const std::string& detail)
{
    g_results.push_back({name, fails, detail});
}

V3 P(const Vertex& v) { return {v.pos.x, v.pos.y, v.pos.z}; }

// Body frame of a car.
struct BodyFrame
{
    V3 o, ax, ay, az;
    V3 In(V3 p) const
    {
        V3 d = p - o;
        return {geo::Dot(d, ax), geo::Dot(d, ay), geo::Dot(d, az)};
    }
};

struct Tri { V3 a, b, c; };

// Moller-Trumbore; returns t or -1.
float Ray(const V3& o, const V3& d, const Tri& t)
{
    const V3 e1 = t.b - t.a, e2 = t.c - t.a;
    const V3 pv = geo::Cross(d, e2);
    const float det = geo::Dot(e1, pv);
    if (std::fabs(det) < 1e-12f) return -1.0f;
    const float inv = 1.0f / det;
    const V3 tv = o - t.a;
    const float u = geo::Dot(tv, pv) * inv;
    if (u < -1e-6f || u > 1.0f + 1e-6f) return -1.0f;
    const V3 qv = geo::Cross(tv, e1);
    const float v = geo::Dot(d, qv) * inv;
    if (v < -1e-6f || u + v > 1.0f + 1e-6f) return -1.0f;
    const float tt = geo::Dot(e2, qv) * inv;
    return tt > 0 ? tt : -1.0f;
}

float NearestHit(const V3& o, const V3& d, const std::vector<Tri>& tris)
{
    float best = -1.0f;
    for (const Tri& t : tris)
    {
        const float h = Ray(o, d, t);
        if (h > 0 && (best < 0 || h < best)) best = h;
    }
    return best;
}

float PointTriDist(V3 p, const Tri& t)
{
    // Ericson, Real-Time Collision Detection 5.1.5
    const V3 a = t.a, b = t.b, c = t.c;
    const V3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = geo::Dot(ab, ap), d2 = geo::Dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return geo::Length(p - a);
    const V3 bp = p - b;
    const float d3 = geo::Dot(ab, bp), d4 = geo::Dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return geo::Length(p - b);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return geo::Length(p - (a + ab * (d1 / (d1 - d3))));
    const V3 cp = p - c;
    const float d5 = geo::Dot(ab, cp), d6 = geo::Dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return geo::Length(p - c);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return geo::Length(p - (a + ac * (d2 / (d2 - d6))));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return geo::Length(p - (b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)))));
    const float den = 1.0f / (va + vb + vc);
    return geo::Length(p - (a + ab * (vb * den) + ac * (vc * den)));
}

// Grooves along a scan line: rays from o + s*step*dirScan in direction d; a groove is a run where the hit lies at
// least minDepth deeper than the surface on both sides. Returns (centre s, width, depth).
struct Groove { float at, width, depth; };
std::vector<Groove> Scan(const std::vector<Tri>& tris, V3 o, V3 dirScan, float s0, float s1, V3 d, float minDepth)
{
    const float step = 0.00025f;
    std::vector<float> s, h;
    for (float t = s0; t <= s1; t += step)
    {
        s.push_back(t);
        h.push_back(NearestHit(o + dirScan * t, d, tris));
    }
    std::vector<Groove> out;
    const int n = static_cast<int>(s.size());
    const int look = 60;   // 15 mm either side
    int i = 0;
    while (i < n)
    {
        if (h[static_cast<size_t>(i)] < 0) { ++i; continue; }
        // surface level: median-ish of the shallowest hits nearby
        float ref = 1e9f;
        for (int k = std::max(0, i - look); k <= std::min(n - 1, i + look); ++k)
            if (h[static_cast<size_t>(k)] > 0) ref = std::min(ref, h[static_cast<size_t>(k)]);
        if (h[static_cast<size_t>(i)] - ref < minDepth) { ++i; continue; }
        int j = i;
        float deep = 0;
        while (j < n && h[static_cast<size_t>(j)] > 0 && h[static_cast<size_t>(j)] - ref >= 0.5f * minDepth)
        {
            deep = std::max(deep, h[static_cast<size_t>(j)] - ref);
            ++j;
        }
        out.push_back({0.5f * (s[static_cast<size_t>(i)] + s[static_cast<size_t>(j - 1)]), (static_cast<float>(j - i)) * step, deep});
        i = j + 1;
    }
    return out;
}

// Open edges after welding positions (0.1 mm).
size_t OpenEdges(const std::vector<Vertex>& V, const std::vector<uint32_t>& I, uint32_t i0, uint32_t ni, const BodyFrame* dbg = nullptr)
{
    std::vector<V3> pos;
    std::map<std::tuple<long long, long long, long long>, uint32_t> weld;
    auto Id = [&](uint32_t vi) {
        const Vertex& v = V[vi];
        auto key = std::make_tuple(std::llround(v.pos.x * 1e4), std::llround(v.pos.y * 1e4), std::llround(v.pos.z * 1e4));
        auto it = weld.find(key);
        if (it != weld.end()) return it->second;
        const uint32_t id = static_cast<uint32_t>(weld.size());
        weld.emplace(key, id);
        pos.push_back(P(v));
        return id;
    };
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (uint32_t t = i0; t + 2 < i0 + ni; t += 3)
    {
        const uint32_t a = Id(I[t]), b = Id(I[t + 1]), c = Id(I[t + 2]);
        if (a == b || b == c || a == c) continue;
        for (auto e : {std::make_pair(a, b), std::make_pair(b, c), std::make_pair(c, a)})
        {
            if (e.first > e.second) std::swap(e.first, e.second);
            ++edges[e];
        }
    }
    size_t open = 0;
    for (const auto& kv : edges)
        if (kv.second != 2)
        {
            if (dbg && open < 8)
            {
                const V3 a = dbg->In(pos[kv.first.first]), b = dbg->In(pos[kv.first.second]);
                std::printf("      open x%d (%.4f %.4f %.4f) - (%.4f %.4f %.4f)\n", kv.second, a.x, a.y, a.z, b.x, b.y, b.z);
            }
            ++open;
        }
    return open;
}

} // namespace

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--verbose") g_verbose = true;
    const fs::path root = FindRoot(argv[0]);
    if (root.empty())
    {
        std::printf("cartest: data/scene.cfg not found\n");
        return 2;
    }
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("cartest: config error: %s\n", err.c_str());
        return 2;
    }
    SceneGeometry scene;
    geo::MeshBuilder b(scene.mesh);
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (const std::string& s : sections) blocks.push_back(geo::BuildBlock(cfg, s, s == "block.main", b, scene));
    std::vector<geo::CarBuild> cars;
    geo::BuildScenery(cfg, blocks, b, scene, &cars);
    const auto& V = scene.mesh.vertices;
    const auto& I = scene.mesh.indices;
    std::printf("\ncartest: %zu cars\n", cars.size());
    if (cars.empty())
    {
        std::printf("FAIL no cars built\n");
        return 1;
    }

    static const char* kStates[] = {"parked", "wreck", "covered", "snowed-in", "flat tyre"};
    int windFails = 0, unusedFails = 0;
    std::string windD, unusedD;
    int dimFails = 0, contactFails = 0, clearFails = 0, gapFails = 0, closedFails = 0, bayFails = 0, budgetFails = 0, nanFails = 0, sprayFails = 0;
    int vehFails = 0;
    size_t glassVerts = 0;
    std::string dimD, contactD, clearD, gapD, closedD, bayD, budgetD, nanD, sprayD, vehD;
    constexpr uint32_t kWindowFlags = VF_FACADE | VF_GLASS_LIT | VF_CURTAIN | VF_STAIRWELL | VF_LOGGIA | VF_HERO |
                                      VF_GLASS_ENCLOSURE | VF_INDOOR;
    size_t totalTris = 0;
    std::map<int, std::pair<double, int>> trisByModel;
    std::vector<std::set<float>> seeds(cars.size());

    for (size_t ci = 0; ci < cars.size(); ++ci)
    {
        const geo::CarBuild& cb = cars[ci];
        const geo::CarReference& ref = geo::CarRef(cb.model);
        const BodyFrame F{cb.origin, cb.ax, cb.ay, cb.az};
        const size_t tris = cb.indexCount / 3;
        totalTris += tris;
        trisByModel[static_cast<int>(cb.model)].first += static_cast<double>(tris);
        trisByModel[static_cast<int>(cb.model)].second += 1;
        std::printf("car %zu  at (%.2f, %.2f)  %-13s %-9s  L %.3f W %.3f H %.3f  WB %.3f  tracks %.3f/%.3f  %zu tris  %zu parts\n", ci, cb.origin.x, cb.origin.z, ref.name,
                    kStates[static_cast<int>(cb.state)], cb.length, cb.width, cb.height, cb.wheelbase, cb.trackFront, cb.trackRear, tris,
                    cb.parts.size());
        if (tris > 30000)
        {
            ++budgetFails;
            budgetD += " car" + std::to_string(ci);
        }
        // ---- normals, NaN, seeds; road spray encoding (panelSize.x = panel id + 0.9 spray)
        float sprayLow = 0.0f, sprayHigh = 0.0f;
        for (uint32_t i = cb.firstVertex; i < cb.firstVertex + cb.vertexCount; ++i)
        {
            const Vertex& v = V[i];
            glassVerts += v.material == MAT_GLASS ? 1u : 0u;
            if ((v.material == MAT_GLASS && !(v.flags & VF_VEHICLE)) || (v.flags & kWindowFlags))
            {
                if (vehFails < 1) vehD += " car" + std::to_string(ci) + " flags " + std::to_string(v.flags);
                ++vehFails;
            }
            if (v.material == MAT_PAINTED_METAL && v.panelSize.y > 0.5f)
            {
                const float id = std::floor(v.panelSize.x + 1e-4f), spray = (v.panelSize.x - id) / 0.9f;
                if (id < -1.0f || id > 7.0f || spray < -1e-3f || spray > 1.001f)
                {
                    if (sprayFails < 3) sprayD += " car" + std::to_string(ci) + " decodes to id " + std::to_string(id);
                    ++sprayFails;
                }
                if (id >= 0.0f && v.extra.x < 0.3f) sprayLow = std::max(sprayLow, spray);
                if (id >= 0.0f && v.extra.x > 1.0f) sprayHigh = std::max(sprayHigh, spray);
            }
            const float nl = std::sqrt(v.normal.x * v.normal.x + v.normal.y * v.normal.y + v.normal.z * v.normal.z);
            if (!std::isfinite(v.pos.x + v.pos.y + v.pos.z) || std::fabs(nl - 1.0f) > 0.01f)
            {
                if (nanFails < 1) nanD += " car" + std::to_string(ci);
                ++nanFails;
                break;
            }
            seeds[ci].insert(v.seed);
        }
        if (cb.hasWheels && cb.state != geo::CarState::Covered && (sprayLow < 0.4f || sprayHigh >= 0.05f))
        {
            char sb[96];
            std::snprintf(sb, sizeof(sb), " car%zu low %.2f high %.2f", ci, sprayLow, sprayHigh);
            sprayD += sb;
            ++sprayFails;
        }
        // ---- dimensions (the covered car and the wreck keep the body measurements taken before the cover / blocks)
        auto Pct = [](float m, float r) { return 100.0f * std::fabs(m - r) / r; };
        struct D { const char* n; float m, r; };
        std::vector<D> dims = {{"length", cb.length, ref.length}, {"width", cb.width, ref.width}, {"height", cb.height, ref.height}};
        if (cb.hasWheels)
        {
            dims.push_back({"wheelbase", cb.wheelbase, ref.wheelbase});
            dims.push_back({"track front", cb.trackFront, ref.trackFront});
            dims.push_back({"track rear", cb.trackRear, ref.trackRear});
        }
        // ---- parts
        std::set<uint32_t> usedV;
        std::vector<Tri> body;
        const geo::CarPart* bodyPart = nullptr;
        for (const geo::CarPart& p : cb.parts)
        {
            // winding: every corner's normal on the triangle's front side (geomtest's rule), no zero-area triangle
            int badWind = 0, degen = 0;
            for (uint32_t t = p.firstIndex; t + 2 < p.firstIndex + p.indexCount; t += 3)
            {
                const Vertex &a = V[I[t]], &bb = V[I[t + 1]], &c = V[I[t + 2]];
                const V3 cr = geo::Cross(P(bb) - P(a), P(c) - P(a));
                if (!(0.5f * geo::Length(cr) > 1e-8f))
                {
                    ++degen;
                    continue;
                }
                float worst = 1e9f;
                for (const Vertex* v : {&a, &bb, &c}) worst = std::min(worst, geo::Dot(cr, V3{v->normal.x, v->normal.y, v->normal.z}));
                if (!(worst > 0))
                {
                    if (g_verbose && badWind < 3)
                    {
                        const V3 l = F.In(P(a));
                        std::printf("      winding: %s at (%.4f %.4f %.4f) n.face %.3f\n", p.name.c_str(), l.x, l.y, l.z, worst / geo::Length(cr));
                    }
                    ++badWind;
                }
            }
            if (badWind || degen)
            {
                ++windFails;
                windD += " car" + std::to_string(ci) + ":" + p.name + "(" + std::to_string(badWind) + "/" + std::to_string(degen) + ")";
            }
            for (uint32_t i = p.firstIndex; i < p.firstIndex + p.indexCount; ++i) usedV.insert(I[i]);
            if (g_verbose) std::printf("   part %-20s %6u tris%s\n", p.name.c_str(), p.indexCount / 3, p.closed ? " (closed)" : "");
            if (p.name == "body_shell") bodyPart = &p;
            if (p.closed)
            {
                const size_t open = OpenEdges(V, I, p.firstIndex, p.indexCount, g_verbose ? &F : nullptr);
                if (open)
                {
                    ++closedFails;
                    closedD += " car" + std::to_string(ci) + ":" + p.name + "(" + std::to_string(open) + ")";
                }
            }
        }
        size_t unusedHere = 0;
        for (uint32_t i = cb.firstVertex; i < cb.firstVertex + cb.vertexCount; ++i) unusedHere += usedV.count(i) ? 0 : 1;
        if (unusedHere)
        {
            ++unusedFails;
            unusedD += " car" + std::to_string(ci) + "(" + std::to_string(unusedHere) + ")";
        }
        if (bodyPart && cb.state != geo::CarState::Covered)
            for (uint32_t t = bodyPart->firstIndex; t + 2 < bodyPart->firstIndex + bodyPart->indexCount; t += 3)
                body.push_back({F.In(P(V[I[t]])), F.In(P(V[I[t + 1]])), F.In(P(V[I[t + 2]]))});
        // ---- tyres: radius, width, contact, clearance
        for (int w = 0; w < 4 && cb.hasWheels; ++w)
        {
            const geo::CarWheel& wh = cb.wheels[w];
            const geo::CarPart* tp = nullptr;
            for (const geo::CarPart& p : cb.parts)
                if (p.name == "tyre_" + std::to_string(w)) tp = &p;
            if (!tp)
            {
                ++contactFails;
                contactD += " car" + std::to_string(ci) + ":no tyre";
                continue;
            }
            float rMax = 0, wMin = 1e9f, wMax = -1e9f, yMin = 1e9f;
            V3 low{};
            V3 top{};
            float yTop = -1e9f;
            const V3 up = cb.ay;
            for (uint32_t i = tp->firstVertex; i < tp->firstVertex + tp->vertexCount; ++i)
            {
                const V3 q = P(V[i]);
                const V3 d = q - wh.centre;
                const float along = geo::Dot(d, wh.axle);
                const V3 rad = d - wh.axle * along;
                // radius away from the flattened patch (upper half)
                if (geo::Dot(rad, up) > 0) rMax = std::max(rMax, geo::Length(rad));
                wMin = std::min(wMin, along);
                wMax = std::max(wMax, along);
                if (q.y < yMin) { yMin = q.y; low = q; }
                if (q.y > yTop) { yTop = q.y; top = q; }
            }
            if (wh.deflection < 0.016f && dims.size() < 8)
            {
                dims.push_back({"tyre radius", rMax, ref.tyreRadius});
                dims.push_back({"tyre width", wMax - wMin, ref.tyreWidth});
            }
            const float gap = yMin - wh.groundAtContact;
            if (std::fabs(gap) > 0.002f || std::fabs(wh.contact.y - wh.groundAtContact) > 0.002f)
            {
                ++contactFails;
                char buf[96];
                std::snprintf(buf, sizeof(buf), " car%zu:w%d(%.1fmm)", ci, w, gap * 1000.0f);
                contactD += buf;
            }
            if (g_verbose) std::printf("   wheel %d: lowest %.2f mm from the ground, deflection %.1f mm\n", w, gap * 1000.0f, wh.deflection * 1000.0f);
            // clearance to the body shell
            if (!body.empty())
            {
                float minD = 1e9f;
                const V3 lc = F.In(wh.centre);
                const float reach = ref.tyreRadius + 0.1f;
                std::vector<const Tri*> near;
                for (const Tri& t : body)
                {
                    const float mx = std::min({t.a.x, t.b.x, t.c.x}), Mx = std::max({t.a.x, t.b.x, t.c.x});
                    const float my = std::min({t.a.y, t.b.y, t.c.y}), My = std::max({t.a.y, t.b.y, t.c.y});
                    const float mz = std::min({t.a.z, t.b.z, t.c.z}), Mz = std::max({t.a.z, t.b.z, t.c.z});
                    if (Mx < lc.x - reach || mx > lc.x + reach || My < lc.y - reach || my > lc.y + reach || Mz < lc.z - reach ||
                        mz > lc.z + reach)
                        continue;
                    near.push_back(&t);
                }
                V3 worstQ{}, worstT{};
                Tri worstTri{};
                for (uint32_t i = tp->firstVertex; i < tp->firstVertex + tp->vertexCount; i += 2)
                {
                    const V3 q = F.In(P(V[i]));
                    for (const Tri* t : near)
                    {
                        const float dd = PointTriDist(q, *t);
                        if (dd < minD) { minD = dd; worstQ = q; worstT = (t->a + t->b + t->c) * (1.0f / 3.0f); worstTri = *t; }
                    }
                }
                if (g_verbose && minD < 0.01f)
                    std::printf("      nearest: tyre (%.3f %.3f %.3f) body tri at (%.3f %.3f %.3f)\n", worstQ.x, worstQ.y, worstQ.z, worstT.x, worstT.y, worstT.z);
                if (g_verbose && minD < 0.01f)
                    std::printf("      tri (%.4f %.4f %.4f) (%.4f %.4f %.4f) (%.4f %.4f %.4f)\n", worstTri.a.x, worstTri.a.y, worstTri.a.z, worstTri.b.x,
                                worstTri.b.y, worstTri.b.z, worstTri.c.x, worstTri.c.y, worstTri.c.z);
                // inside test for the tyre's top: count shell crossings straight up
                int cross = 0;
                const V3 tq = F.In(top);
                for (const Tri& t : body)
                    if (Ray(tq, geo::Normalize(V3{0.0137f, 1.0f, 0.0071f}), t) > 0) ++cross;
                if (minD < 0.010f || (cross % 2) == 1)
                {
                    ++clearFails;
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), " car%zu:w%d(%.1fmm%s)", ci, w, minD * 1000.0f, cross % 2 ? ",inside" : "");
                    clearD += buf;
                }
                if (g_verbose) std::printf("   wheel %d: %.1f mm from the body shell\n", w, minD * 1000.0f);
            }
        }
        for (const D& d : dims)
        {
            const float pc = Pct(d.m, d.r);
            if (g_verbose || pc > 1.0f) std::printf("   %-12s %.3f m vs %.3f m cited (%.2f %%)\n", d.n, d.m, d.r, pc);
            if (pc > 1.0f)
            {
                ++dimFails;
                dimD += std::string(" car") + std::to_string(ci) + ":" + d.n;
            }
        }
        // ---- panel gaps
        if (!body.empty())
        {
            int found = 0, expected = 0;
            for (const geo::CarGap& gp : cb.gaps)
            {
                if (gp.name == std::string("door_bottoms") || gp.name == std::string("bonnet_and_boot_sides")) continue;
                ++expected;
                const bool door = gp.name.find("door") != std::string::npos;
                std::vector<Groove> gr;
                if (door)   // side of the car at mid-door height, rays toward -z
                    gr = Scan(body, {0, 0.78f, 2.0f}, {1, 0, 0}, gp.x - 0.02f, gp.x + 0.02f, {0, 0, -1}, 0.008f);
                else        // over the top near the centreline, rays down
                    gr = Scan(body, {0, 3.0f, 0.12f}, {1, 0, 0}, gp.x - 0.02f, gp.x + 0.02f, {0, -1, 0}, 0.008f);
                bool ok = false;
                for (const Groove& g : gr)
                    if (std::fabs(g.at - gp.x) < 0.003f && g.width >= 0.003f && g.width <= 0.0055f && g.depth >= 0.008f)
                    {
                        ok = true;
                        if (g_verbose) std::printf("   gap %-17s %.1f mm wide, %.1f mm deep\n", gp.name.c_str(), g.width * 1000.0f, g.depth * 1000.0f);
                    }
                if (ok)
                    ++found;
                else
                {
                    ++gapFails;
                    gapD += std::string(" car") + std::to_string(ci) + ":" + gp.name;
                }
            }
            // door bottoms: scan up the side in the middle of the front door; bonnet sides: across the bonnet
            float xDoor = 0, xBon = 0;
            for (const geo::CarGap& gp : cb.gaps)
            {
                if (gp.name == std::string("front_door_front")) xDoor += 0.5f * gp.x;
                if (gp.name == std::string("front_door_rear")) xDoor += 0.5f * gp.x;
                if (gp.name == std::string("bonnet_front")) xBon += 0.5f * gp.x;
                if (gp.name == std::string("bonnet_rear")) xBon += 0.5f * gp.x;
            }
            std::vector<Groove> sill = Scan(body, {xDoor, 0, 2.0f}, {0, 1, 0}, 0.22f, 0.50f, {0, 0, -1}, 0.008f);
            std::vector<Groove> seam = Scan(body, {xBon, 3.0f, 0}, {0, 0, 1}, -0.80f, 0.80f, {0, -1, 0}, 0.008f);
            int sillOk = 0, seamOk = 0;
            for (const Groove& g : sill) sillOk += (g.width >= 0.003f && g.width <= 0.0065f) ? 1 : 0;
            for (const Groove& g : seam) seamOk += (g.width >= 0.003f && g.width <= 0.0065f) ? 1 : 0;
            expected += 2;
            if (sillOk >= 1) ++found; else { ++gapFails; gapD += " car" + std::to_string(ci) + ":door_bottom"; }
            if (seamOk >= 2) ++found; else { ++gapFails; gapD += " car" + std::to_string(ci) + ":bonnet_sides(" + std::to_string(seamOk) + ")"; }
            if (g_verbose) std::printf("   gaps found %d / %d\n", found, expected);
        }
    }

    // ---- cars in marked bays
    int inBays = 0;
    for (size_t ci = 0; ci < cars.size(); ++ci)
    {
        const geo::CarBuild& cb = cars[ci];
        for (const SceneGeometry::LayoutBox& lb : scene.layoutBoxes)
        {
            if (lb.kind != "parking_bay") continue;
            const float a = lb.yawDegrees * 3.14159265f / 180.0f;
            const V3 bx{std::cos(a), 0, -std::sin(a)}, bz{std::sin(a), 0, std::cos(a)};
            const V3 c{lb.center.x, cb.origin.y, lb.center.z};
            const V3 d = cb.origin - c;
            if (std::fabs(geo::Dot(d, bx)) > lb.halfExtent.x || std::fabs(geo::Dot(d, bz)) > lb.halfExtent.z) continue;
            ++inBays;
            // the car's footprint corners in the bay's frame (body frame: footMinX..footMaxX, +-footHalfZ)
            float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
            for (float fx : {cb.footMinX, cb.footMaxX})
                for (float fz : {-cb.footHalfZ, cb.footHalfZ})
                {
                    const V3 w = cb.origin + cb.ax * fx + cb.az * fz - c;
                    const float u = geo::Dot(w, bx), v = geo::Dot(w, bz);
                    lo[0] = std::min(lo[0], u); hi[0] = std::max(hi[0], u);
                    lo[1] = std::min(lo[1], v); hi[1] = std::max(hi[1], v);
                }
            const float cl[4] = {lb.halfExtent.x + lo[0], lb.halfExtent.x - hi[0], lb.halfExtent.z + lo[1], lb.halfExtent.z - hi[1]};
            const float minSide = std::min(cl[0], cl[1]), minEnd = std::min(cl[2], cl[3]);
            std::printf("   car %zu in %s: clearance ends %.2f / %.2f m, sides %.2f / %.2f m\n", ci, lb.name.c_str(), cl[2], cl[3], cl[0], cl[1]);
            if (minSide < 0.10f || minEnd < 0.10f)
            {
                ++bayFails;
                bayD += " car" + std::to_string(ci) + "@" + lb.name;
            }
        }
    }
    // ---- distinct seeds per car
    int seedFails = 0;
    for (size_t a = 0; a < cars.size(); ++a)
        for (size_t c = a + 1; c < cars.size(); ++c)
            for (float s : seeds[a])
                if (seeds[c].count(s) && s != 0.0f)
                {
                    ++seedFails;
                    break;
                }

    char tbuf[128];
    std::snprintf(tbuf, sizeof(tbuf), " (total %zu tris for %zu cars)", totalTris, cars.size());
    budgetD += tbuf;
    for (const auto& kv : trisByModel)
    {
        std::snprintf(tbuf, sizeof(tbuf), " %s avg %.0f", geo::CarRef(static_cast<geo::CarModelId>(kv.first)).name,
                      kv.second.first / std::max(1, kv.second.second));
        budgetD += tbuf;
    }
    Report("dims (1 %)", dimFails, dimD);
    Report("contact (2 mm)", contactFails, contactD);
    Report("wheel-body", clearFails, clearD);
    Report("panel gaps", gapFails, gapD);
    Report("closed shells", closedFails, closedD);
    Report("winding", windFails, windD);
    Report("unused verts", unusedFails, unusedD);
    Report("bays", bayFails, bayD + " (" + std::to_string(inBays) + " cars in marked bays)");
    Report("budget", budgetFails, budgetD);
    Report("seeds", seedFails, "");
    Report("normals", nanFails, nanD);
    Report("spray", sprayFails, sprayD);
    if (glassVerts == 0)
    {
        ++vehFails;
        vehD += " no MAT_GLASS on any car (is [street] car_clear_glass on?)";
    }
    Report("vehicle", vehFails, vehD);
    std::printf("\n");
    int failed = 0;
    for (const Result& r : g_results)
    {
        std::printf("%-15s %s%s\n", r.name.c_str(), r.fails ? "FAIL" : "pass", r.detail.c_str());
        failed += r.fails ? 1 : 0;
    }
    std::printf("\ncartest: %s (%d failing checks)\n", failed ? "FAIL" : "PASS", failed);
    return failed;
}

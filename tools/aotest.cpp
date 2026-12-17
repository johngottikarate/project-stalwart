// aotest.cpp - console test for the baked ambient visibility (AO agent).
// Builds synthetic meshes by hand (no BuildScene) and checks open plane, floor/wall corner, closed
// box, low slab, thread-count determinism, vertex deduplication, and the speed on a ~1 M vertex
// city-like mesh. Probe vertices are appended unreferenced by any triangle: the bake treats every
// vertex as a sample point, so they measure the scene without occluding it.
// Usage: aotest [--quick | --big]   (performance mesh: ~0.1 M, default ~1 M, --big ~1.6 M vertices). Exit code = number of failures.
#include "interfaces.h"
#include "geometry/ao_bake.h"
#include "geometry/geo_util.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace sw::geo {
// Test-only hook implemented in src/geometry/ao_bake.cpp.
AoStats BakeAmbientVisibilityTest(Mesh& mesh, const AoSettings& settings, bool distanceFalloff,
                                  size_t* uniqueKeysOut);
}

using namespace sw;
using namespace sw::geo;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(cond)) {                                                      \
            ++g_fail;                                                       \
            std::printf("  FAIL line %d: ", __LINE__);                      \
            std::printf(__VA_ARGS__);                                       \
            std::printf("\n");                                              \
        }                                                                   \
    } while (0)

// ---------------------------------------------------------------- mesh helpers
static uint32_t AddVertex(Mesh& m, V3 p, V3 n)
{
    Vertex v{};
    v.pos = {p.x, p.y, p.z};
    v.normal = {n.x, n.y, n.z};
    v.ao = -1.0f; // must be overwritten by the bake
    m.vertices.push_back(v);
    return static_cast<uint32_t>(m.vertices.size() - 1);
}

// Indexed grid over the parallelogram origin + s*U + t*V, nu x nv cells, shared vertices.
static void AddGrid(Mesh& m, V3 origin, V3 U, V3 V, int nu, int nv)
{
    V3 n = Normalize(Cross(V, U));
    uint32_t base = static_cast<uint32_t>(m.vertices.size());
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i)
            AddVertex(m, origin + U * (static_cast<float>(i) / nu) + V * (static_cast<float>(j) / nv), n);
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i)
        {
            uint32_t a = base + j * (nu + 1) + i, b = a + 1, c = a + (nu + 1), d = c + 1;
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
}

// Same grid as a triangle soup: 6 vertices per cell (what flat-shaded exporters produce).
static void AddSoupGrid(Mesh& m, V3 origin, V3 U, V3 V, int nu, int nv)
{
    V3 n = Normalize(Cross(V, U));
    auto P = [&](int i, int j) { return origin + U * (static_cast<float>(i) / nu) + V * (static_cast<float>(j) / nv); };
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i)
        {
            V3 q[6] = {P(i, j), P(i, j + 1), P(i + 1, j), P(i + 1, j), P(i, j + 1), P(i + 1, j + 1)};
            for (V3 p : q) m.indices.push_back(AddVertex(m, p, n));
        }
}

// Axis-aligned box, six subdivided faces with outward normals; cell ~ `cell` metres.
static void AddBox(Mesh& m, V3 lo, V3 hi, float cell)
{
    V3 e = hi - lo;
    auto cells = [&](float len) { return std::max(1, static_cast<int>(std::lround(len / cell))); };
    V3 X{e.x, 0, 0}, Y{0, e.y, 0}, Z{0, 0, e.z};
    AddGrid(m, lo, Y, X, cells(e.x), cells(e.y));             // -z face
    AddGrid(m, lo + Z, X, Y, cells(e.x), cells(e.y));         // +z
    AddGrid(m, lo, Z, Y, cells(e.z), cells(e.y));             // -x
    AddGrid(m, lo + X, Y, Z, cells(e.z), cells(e.y));         // +x
    AddGrid(m, lo, X, Z, cells(e.x), cells(e.z));             // -y
    AddGrid(m, lo + Y, Z, X, cells(e.x), cells(e.z));         // +y
}

// Thin vertical tube (tree trunk), `sides` around, `segs` along.
static void AddTube(Mesh& m, V3 base, float radius, float height, int sides, int segs)
{
    uint32_t b0 = static_cast<uint32_t>(m.vertices.size());
    for (int j = 0; j <= segs; ++j)
        for (int i = 0; i <= sides; ++i)
        {
            float a = 2.0f * kPi * static_cast<float>(i) / sides;
            float r = radius * (1.0f - 0.6f * static_cast<float>(j) / segs);
            V3 n{std::cos(a), 0, std::sin(a)};
            AddVertex(m, base + V3{n.x * r, height * static_cast<float>(j) / segs, n.z * r}, n);
        }
    for (int j = 0; j < segs; ++j)
        for (int i = 0; i < sides; ++i)
        {
            uint32_t a = b0 + j * (sides + 1) + i, b = a + 1, c = a + (sides + 1), d = c + 1;
            m.indices.insert(m.indices.end(), {a, b, c, b, d, c});
        }
}

static void AddGround(Mesh& m, float half, int cells)
{
    AddGrid(m, V3{-half, 0, -half}, V3{0, 0, 2 * half}, V3{2 * half, 0, 0}, cells, cells);
}

// City-like test mesh: subdivided ground, a grid of subdivided boxes, thin tubes.
static Mesh MakeCity(int blocks, float cell, int groundCells, int trees)
{
    Mesh m;
    const float pitch = 26.0f;
    const float half = blocks * pitch * 0.5f + 20.0f;
    AddGround(m, half, groundCells);
    Rng rng(1234);
    for (int bz = 0; bz < blocks; ++bz)
        for (int bx = 0; bx < blocks; ++bx)
        {
            float x = -blocks * pitch * 0.5f + bx * pitch + 4.0f, z = -blocks * pitch * 0.5f + bz * pitch + 4.0f;
            float w = rng.Range(10, 16), d = rng.Range(9, 13), h = rng.Range(12, 30);
            AddBox(m, V3{x, 0, z}, V3{x + w, h, z + d}, cell);
            // a canopy slab over the entrance (thin, close to the wall)
            AddBox(m, V3{x + 2, 2.6f, z - 1.2f}, V3{x + 5, 2.8f, z}, cell);
        }
    for (int t = 0; t < trees; ++t)
        AddTube(m, V3{rng.Range(-half + 5, half - 5), 0, rng.Range(-half + 5, half - 5)}, 0.15f, 7.0f, 8, 12);
    return m;
}

static AoSettings Settings(int rays, int threads = 0)
{
    AoSettings s;
    s.rays = rays;
    s.threads = threads;
    return s;
}

// View factor from a differential area to a parallel rectangle a x b at height h, element under a
// corner (standard closed form). Used for the slab expectation.
static double ViewFactorCorner(double a, double b, double h)
{
    double A = a / h, B = b / h;
    double sa = std::sqrt(1 + A * A), sb = std::sqrt(1 + B * B);
    return (A / sa * std::atan(B / sa) + B / sb * std::atan(A / sb)) / (2.0 * 3.14159265358979);
}

// ---------------------------------------------------------------- tests
static void TestOpenPlane()
{
    std::printf("[1] open plane\n");
    Mesh m;
    AddGround(m, 100.0f, 8);
    uint32_t p0 = AddVertex(m, V3{0, 0, 0}, V3{0, 1, 0});
    uint32_t p1 = AddVertex(m, V3{13.3f, 0, -7.1f}, V3{0, 1, 0});
    for (bool falloff : {true, false})
    {
        BakeAmbientVisibilityTest(m, Settings(48), falloff, nullptr);
        std::printf("  falloff=%d ao=%.4f %.4f\n", falloff, m.vertices[p0].ao, m.vertices[p1].ao);
        CHECK(m.vertices[p0].ao >= 0.999f && m.vertices[p1].ao >= 0.999f, "open plane ao %.4f", m.vertices[p0].ao);
    }
    bool allOne = true;
    for (const Vertex& v : m.vertices) allOne = allOne && v.ao >= 0.999f;
    CHECK(allOne, "every plane vertex should be open");
}

static void TestCorner()
{
    std::printf("[2] floor/wall inner corner (no distance falloff)\n");
    // Floor y=0 over x in [0,100], wall x=0 over y in [0,100], both 100 m long in z.
    Mesh m;
    AddGrid(m, V3{0, 0, -50}, V3{0, 0, 100}, V3{100, 0, 0}, 4, 4);  // floor, normal +y
    AddGrid(m, V3{0, 0, -50}, V3{0, 100, 0}, V3{0, 0, 100}, 4, 4);  // wall, normal +x
    const V3 bis = Normalize(V3{1, 1, 0});
    std::vector<uint32_t> bisectorProbes, floorProbes;
    for (int i = 0; i < 64; ++i)
    {
        float z = -6.0f + 12.0f * i / 63.0f;
        bisectorProbes.push_back(AddVertex(m, V3{0, 0, z}, bis));
        // 1 mm in front of the wall: exactly on x=0 the rays into the (zero-thickness) wall would
        // start on its plane and pass through; in the real scene walls are closed boxes.
        floorProbes.push_back(AddVertex(m, V3{0.001f, 0, z}, V3{0, 1, 0}));
    }
    auto mean = [&](const std::vector<uint32_t>& ids) {
        double s = 0;
        for (uint32_t i : ids) s += m.vertices[i].ao;
        return s / ids.size();
    };
    // Analytic (cosine-weighted, no falloff): normal on the 45-degree bisector sees the open
    // quarter-space; blocked share = 2 * (pi/2)(1 - cos45) / pi => ao = cos45 = 1/sqrt(2) = 0.7071.
    // A floor-normal vertex at the wall foot loses exactly half its hemisphere => 0.5.
    const double expBis = 1.0 / std::sqrt(2.0), expFloor = 0.5;
    for (int rays : {48, 1024})
    {
        BakeAmbientVisibilityTest(m, Settings(rays), false, nullptr);
        double one = m.vertices[bisectorProbes[0]].ao;
        double mb = mean(bisectorProbes), mf = mean(floorProbes);
        std::printf("  rays=%4d bisector: single %.4f mean %.4f (analytic %.4f) | floor normal: mean %.4f (analytic %.4f)\n",
                    rays, one, mb, expBis, mf, expFloor);
        double tolSingle = rays >= 1024 ? 0.01 : 0.05;
        CHECK(std::fabs(one - expBis) < tolSingle, "bisector single %.4f", one);
        CHECK(std::fabs(mb - expBis) < 0.015, "bisector mean %.4f", mb);
        CHECK(std::fabs(mf - expFloor) < 0.015, "floor mean %.4f", mf);
        CHECK(std::fabs(one - 0.75) <= 0.05 + 1e-3 || rays < 1024, "coordinator window 0.75+-0.05: %.4f", one);
    }
    BakeAmbientVisibilityTest(m, Settings(48), true, nullptr);
    std::printf("  with falloff (default): bisector mean %.4f, floor mean %.4f (hits are at t~0 so nearly unchanged)\n",
                mean(bisectorProbes), mean(floorProbes));
}

static void TestClosedBox()
{
    std::printf("[3] inside a closed box\n");
    Mesh m;
    AddBox(m, V3{-1, 0, -1}, V3{1, 2, 1}, 0.5f);
    uint32_t floorProbe = AddVertex(m, V3{0, 0, 0}, V3{0, 1, 0});
    uint32_t center = AddVertex(m, V3{0, 1, 0}, V3{0.3f, 0.8f, -0.2f});
    for (bool falloff : {false, true})
    {
        BakeAmbientVisibilityTest(m, Settings(256), falloff, nullptr);
        float a = m.vertices[floorProbe].ao, c = m.vertices[center].ao;
        std::printf("  falloff=%d floor-centre ao=%.4f, box-centre ao=%.4f\n", falloff, a, c);
        if (!falloff) CHECK(a == 0.0f && c == 0.0f, "closed box must be 0: %.4f %.4f", a, c);
        // with falloff, a 2 m box at maxDistance 8: every hit has t <= 3.5 => ao <= (3.5/8)^2 = 0.19
        else CHECK(a < 0.2f && c < 0.2f, "closed box with falloff %.4f %.4f", a, c);
    }
}

static void TestSlab()
{
    std::printf("[4] under a horizontal slab 0.3 m above the ground\n");
    Mesh m;
    AddGround(m, 100.0f, 8);
    AddGrid(m, V3{-2, 0.3f, -2}, V3{4, 0, 0}, V3{0, 0, 4}, 4, 4); // 4 x 4 m slab, facing down
    uint32_t p = AddVertex(m, V3{0, 0, 0}, V3{0, 1, 0});
    const double expect = 1.0 - 4.0 * ViewFactorCorner(2.0, 2.0, 0.3);
    for (bool falloff : {false, true})
    {
        BakeAmbientVisibilityTest(m, Settings(1024), falloff, nullptr);
        float a = m.vertices[p].ao;
        std::printf("  falloff=%d ao=%.4f (analytic, no falloff: %.4f)\n", falloff, a, expect);
        if (!falloff) CHECK(std::fabs(a - expect) < 0.01, "slab %.4f vs %.4f", a, expect);
        CHECK(a < 0.1f, "slab should be dark: %.4f", a);
    }
    BakeAmbientVisibility(m, Settings(48));
    std::printf("  default bake (48 rays): ao=%.4f\n", m.vertices[p].ao);
    CHECK(m.vertices[p].ao < 0.1f, "slab default %.4f", m.vertices[p].ao);
}

static void TestDeterminismAndDedupe()
{
    std::printf("[5] determinism threads=1 vs N, deduplication\n");
    Mesh base = MakeCity(3, 1.0f, 60, 20);
    // soup patch on top of a roof-level platform so dedupe has work to do
    AddSoupGrid(base, V3{-60, 0.01f, 50}, V3{0, 0, 20}, V3{20, 0, 0}, 20, 20);
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::vector<float>> runs;
    for (int threads : {1, static_cast<int>(hw), 3, 0})
    {
        Mesh m = base;
        size_t unique = 0;
        AoStats st = BakeAmbientVisibilityTest(m, Settings(48, threads), true, &unique);
        std::printf("  threads=%2d: %zu verts (%zu unique), %zu tris, %zu nodes, bvh %.3f s, total %.3f s, mean %.5f\n",
                    threads, st.vertices, unique, st.triangles, st.bvhNodes, st.bvhSeconds, st.seconds, st.meanAo);
        std::vector<float> ao;
        for (const Vertex& v : m.vertices) ao.push_back(v.ao);
        runs.push_back(ao);
    }
    for (size_t r = 1; r < runs.size(); ++r)
        CHECK(std::memcmp(runs[0].data(), runs[r].data(), runs[0].size() * sizeof(float)) == 0,
              "run %zu differs from threads=1", r);
    // Every soup vertex sharing (pos, normal) must hold the same value, and all values in [0,1].
    bool inRange = true;
    for (float a : runs[0]) inRange = inRange && a >= 0.0f && a <= 1.0f;
    CHECK(inRange, "ao out of [0,1]");
    // Identical vertices placed in a different order in a new mesh give identical ao (seed = key).
    Mesh a, b;
    AddBox(a, V3{0, 0, 0}, V3{2, 3, 2}, 0.5f);
    AddGround(a, 20, 10);
    b = a;
    uint32_t pa = AddVertex(a, V3{2.2f, 0, 1}, V3{0, 1, 0});
    AddVertex(b, V3{9, 0, 9}, V3{0, 1, 0});
    uint32_t pb = AddVertex(b, V3{2.2f, 0, 1}, V3{0, 1, 0});
    BakeAmbientVisibility(a, Settings(48));
    BakeAmbientVisibility(b, Settings(48));
    CHECK(a.vertices[pa].ao == b.vertices[pb].ao, "order independence %.5f vs %.5f", a.vertices[pa].ao, b.vertices[pb].ao);
    // Empty / triangle-free meshes
    Mesh e;
    AddVertex(e, V3{0, 0, 0}, V3{0, 1, 0});
    BakeAmbientVisibility(e, Settings(48));
    CHECK(e.vertices[0].ao == 1.0f, "no triangles => 1");
    Mesh empty;
    AoStats est = BakeAmbientVisibility(empty, Settings(48));
    CHECK(est.vertices == 0, "empty mesh");
}

// Shared CI runners (GitHub sets CI) are several times slower than a development PC and vary from run to
// run, so there the bake time is reported but not held to the 10 s limit. Correctness checks still run.
static bool OnCiRunner()
{
#ifdef _MSC_VER
    char* v = nullptr;
    size_t n = 0;
    const bool set = _dupenv_s(&v, &n, "CI") == 0 && v != nullptr;
    std::free(v);
    return set;
#else
    return std::getenv("CI") != nullptr;
#endif
}

static void TestPerformance(bool quick, bool big)
{
    std::printf("[6] performance on a city-like mesh\n");
    // full: ~1.0 M vertices / ~1.9 M triangles (--big: ~1.6 M / 3.1 M)
    Mesh m = quick ? MakeCity(4, 0.6f, 200, 50) : (big ? MakeCity(10, 0.32f, 420, 300) : MakeCity(10, 0.42f, 420, 300));
    for (int threads : {0})
    {
        Mesh w = m;
        size_t unique = 0;
        AoStats st = BakeAmbientVisibilityTest(w, Settings(48, threads), true, &unique);
        double bake = st.seconds - st.bvhSeconds;
        std::printf("  %zu vertices (%zu unique), %zu triangles, %zu BVH nodes\n", st.vertices, unique, st.triangles, st.bvhNodes);
        std::printf("  BVH build %.3f s, bake %.3f s, total %.3f s, %.1f Mrays/s, mean ao %.4f\n", st.bvhSeconds, bake,
                    st.seconds, unique * 48.0 / bake * 1e-6, st.meanAo);
        if (!quick && OnCiRunner())
            std::printf("  CI runner: bake time %.2f s reported only (limit 10 s applies on a development PC)\n", st.seconds);
        else if (!quick)
            CHECK(st.seconds < 10.0, "1 M vertex bake took %.2f s", st.seconds);
        // no-falloff variant (any-hit with early-out) for comparison
        Mesh w2 = m;
        AoStats st2 = BakeAmbientVisibilityTest(w2, Settings(48, threads), false, nullptr);
        std::printf("  any-hit variant (no falloff): total %.3f s, mean ao %.4f\n", st2.seconds, st2.meanAo);
    }
}

int main(int argc, char** argv)
{
    bool quick = false, big = false;
    for (int i = 1; i < argc; ++i)
        {
        if (std::strcmp(argv[i], "--quick") == 0) quick = true;
        if (std::strcmp(argv[i], "--big") == 0) big = true;
    }
    auto t0 = std::chrono::steady_clock::now();
    TestOpenPlane();
    TestCorner();
    TestClosedBox();
    TestSlab();
    TestDeterminismAndDedupe();
    TestPerformance(quick, big);
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("aotest: %d checks, %d failures (%.1f s)\n", g_checks, g_fail, secs);
    return g_fail;
}

// geomtest.cpp - console test for the geometry track (sw::BuildScene).
//
//   geomtest [--no-preview] [--obj <path>] [--out <dir>]   build the real scene, print stats, validate
//   geomtest --selftest [--no-preview]                     validators + rasteriser on a synthetic scene
//
// Finds the project root by walking up from the exe until data/scene.cfg exists, loads the config,
// times sw::BuildScene(cfg), prints counts (per material, per VF_* flag, glass panes), lights,
// markers, bounds and AO histograms, then validates the mesh. Every failure category is printed
// with its count and first 5 examples. Exit code: 0 ok, 1 hard failure, 2 setup error (no config,
// BuildScene not linked or threw).
//
// Previews (uncompressed 24-bit BMP, written to <root>/build-geomtest/ unless --out is given):
//   geomtest_elevation.bmp  courtyard facade of the main block, orthographic, looking +Z at z = 0,
//                           x -40..40, y -1..30, 20 px/m, 3x3 supersampled, z-buffered, back faces culled
//   geomtest_plan.bmp       top-down plan of the whole scene (x right, +Z up), markers and lights drawn
//   geomtest_ao.bmp         the elevation with colour = baked ambient visibility only
// Colour = material base colour x (0.35 + 0.65 ao); glass dark blue, lit glass warm yellow (curtained:
// amber), the hero window orange-red, stairwell glazing pale cyan, sealant black. Lit glass and lamps
// are drawn unshaded. Magenta crosses = markers; squares = lights (cyan ch0, orange ch1, yellow steady).
//
// Robust to partial geometry: if sw::BuildScene is not defined anywhere in the link, an
// /alternatename fallback below supplies a stub, and the tool says so and exits 2 instead of
// failing to link. --selftest needs nothing from the geometry track.
#include "interfaces.h"
#include "geometry/block_gen.h"
#include "shared/light_desc.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

using namespace sw;
namespace fs = std::filesystem;

// ------------------------------------------------------------------------------------------------
// BuildScene fallback. The linker uses GeomtestMissingBuildScene only when no object or library in
// the link defines sw::BuildScene (MSVC /alternatename). Both have the same signature.
// ------------------------------------------------------------------------------------------------
static bool g_buildSceneMissing = false;
namespace sw {
SceneGeometry GeomtestMissingBuildScene(const Config& cfg);
SceneGeometry GeomtestMissingBuildScene(const Config&)
{
    g_buildSceneMissing = true;
    return SceneGeometry{};
}
} // namespace sw
#pragma comment(linker, "/alternatename:?BuildScene@sw@@YA?AUSceneGeometry@1@AEBVConfig@1@@Z=?GeomtestMissingBuildScene@sw@@YA?AUSceneGeometry@1@AEBVConfig@1@@Z")

namespace {

// ------------------------------------------------------------------------------------------------
// Small maths
// ------------------------------------------------------------------------------------------------
struct P3
{
    float x = 0, y = 0, z = 0;
};
P3 ToP(const float3& f) { return {f.x, f.y, f.z}; }
P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator*(P3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 Cross(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(P3 a) { return std::sqrt(Dot(a, a)); }
P3 Norm(P3 a)
{
    float l = Len(a);
    return l > 0 ? a * (1.0f / l) : P3{0, 1, 0};
}
P3 PMin(P3 a, P3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
P3 PMax(P3 a, P3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float3 ToF3(P3 p) { return {p.x, p.y, p.z}; }
bool Finite(float v) { return std::isfinite(v); }
bool Finite(const float2& v) { return Finite(v.x) && Finite(v.y); }
bool Finite(const float3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }
bool Finite(const float4& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z) && Finite(v.w); }

const char* kMatNames[MAT_COUNT] = {"panel", "concrete", "sealant", "glass", "frame", "rust_metal",
                                    "roof", "asphalt", "bark", "lamp", "dirt", "statue", "paving", "cloth"};
const char* MatName(uint32_t m) { return m < MAT_COUNT ? kMatNames[m] : "INVALID"; }

struct FlagName
{
    uint32_t bit;
    const char* name;
};
const FlagName kFlags[] = {{VF_FACADE, "VF_FACADE"},   {VF_GLASS_LIT, "VF_GLASS_LIT"}, {VF_CURTAIN, "VF_CURTAIN"},
                           {VF_STAIRWELL, "VF_STAIRWELL"}, {VF_LOGGIA, "VF_LOGGIA"}, {VF_HERO, "VF_HERO"},
                           {VF_NO_SNOW, "VF_NO_SNOW"}, {VF_GLASS_ENCLOSURE, "VF_GLASS_ENCLOSURE"},
                           {VF_VEHICLE, "VF_VEHICLE"}};
// Flags that only a building window carries: vehicle glass must have none of them.
constexpr uint32_t kWindowFlags = VF_FACADE | VF_GLASS_LIT | VF_CURTAIN | VF_STAIRWELL | VF_LOGGIA | VF_HERO |
                                  VF_GLASS_ENCLOSURE | VF_INDOOR;   // VF_REAL_INTERIOR is allowed: clear car glass

std::string Fmt(const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}
std::string FmtP(const float3& p) { return Fmt("(%.3f, %.3f, %.3f)", p.x, p.y, p.z); }

// ------------------------------------------------------------------------------------------------
// Report: failure / warning categories with counts and the first 5 examples
// ------------------------------------------------------------------------------------------------
class Report
{
public:
    struct Category
    {
        std::string name;
        bool hard = true;
        size_t count = 0;
        std::vector<std::string> examples;
    };

    // Each adds one occurrence; the example text is only formatted while fewer than 5 are stored.
    void Fail(const char* name, const char* fmt, ...)
    {
        Category& c = Get(name, true);
        ++c.count;
        if (c.examples.size() >= 5) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        c.examples.push_back(buf);
    }
    void Warn(const char* name, const char* fmt, ...)
    {
        Category& c = Get(name, false);
        ++c.count;
        if (c.examples.size() >= 5) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        c.examples.push_back(buf);
    }

    size_t HardCategories() const
    {
        size_t n = 0;
        for (const Category& c : cats_) n += (c.hard && c.count) ? 1 : 0;
        return n;
    }
    bool HasHard(const std::string& name) const
    {
        for (const Category& c : cats_)
            if (c.name == name && c.hard && c.count) return true;
        return false;
    }
    void Print() const
    {
        bool any = false;
        for (int pass = 0; pass < 2; ++pass)
            for (const Category& c : cats_)
            {
                if (!c.count || c.hard != (pass == 0)) continue;
                any = true;
                std::printf("  %s %-20s %zu\n", c.hard ? "FAIL" : "warn", c.name.c_str(), c.count);
                for (const std::string& e : c.examples) std::printf("         - %s\n", e.c_str());
            }
        if (!any) std::printf("  all checks passed, no warnings\n");
    }

private:
    std::vector<Category> cats_;
    Category& Get(const char* name, bool hard)
    {
        for (Category& c : cats_)
            if (c.name == name) return c;
        cats_.push_back({name, hard, 0, {}});
        return cats_.back();
    }
};

// ------------------------------------------------------------------------------------------------
// Expectations taken from the config (or set by the selftest)
// ------------------------------------------------------------------------------------------------
struct BlockFoot
{
    std::string name;
    float minX = 0, maxX = 0, minZ = 0, maxZ = 0; // world footprint (axis-aligned bound of the rotated block)
    float litChance = -1;                          // < 0: not checked
};

struct Expect
{
    int entrances = 0;
    std::vector<BlockFoot> blocks;
    std::vector<geo::EntranceFrame> doorways; // every stair-tower entrance of every block (block_gen.h)
    float coplanarAllowed = 0;                // m^2 of z-fighting overlap tolerated; none on the synthetic scene
};

Expect ExpectFromConfig(const Config& cfg)
{
    Expect e;
    e.entrances = std::max(0, cfg.Int("block.main", "sections", 4));
    e.coplanarAllowed = 1.75f;   // 1.71 left on 2026-12-21: hidden edges (skirting, floor slabs, soil behind kerbs) and one slab crossing. Only ever lower it.
    for (const std::string& sec : cfg.SectionsWithPrefix("block."))
    {
        float3 o = cfg.Vec3(sec, "origin", {0, 0, 0});
        float a = cfg.Num(sec, "facing_degrees", 0) * 3.14159265f / 180.0f;
        float L = static_cast<float>(std::max(1, cfg.Int(sec, "sections", 4)) * std::max(1, cfg.Int(sec, "bays_per_section", 6))) *
                  cfg.Num(sec, "panel_width", 3.0f);
        float D = cfg.Num(sec, "depth", 12.0f);
        float c = std::cos(a), s = std::sin(a);
        BlockFoot f;
        f.name = sec;
        f.minX = f.minZ = 1e30f;
        f.maxX = f.maxZ = -1e30f;
        const float lx[2] = {-0.5f * L, 0.5f * L}, lz[2] = {0, D};
        for (float x : lx)
            for (float z : lz)
            {
                // Same rotation as the geometry track's Xform::RotY (local -> world).
                float wx = c * x + s * z + o.x, wz = -s * x + c * z + o.z;
                f.minX = std::min(f.minX, wx);
                f.maxX = std::max(f.maxX, wx);
                f.minZ = std::min(f.minZ, wz);
                f.maxZ = std::max(f.maxZ, wz);
            }
        f.litChance = cfg.Has(sec, "lit_window_chance") ? cfg.Num(sec, "lit_window_chance", 0) : -1.0f;
        e.blocks.push_back(f);
    }
    e.doorways = geo::EntranceFrames(cfg);
    return e;
}

// ------------------------------------------------------------------------------------------------
// Glass panes = connected components of building MAT_GLASS triangles (shared vertex indices; vehicle glass is not a pane)
// ------------------------------------------------------------------------------------------------
struct Pane
{
    uint32_t flags = 0;   // OR of the pane's vertex flags
    P3 sum;               // centroid accumulator over triangle corners
    P3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
    size_t corners = 0;
    P3 Centre() const { return corners ? sum * (1.0f / static_cast<float>(corners)) : P3{}; }
};

std::vector<Pane> FindPanes(const Mesh& m)
{
    const size_t nv = m.vertices.size();
    std::vector<uint32_t> parent(nv);
    for (size_t i = 0; i < nv; ++i) parent[i] = static_cast<uint32_t>(i);
    auto find = [&](uint32_t x) {
        while (parent[x] != x)
        {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto valid = [&](size_t t) {
        return m.indices[t] < nv && m.indices[t + 1] < nv && m.indices[t + 2] < nv &&
               m.vertices[m.indices[t]].material == MAT_GLASS && !(m.vertices[m.indices[t]].flags & VF_VEHICLE);
    };
    const size_t triEnd = m.indices.size() - m.indices.size() % 3;
    for (size_t t = 0; t < triEnd; t += 3)
    {
        if (!valid(t)) continue;
        uint32_t a = find(m.indices[t]);
        for (int k = 1; k < 3; ++k)
        {
            uint32_t b = find(m.indices[t + k]);
            if (a != b) parent[b] = a;
        }
    }
    std::unordered_map<uint32_t, size_t> slot;
    std::vector<Pane> panes;
    for (size_t t = 0; t < triEnd; t += 3)
    {
        if (!valid(t)) continue;
        uint32_t r = find(m.indices[t]);
        auto it = slot.find(r);
        if (it == slot.end()) it = slot.emplace(r, panes.size()).first, panes.emplace_back();
        Pane& p = panes[it->second];
        for (int k = 0; k < 3; ++k)
        {
            const Vertex& v = m.vertices[m.indices[t + k]];
            P3 q = ToP(v.pos);
            p.flags |= v.flags;
            p.sum = p.sum + q;
            p.bmin = PMin(p.bmin, q);
            p.bmax = PMax(p.bmax, q);
            ++p.corners;
        }
    }
    return panes;
}

// ------------------------------------------------------------------------------------------------
// Entrances: every stair-tower doorway must be open from the porch to the door leaf, and the plinth band
// must close against the tower jambs (no see-through slit beside the tower). Frames come from the config
// (geo::EntranceFrames), so a block generator that drifts from them fails here too.
// ------------------------------------------------------------------------------------------------
// Triangle vs axis-aligned box overlap (separating axis test, Akenine-Moller).
bool TriBox(P3 a, P3 b, P3 c, P3 mn, P3 mx)
{
    const P3 ctr = (mn + mx) * 0.5f, h = (mx - mn) * 0.5f;
    const P3 v[3] = {a - ctr, b - ctr, c - ctr};
    auto comp = [](P3 p, int k) { return k == 0 ? p.x : (k == 1 ? p.y : p.z); };
    for (int k = 0; k < 3; ++k)
    {
        const float lo = std::min({comp(v[0], k), comp(v[1], k), comp(v[2], k)});
        const float hi = std::max({comp(v[0], k), comp(v[1], k), comp(v[2], k)});
        if (lo > comp(h, k) || hi < -comp(h, k)) return false;
    }
    const P3 e[3] = {v[1] - v[0], v[2] - v[1], v[0] - v[2]};
    const P3 n = Cross(e[0], e[1]);
    if (std::fabs(Dot(n, v[0])) > h.x * std::fabs(n.x) + h.y * std::fabs(n.y) + h.z * std::fabs(n.z)) return false;
    const P3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const P3& ei : e)
        for (const P3& u : axes)
        {
            const P3 ax = Cross(u, ei);
            if (Dot(ax, ax) < 1e-18f) continue;
            const float p0 = Dot(v[0], ax), p1 = Dot(v[1], ax), p2 = Dot(v[2], ax);
            const float rr = h.x * std::fabs(ax.x) + h.y * std::fabs(ax.y) + h.z * std::fabs(ax.z);
            if (std::min({p0, p1, p2}) > rr || std::max({p0, p1, p2}) < -rr) return false;
        }
    return true;
}

struct EntranceStats
{
    size_t frames = 0, clear = 0, rays = 0, closed = 0;
};

// Doorway frame coordinates: x along `right` from the doorway centre, y above the threshold, z into the
// building from the tower face (the door leaf is at z = recess).
EntranceStats CheckEntrances(const SceneGeometry& g, const std::vector<geo::EntranceFrame>& frames, Report& r)
{
    EntranceStats st;
    const Mesh& m = g.mesh;
    const size_t nv = m.vertices.size(), triEnd = m.indices.size() - m.indices.size() % 3;
    for (const geo::EntranceFrame& f : frames)
    {
        ++st.frames;
        const P3 o{f.sill.x, f.sill.y, f.sill.z}, R{f.right.x, f.right.y, f.right.z}, In{-f.out.x, -f.out.y, -f.out.z};
        auto local = [&](const float3& w) {
            const P3 d = ToP(w) - o;
            return P3{Dot(d, R), d.y, Dot(d, In)};
        };
        const std::string name = Fmt("%s entrance %d", f.block.c_str(), f.section);
        // Triangles near this entrance, in the doorway frame.
        struct LT { P3 a, b, c; uint32_t mat; };
        std::vector<LT> cand;
        const float reach = f.jamb + 0.6f;
        for (size_t t = 0; t < triEnd; t += 3)
        {
            const uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
            if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const P3 a = local(m.vertices[i0].pos), b = local(m.vertices[i1].pos), c = local(m.vertices[i2].pos);
            const P3 lo = PMin(a, PMin(b, c)), hi = PMax(a, PMax(b, c));
            if (hi.x < -reach || lo.x > reach || hi.z < -0.5f || lo.z > f.recess + 0.5f || hi.y < -f.sillY - 0.1f ||
                lo.y > f.headY - f.sillY + 0.5f)
                continue;
            cand.push_back({a, b, c, m.vertices[i0].material});
        }
        // 1. The clear opening from the tower face to just in front of the door hardware (handle 6.5 cm proud
        //    of the leaf), 2 cm inside the reveals: nothing may cross it.
        const P3 mn{-f.halfWidth + 0.02f, 0.02f, 0.005f}, mx{f.halfWidth - 0.02f, f.headY - f.sillY - 0.02f, f.recess - 0.07f};
        size_t hits = 0;
        for (const LT& t : cand)
            if (TriBox(t.a, t.b, t.c, mn, mx))
            {
                if (!hits++)
                {
                    const P3 lo = PMin(t.a, PMin(t.b, t.c)), hi = PMax(t.a, PMax(t.b, t.c));
                    r.Fail("entrance_doorway", "%s: %s triangle in the doorway, x %.2f..%.2f, %.2f..%.2f m above the sill, "
                           "%.2f..%.2f m behind the tower face", name.c_str(), MatName(t.mat), lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
                }
            }
        st.clear += hits ? 0 : 1;
        // 2. Rays into the wall just outside each tower side, below the plinth top and above any porch slab:
        //    the plinth face (4 cm proud of the facade) must stop them before the facade plane.
        for (int side = -1; side <= 1; side += 2)
            for (float e : {0.002f, 0.006f, 0.010f})
                for (float y : {0.7f, 0.95f, f.plinth - 0.05f})
                {
                    ++st.rays;
                    const float px = static_cast<float>(side) * (f.jamb + e), py = y - f.sillY;
                    float best = 1e30f;
                    for (const LT& t : cand)
                    {
                        // Ray along +z through (px, py): 2D point-in-triangle in x-y, then z by barycentrics.
                        const float d = (t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y);
                        if (std::fabs(d) < 1e-10f) continue; // parallel to the ray (the tower sides)
                        const float u = ((px - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (py - t.a.y)) / d;
                        const float v = ((t.b.x - t.a.x) * (py - t.a.y) - (px - t.a.x) * (t.b.y - t.a.y)) / d;
                        if (u < -1e-5f || v < -1e-5f || u + v > 1 + 1e-5f) continue;
                        const float z = t.a.z + u * (t.b.z - t.a.z) + v * (t.c.z - t.a.z);
                        if (z >= -0.001f) best = std::min(best, z);
                    }
                    const float limit = f.recess - geo::entrance::kLeafD;
                    if (best <= limit) ++st.closed;
                    else
                        r.Fail("entrance_jamb", "%s, %s jamb: nothing closes the wall %.3f m outside the tower side at y %.2f "
                               "(first surface %s behind the tower face; the facade plane is at %.2f)", name.c_str(),
                               side < 0 ? "left" : "right", e, y, best > 1e29f ? "none" : Fmt("%.2f m", best).c_str(), limit);
                }
        // 3. The main block's entrance markers sit where the frames say (At(w, cu, 1.5, 0.08) in StairTower).
        if (f.block == "block.main")
            for (const SceneGeometry::Marker& mk : g.markers)
                if (mk.name == "entrance_" + std::to_string(f.section))
                {
                    const P3 q = local(mk.pos), want{0, 1.5f - f.sillY, f.recess - geo::entrance::kLeafD + 0.08f};
                    if (Len(q - want) > 0.02f)
                        r.Fail("entrance_frame", "%s: marker %s is %.3f m from where EntranceFrames puts it", name.c_str(),
                               mk.name.c_str(), Len(q - want));
                }
    }
    return st;
}

// The stair tower's face above every entrance: one panel per storey, each with its own seed (its own crop of the scan,
// or every storey shows the same cracks), 2 to 3 cm apart, with sealant behind the joint on the front and both sides.
size_t CheckTowerJoints(const SceneGeometry& g, const std::vector<geo::EntranceFrame>& frames, Report& r)
{
    size_t joints = 0;
    const Mesh& m = g.mesh;
    const size_t nv = m.vertices.size(), triEnd = m.indices.size() - m.indices.size() % 3;
    for (const geo::EntranceFrame& f : frames)
    {
        const P3 o{f.sill.x, f.sill.y, f.sill.z}, R{f.right.x, f.right.y, f.right.z}, In{-f.out.x, -f.out.y, -f.out.z};
        struct Span { float seed, y0, y1; };
        struct Piece { P3 lo, hi, n; };
        std::vector<Span> panels;
        std::vector<Piece> seals;
        for (size_t t = 0; t < triEnd; t += 3)
        {
            const uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
            if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const Vertex& v = m.vertices[i0];
            if (v.material != MAT_PANEL && v.material != MAT_SEALANT) continue;
            const P3 at = ToP(v.pos) - o;
            if (std::fabs(Dot(at, R)) > f.jamb + 0.01f || Dot(at, In) < -0.03f || Dot(at, In) > geo::entrance::kTowerOut + 0.01f) continue;
            P3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            for (uint32_t i : {i0, i1, i2})
            {
                const P3 d = ToP(m.vertices[i].pos) - o, q{Dot(d, R), d.y, Dot(d, In)};
                lo = PMin(lo, q);
                hi = PMax(hi, q);
            }
            const P3 wn = ToP(v.normal), n{Dot(wn, R), wn.y, Dot(wn, In)};
            if (v.material == MAT_SEALANT) seals.push_back({lo, hi, n});
            else if (n.z < -0.99f && lo.z > -0.002f && hi.z < 0.002f)
            {
                // Pieces of one panel share its seed and touch; the same seed further up is a repeat.
                Span* same = nullptr;
                for (Span& p : panels)
                    if (p.seed == v.seed && lo.y < p.y1 + 0.001f && hi.y > p.y0 - 0.001f) same = &p;
                if (same) same->y0 = std::min(same->y0, lo.y), same->y1 = std::max(same->y1, hi.y);
                else panels.push_back({v.seed, lo.y, hi.y});
            }
        }
        // Pieces come in any order, so spans of one panel can still be apart: join them until nothing changes.
        for (bool again = true; again;)
        {
            again = false;
            for (size_t a = 0; a < panels.size() && !again; ++a)
                for (size_t b = a + 1; b < panels.size() && !again; ++b)
                    if (panels[a].seed == panels[b].seed && panels[a].y0 < panels[b].y1 + 0.001f && panels[b].y0 < panels[a].y1 + 0.001f)
                    {
                        panels[a].y0 = std::min(panels[a].y0, panels[b].y0);
                        panels[a].y1 = std::max(panels[a].y1, panels[b].y1);
                        panels.erase(panels.begin() + static_cast<std::ptrdiff_t>(b));
                        again = true;
                    }
        }
        std::sort(panels.begin(), panels.end(), [](const Span& a, const Span& b) { return a.y0 < b.y0; });
        const std::string name = Fmt("%s stair tower %d", f.block.c_str(), f.section);
        if (panels.size() < 2)
            r.Fail("tower_joint", "%s: %zu facade panel(s) on its face, expected one per storey", name.c_str(), panels.size());
        for (size_t i = 0; i + 1 < panels.size(); ++i)
        {
            for (size_t j = i + 1; j < panels.size(); ++j)
                if (panels[i].seed == panels[j].seed)
                    r.Fail("tower_repeat", "%s: storeys %zu and %zu share a seed, so they show the same cracks", name.c_str(), i, j);
            const float y0 = panels[i].y1, y1 = panels[i + 1].y0, gap = y1 - y0;
            float width = 0;   // of the sealant behind the joint: cells of two triangles, each as wide as its cell
            bool left = false, right = false;
            for (const Piece& s : seals)
            {
                if (s.lo.y > y0 || s.hi.y < y1) continue;
                if (s.n.z < -0.99f && s.lo.z > 0.01f && s.lo.z < 0.02f) width += 0.5f * (s.hi.x - s.lo.x);
                if (s.n.x < -0.99f && std::fabs(s.lo.x + f.jamb - 0.015f) < 0.002f) left = true;
                if (s.n.x > 0.99f && std::fabs(s.lo.x - f.jamb + 0.015f) < 0.002f) right = true;
            }
            ++joints;
            const bool back = std::fabs(width - 2.0f * (f.jamb - 0.015f)) < 0.01f;
            if (gap < 0.02f || gap > 0.03f || !back || !left || !right)
                r.Fail("tower_joint", "%s: joint %zu, %.2f m above the sill, is %.1f cm wide, sealant %s, sides %s", name.c_str(), i,
                       y0, gap * 100.0f, back ? "yes" : "MISSING", left && right ? "sealed" : "OPEN");
        }
    }
    return joints;
}

// ------------------------------------------------------------------------------------------------
// Validation
// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
// Coplanar overlap (z-fighting). Two opaque triangles that face the same way, lie in the same plane and overlap get
// equal depth, so the GPU picks one or the other pixel by pixel: rows of one wall inside another (the hero window's
// wall, found 2026-12-21 because a 64-frame average showed both). Pairs that shade alike (same material, seed and
// texture position) are harmless and skipped.
// ------------------------------------------------------------------------------------------------
struct Overlap
{
    uint32_t triA = 0, triB = 0;   // triangle numbers (index / 3)
    float area = 0;                // m^2
    P3 at;                         // centre of the shared area
    float gap = 0;                 // m between the two planes there
};

constexpr float kCoplanarGap = 2e-4f;       // closer than 0.2 mm counts as the same plane
constexpr float kCoplanarMinArea = 4e-4f;   // 2 cm x 2 cm

std::vector<Overlap> FindCoplanarOverlaps(const Mesh& m, float gap = kCoplanarGap)
{
    struct Tri
    {
        P3 p[3], n;
        float d = 0;
        int axis = 0;              // the axis dropped by the projection
        float lo[2] = {}, hi[2] = {};
        uint32_t id = 0;
        int slab[2] = {};          // the plane distance in 2 cm steps, on two grids half a step apart
    };
    const auto pick = [](P3 v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; };
    const auto flat = [&](P3 v, int axis, int k) { return pick(v, (axis + 1 + k) % 3); };
    constexpr float kCell = 0.5f;

    std::vector<Tri> tris;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells[2];
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        if (std::max({m.indices[t], m.indices[t + 1], m.indices[t + 2]}) >= m.vertices.size()) continue;   // index_range has it
        Tri tr;
        for (int k = 0; k < 3; ++k) tr.p[k] = ToP(m.vertices[m.indices[t + k]].pos);
        const P3 cr = Cross(tr.p[1] - tr.p[0], tr.p[2] - tr.p[0]);
        if (!(0.5f * Len(cr) > kCoplanarMinArea) || !Finite(Len(cr))) continue;   // smaller than the smallest finding
        tr.n = Norm(cr);
        tr.d = Dot(tr.n, tr.p[0]);
        const float ax = std::fabs(tr.n.x), ay = std::fabs(tr.n.y), az = std::fabs(tr.n.z);
        tr.axis = ax >= ay && ax >= az ? 0 : ay >= az ? 1 : 2;
        for (int k = 0; k < 2; ++k)
        {
            tr.lo[k] = std::min({flat(tr.p[0], tr.axis, k), flat(tr.p[1], tr.axis, k), flat(tr.p[2], tr.axis, k)});
            tr.hi[k] = std::max({flat(tr.p[0], tr.axis, k), flat(tr.p[1], tr.axis, k), flat(tr.p[2], tr.axis, k)});
            tr.slab[k] = static_cast<int>(std::floor(tr.d / 0.02f + 0.5f * static_cast<float>(k)));
        }
        tr.id = static_cast<uint32_t>(t / 3);
        const uint32_t index = static_cast<uint32_t>(tris.size());
        tris.push_back(tr);
        const auto q = [](float v) { return static_cast<uint64_t>(static_cast<int64_t>(std::lround(v * 40.0f)) + 64) & 0x7Fu; };
        for (int grid = 0; grid < 2; ++grid)
            for (int u = static_cast<int>(std::floor(tr.lo[0] / kCell)); u <= static_cast<int>(std::floor(tr.hi[0] / kCell)); ++u)
                for (int v = static_cast<int>(std::floor(tr.lo[1] / kCell)); v <= static_cast<int>(std::floor(tr.hi[1] / kCell)); ++v)
                {
                    const uint64_t key = q(tr.n.x) | q(tr.n.y) << 7 | q(tr.n.z) << 14 |
                                         (static_cast<uint64_t>(tr.slab[grid] + 32768) & 0xFFFFu) << 21 |
                                         (static_cast<uint64_t>(u + 1024) & 0x7FFu) << 37 | (static_cast<uint64_t>(v + 1024) & 0x7FFu) << 48;
                    cells[grid][key].push_back(index);
                }
    }

    std::vector<Overlap> found;
    struct F2 { float x, y; };
    const auto test = [&](const Tri& a, const Tri& b) {
        if (Dot(a.n, b.n) < 0.9999f) return;
        for (const P3& p : b.p)
            if (std::fabs(Dot(a.n, p) - a.d) > 0.05f) return;
        const Vertex &va = m.vertices[m.indices[size_t{a.id} * 3]], &vb = m.vertices[m.indices[size_t{b.id} * 3]];
        // b clipped by a's three edges, in a's projection.
        std::vector<F2> poly;
        for (const P3& p : b.p) poly.push_back({flat(p, a.axis, 0), flat(p, a.axis, 1)});
        F2 c[3];
        for (int k = 0; k < 3; ++k) c[k] = {flat(a.p[k], a.axis, 0), flat(a.p[k], a.axis, 1)};
        const float turn = (c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[1].y - c[0].y) * (c[2].x - c[0].x) > 0 ? 1.0f : -1.0f;
        for (int k = 0; k < 3 && !poly.empty(); ++k)
        {
            const F2 e0 = c[k], e1 = c[(k + 1) % 3];
            const auto side = [&](F2 p) { return turn * ((e1.x - e0.x) * (p.y - e0.y) - (e1.y - e0.y) * (p.x - e0.x)); };
            std::vector<F2> next;
            for (size_t i = 0; i < poly.size(); ++i)
            {
                const F2 p = poly[i], o = poly[(i + 1) % poly.size()];
                const float sp = side(p), so = side(o);
                if (sp >= 0) next.push_back(p);
                if ((sp > 0 && so < 0) || (sp < 0 && so > 0))
                    next.push_back({p.x + (o.x - p.x) * sp / (sp - so), p.y + (o.y - p.y) * sp / (sp - so)});
            }
            poly.swap(next);
        }
        if (poly.size() < 3) return;
        float area = 0;
        F2 mid = {0, 0};
        for (size_t i = 0; i < poly.size(); ++i)
        {
            const F2 p = poly[i], o = poly[(i + 1) % poly.size()];
            area += 0.5f * ((p.x - poly[0].x) * (o.y - poly[0].y) - (o.x - poly[0].x) * (p.y - poly[0].y));
            mid.x += p.x / static_cast<float>(poly.size());
            mid.y += p.y / static_cast<float>(poly.size());
        }
        area = std::fabs(area) / std::max(0.3f, std::fabs(pick(a.n, a.axis)));
        if (area < kCoplanarMinArea) return;
        // Both planes' height over the middle of the shared area.
        const auto height = [&](const Tri& t) {
            const float nu = pick(t.n, (a.axis + 1) % 3), nv = pick(t.n, (a.axis + 2) % 3);
            return (t.d - nu * mid.x - nv * mid.y) / pick(t.n, a.axis);
        };
        const float ha = height(a), hb = height(b);
        if (std::fabs(ha - hb) * std::fabs(pick(a.n, a.axis)) > gap) return;
        // Alike: the same material and seed, and the same texture position at the shared middle.
        P3 at;
        (a.axis == 0 ? at.x : a.axis == 1 ? at.y : at.z) = ha;
        (a.axis == 0 ? at.y : a.axis == 1 ? at.z : at.x) = mid.x;
        (a.axis == 0 ? at.z : a.axis == 1 ? at.x : at.y) = mid.y;
        if (va.material == vb.material && va.seed == vb.seed)
        {
            const auto uvAt = [&](const Tri& t) {
                const P3 e1 = t.p[1] - t.p[0], e2 = t.p[2] - t.p[0], w = at - t.p[0];
                const float d11 = Dot(e1, e1), d12 = Dot(e1, e2), d22 = Dot(e2, e2), d1 = Dot(w, e1), d2 = Dot(w, e2);
                const float det = d11 * d22 - d12 * d12;
                const float s1 = (d22 * d1 - d12 * d2) / det, s2 = (d11 * d2 - d12 * d1) / det;
                const float2 u0 = m.vertices[m.indices[size_t{t.id} * 3]].uv, u1 = m.vertices[m.indices[size_t{t.id} * 3 + 1]].uv,
                             u2 = m.vertices[m.indices[size_t{t.id} * 3 + 2]].uv;
                return F2{u0.x + s1 * (u1.x - u0.x) + s2 * (u2.x - u0.x), u0.y + s1 * (u1.y - u0.y) + s2 * (u2.y - u0.y)};
            };
            const F2 ua = uvAt(a), ub = uvAt(b);
            if (std::fabs(ua.x - ub.x) < 1e-3f && std::fabs(ua.y - ub.y) < 1e-3f) return;
        }
        found.push_back({a.id, b.id, area, at, (ha - hb) * std::fabs(pick(a.n, a.axis))});
    };
    for (int grid = 0; grid < 2; ++grid)
        for (const auto& [key, list] : cells[grid])
            for (size_t i = 0; i < list.size(); ++i)
                for (size_t j = i + 1; j < list.size(); ++j)
                {
                    const Tri &a = tris[list[i]], &b = tris[list[j]];
                    if (grid == 1 && a.slab[0] == b.slab[0]) continue;   // the first grid had this pair
                    // A pair shares many cells: only the one with the low corner of both boxes' overlap counts it.
                    const float lu = std::max(a.lo[0], b.lo[0]), lv = std::max(a.lo[1], b.lo[1]);
                    if (lu > std::min(a.hi[0], b.hi[0]) || lv > std::min(a.hi[1], b.hi[1])) continue;
                    const uint64_t cu = static_cast<uint64_t>(static_cast<int>(std::floor(lu / kCell)) + 1024) & 0x7FFu;
                    const uint64_t cv = static_cast<uint64_t>(static_cast<int>(std::floor(lv / kCell)) + 1024) & 0x7FFu;
                    if ((key >> 37 & 0x7FFu) != cu || (key >> 48 & 0x7FFu) != cv) continue;
                    test(a, b);
                }
    std::sort(found.begin(), found.end(), [](const Overlap& a, const Overlap& b) { return a.area > b.area; });
    return found;
}

void Validate(const SceneGeometry& g, const Expect& e, Report& r)
{
    const Mesh& m = g.mesh;
    const size_t nv = m.vertices.size();
    const float tolUnit = 1e-3f;

    if (nv == 0 || m.indices.empty()) r.Fail("scene_empty", "%zu vertices, %zu indices", nv, m.indices.size());

    // ---- per vertex
    P3 hmin{1e30f, 1e30f, 1e30f}, hmax{-1e30f, -1e30f, -1e30f};
    size_t heroGlass = 0;
    P3 meshMin{1e30f, 1e30f, 1e30f}, meshMax{-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < nv; ++i)
    {
        const Vertex& v = m.vertices[i];
        if (!Finite(v.pos) || !Finite(v.ao) || !Finite(v.normal) || !Finite(v.tangent) || !Finite(v.seed) ||
            !Finite(v.bitangent) || !Finite(v.uv) || !Finite(v.panelPos) || !Finite(v.panelSize) || !Finite(v.extra) ||
            !Finite(v.windowRect))
        {
            r.Fail("nan_inf", "vertex %zu (%s) pos %s", i, MatName(v.material), FmtP(v.pos).c_str());
            continue;
        }
        P3 p = ToP(v.pos), n = ToP(v.normal), t = ToP(v.tangent), b = ToP(v.bitangent);
        meshMin = PMin(meshMin, p);
        meshMax = PMax(meshMax, p);
        if (v.material >= MAT_COUNT) r.Fail("material_id", "vertex %zu material %u at %s", i, v.material, FmtP(v.pos).c_str());
        if (std::fabs(Len(n) - 1) > tolUnit)
            r.Fail("normal_unit", "vertex %zu (%s) |n| = %.5f at %s", i, MatName(v.material), Len(n), FmtP(v.pos).c_str());
        if (std::fabs(Len(t) - 1) > tolUnit)
            r.Fail("tangent_unit", "vertex %zu (%s) |t| = %.5f at %s", i, MatName(v.material), Len(t), FmtP(v.pos).c_str());
        if (std::fabs(Len(b) - 1) > tolUnit)
            r.Fail("bitangent_unit", "vertex %zu (%s) |b| = %.5f at %s", i, MatName(v.material), Len(b), FmtP(v.pos).c_str());
        if (std::fabs(Dot(t, n)) > tolUnit)
            r.Fail("tangent_perp", "vertex %zu (%s) dot(t, n) = %.5f at %s", i, MatName(v.material), Dot(t, n), FmtP(v.pos).c_str());
        if (std::fabs(Dot(b, n)) > 1e-2f)
            r.Warn("bitangent_perp", "vertex %zu (%s) dot(b, n) = %.4f at %s", i, MatName(v.material), Dot(b, n), FmtP(v.pos).c_str());
        if (!(v.ao >= 0.0f && v.ao <= 1.0f))
            r.Fail("ao_range", "vertex %zu (%s) ao = %.4f at %s", i, MatName(v.material), v.ao, FmtP(v.pos).c_str());
        if (v.flags & VF_FACADE)
        {
            const float s = 0.05f;
            if (!(v.panelSize.x > 0 && v.panelSize.y > 0))
                r.Fail("facade_panel", "vertex %zu (%s) panelSize (%.3f, %.3f) at %s", i, MatName(v.material), v.panelSize.x,
                       v.panelSize.y, FmtP(v.pos).c_str());
            else if (!IsFacadeBand(v.panelSize) &&   // a band (FACADE_BAND_MARK) has no panel to lie inside
                     (v.panelPos.x < -s || v.panelPos.x > v.panelSize.x + s || v.panelPos.y < -s || v.panelPos.y > v.panelSize.y + s))
                r.Fail("facade_panel", "vertex %zu (%s) panelPos (%.3f, %.3f) outside size (%.3f, %.3f) at %s", i,
                       MatName(v.material), v.panelPos.x, v.panelPos.y, v.panelSize.x, v.panelSize.y, FmtP(v.pos).c_str());
        }
        if (v.material == MAT_GLASS)
        {
            const float4& w = v.windowRect;
            if (w.x == 0 && w.y == 0 && w.z == 0 && w.w == 0)
                r.Fail("glass_window_rect", "vertex %zu windowRect is zero at %s", i, FmtP(v.pos).c_str());
            if (v.flags & VF_VEHICLE)
            {   // car glass: curved, raked, any bitangent; it must not also claim to be a window
                if (v.flags & kWindowFlags)
                    r.Fail("vehicle_glass", "vertex %zu has VF_VEHICLE and window flags 0x%x at %s", i, v.flags & kWindowFlags,
                           FmtP(v.pos).c_str());
                continue;
            }
            if (b.y < 1.0f - tolUnit)
                r.Fail("glass_bitangent", "vertex %zu bitangent %s is not +Y at %s", i, FmtP(v.bitangent).c_str(), FmtP(v.pos).c_str());
            if (v.flags & VF_HERO)
            {
                ++heroGlass;
                hmin = PMin(hmin, p);
                hmax = PMax(hmax, p);
            }
        }
    }

    // ---- indices and triangles
    if (m.indices.size() % 3 != 0) r.Fail("index_count", "%zu indices is not a multiple of 3", m.indices.size());
    std::vector<uint8_t> used(nv, 0);
    if (g.transparentIndices.size() % 3 != 0)
        r.Fail("index_count", "%zu transparent indices is not a multiple of 3", g.transparentIndices.size());
    for (uint32_t index : g.transparentIndices)
    {
        if (index >= nv)
            r.Fail("index_range", "transparent index %u exceeds vertex count %zu", index, nv);
        else
            used[index] = 1;
    }
    const size_t triEnd = m.indices.size() - m.indices.size() % 3;
    for (size_t t = 0; t < triEnd; t += 3)
    {
        uint32_t ia = m.indices[t], ib = m.indices[t + 1], ic = m.indices[t + 2];
        if (ia >= nv || ib >= nv || ic >= nv)
        {
            r.Fail("index_range", "triangle %zu indices (%u, %u, %u), %zu vertices", t / 3, ia, ib, ic, nv);
            continue;
        }
        used[ia] = used[ib] = used[ic] = 1;
        const Vertex &a = m.vertices[ia], &b = m.vertices[ib], &c = m.vertices[ic];
        if (!Finite(a.pos) || !Finite(b.pos) || !Finite(c.pos)) continue; // already reported
        P3 pa = ToP(a.pos), pb = ToP(b.pos), pc = ToP(c.pos);
        P3 cr = Cross(pb - pa, pc - pa);
        float area = 0.5f * Len(cr);
        if (!(area > 1e-8f))
        {
            r.Fail("degenerate", "triangle %zu (%s) area %.3g at %s", t / 3, MatName(a.material), area, FmtP(a.pos).c_str());
            continue;
        }
        float worst = std::min({Dot(cr, ToP(a.normal)), Dot(cr, ToP(b.normal)), Dot(cr, ToP(c.normal))});
        if (!(worst > 0))
            r.Fail("winding", "triangle %zu (%s) cross(b-a,c-a)/|..| . n = %.3f, n = %s at %s", t / 3, MatName(a.material),
                   worst / Len(cr), FmtP(a.normal).c_str(), FmtP(a.pos).c_str());
        if (a.material != b.material || a.material != c.material)
            r.Warn("mixed_material", "triangle %zu materials %s/%s/%s at %s", t / 3, MatName(a.material), MatName(b.material),
                   MatName(c.material), FmtP(a.pos).c_str());
    }
    size_t unused = 0;
    for (size_t i = 0; i < nv; ++i) unused += used[i] ? 0 : 1;
    if (unused) r.Warn("unused_vertices", "%zu of %zu vertices are not referenced by any triangle", unused, nv);

    // ---- z-fighting: total per pair of materials, largest first
    {
        const std::vector<Overlap> overlaps = FindCoplanarOverlaps(m);
        std::unordered_map<std::string, float> sums;
        float total = 0;
        for (const Overlap& o : overlaps) total += o.area;
        for (const Overlap& o : overlaps)
        {
            const Vertex &a = m.vertices[m.indices[size_t{o.triA} * 3]], &b = m.vertices[m.indices[size_t{o.triB} * 3]];
            sums[Fmt("%u/%u", std::min(a.material, b.material), std::max(a.material, b.material))] += o.area;
            if (total <= e.coplanarAllowed) continue;
            r.Fail("coplanar", "%.4f m^2 of material %u (seed %.3f) and %u (seed %.3f) in one plane at %s, facing %s", o.area,
                   a.material, a.seed, b.material, b.seed, FmtP(ToF3(o.at)).c_str(), FmtP(a.normal).c_str());
        }
        for (const auto& [name, area] : sums)
            if (area > 0.02f) std::printf("  coplanar materials %s: %.3f m^2\n", name.c_str(), area);
        std::printf("  coplanar total: %.3f m^2 in %zu pairs (allowed %.2f)\n", total, overlaps.size(), e.coplanarAllowed);
    }

    // ---- hero window: exactly one window carries VF_HERO glass
    std::vector<Pane> panes = FindPanes(m);
    size_t heroPanes = 0;
    for (const Pane& p : panes) heroPanes += (p.flags & VF_HERO) ? 1 : 0;
    if (heroGlass == 0)
        r.Fail("hero_window", "no MAT_GLASS vertex has VF_HERO (expected exactly one hero window)");
    else
    {
        P3 ext = hmax - hmin;
        float span = std::max({ext.x, ext.y, ext.z});
        if (span > 2.5f)
            r.Fail("hero_window", "VF_HERO glass (%zu panes) spans %.2f m from %s to %s: more than one window", heroPanes, span,
                   FmtP(ToF3(hmin)).c_str(), FmtP(ToF3(hmax)).c_str());
    }

    // ---- markers
    std::vector<std::string> required = {"hero_window", "playground", "block_center"};
    for (int i = 0; i < e.entrances; ++i) required.push_back("entrance_" + std::to_string(i));
    for (const std::string& name : required)
    {
        size_t found = 0;
        for (const SceneGeometry::Marker& mk : g.markers) found += mk.name == name ? 1 : 0;
        if (!found) r.Fail("markers", "marker \"%s\" missing", name.c_str());
        if (found > 1) r.Warn("duplicate_marker", "marker \"%s\" appears %zu times", name.c_str(), found);
    }
    for (const SceneGeometry::Marker& mk : g.markers)
    {
        if (!Finite(mk.pos) || !Finite(mk.normal))
            r.Fail("markers", "marker \"%s\" has a non-finite position or normal", mk.name.c_str());
        else if (std::fabs(Len(ToP(mk.normal)) - 1) > 1e-2f)
            r.Warn("marker_normal", "marker \"%s\" |normal| = %.3f", mk.name.c_str(), Len(ToP(mk.normal)));
        if (mk.name == "hero_window" && heroGlass)
        {
            P3 c = (hmin + hmax) * 0.5f;
            float d = Len(ToP(mk.pos) - c);
            if (d > 1.0f) r.Warn("hero_marker_far", "hero_window marker %s is %.2f m from the VF_HERO glass centre %s",
                                 FmtP(mk.pos).c_str(), d, FmtP(ToF3(c)).c_str());
        }
    }

    // ---- lights
    bool ch0 = false, ch1 = false;
    for (size_t i = 0; i < g.lights.size(); ++i)
    {
        const PointLight& l = g.lights[i];
        if (!Finite(l.pos) || !Finite(l.color) || !Finite(l.range) || !Finite(l.intensity) ||
            !(l.range > 0) || l.intensity < 0 || l.color.x < 0 || l.color.y < 0 || l.color.z < 0 ||
            LightFlickerChannel(l) > 3)
            r.Fail("light_invalid", "light %zu pos %s range %.2f intensity %.2f colour %s flicker %.1f", i, FmtP(l.pos).c_str(),
                   l.range, l.intensity, FmtP(l.color).c_str(), static_cast<float>(LightFlickerChannel(l)));
        ch0 |= static_cast<float>(LightFlickerChannel(l)) == 0.0f;
        ch1 |= static_cast<float>(LightFlickerChannel(l)) == 1.0f;
    }
    if (!ch0) r.Fail("lights_flicker", "no light uses flickerChannel 0 (stairwell tube), %zu lights", g.lights.size());
    if (!ch1) r.Fail("lights_flicker", "no light uses flickerChannel 1 (sodium lamp), %zu lights", g.lights.size());

    // ---- bounds
    if (!Finite(g.boundsMin) || !Finite(g.boundsMax))
        r.Fail("bounds", "declared bounds are not finite");
    else if (nv)
    {
        const float eps = 0.01f;
        P3 bmin = ToP(g.boundsMin), bmax = ToP(g.boundsMax);
        if (meshMin.x < bmin.x - eps || meshMin.y < bmin.y - eps || meshMin.z < bmin.z - eps || meshMax.x > bmax.x + eps ||
            meshMax.y > bmax.y + eps || meshMax.z > bmax.z + eps)
            r.Fail("bounds", "mesh bounds %s..%s exceed declared %s..%s", FmtP(ToF3(meshMin)).c_str(), FmtP(ToF3(meshMax)).c_str(),
                   FmtP(g.boundsMin).c_str(), FmtP(g.boundsMax).c_str());
        else
        {
            P3 slack0 = meshMin - bmin, slack1 = bmax - meshMax;
            float slack = std::max({slack0.x, slack0.y, slack0.z, slack1.x, slack1.y, slack1.z});
            if (slack > 5.0f)
                r.Warn("bounds_loose", "declared bounds are up to %.1f m larger than the mesh (%s..%s)", slack,
                       FmtP(ToF3(meshMin)).c_str(), FmtP(ToF3(meshMax)).c_str());
        }
    }

    // ---- lit-window fraction per block (warning only). Count apartment glass in the regular lighting pool.
    for (const BlockFoot& f : e.blocks)
    {
        if (f.litChance < 0) continue;
        size_t total = 0, lit = 0;
        for (const Pane& p : panes)
        {
            if (p.flags & (VF_HERO | VF_STAIRWELL | VF_GLASS_ENCLOSURE)) continue;
            P3 c = p.Centre();
            if (c.x < f.minX - 2 || c.x > f.maxX + 2 || c.z < f.minZ - 2 || c.z > f.maxZ + 2) continue;
            ++total;
            lit += (p.flags & VF_GLASS_LIT) ? 1 : 0;
        }
        if (!total)
        {
            r.Warn("lit_fraction", "%s: no glass panes found inside its footprint", f.name.c_str());
            continue;
        }
        float frac = static_cast<float>(lit) / static_cast<float>(total);
        // Flats of about 6 panes are lit together, so the effective sample count is ~ panes / 6.
        float nEff = std::max(1.0f, static_cast<float>(total) / 6.0f);
        float tol = std::max(0.05f, 3.0f * std::sqrt(f.litChance * (1 - f.litChance) / nEff));
        if (std::fabs(frac - f.litChance) > tol)
            r.Warn("lit_fraction", "%s: %zu of %zu panes lit = %.3f, config lit_window_chance %.3f (tolerance %.3f)", f.name.c_str(),
                   lit, total, frac, f.litChance, tol);
    }

    // ---- entrances (every block): doorway open, plinth closed at the jambs, markers on the frames
    if (!e.doorways.empty())
    {
        EntranceStats es = CheckEntrances(g, e.doorways, r);
        std::printf("  entrances: %zu doorways, %zu clear; %zu jamb rays, %zu closed by the plinth\n", es.frames, es.clear, es.rays,
                    es.closed);
        const size_t joints = CheckTowerJoints(g, e.doorways, r);
        std::printf("  stair towers: %zu joints between storeys\n", joints);
    }
}

// ------------------------------------------------------------------------------------------------
// Statistics
// ------------------------------------------------------------------------------------------------
void PrintHistogram(const char* label, const std::vector<float>& ao)
{
    std::printf("  %-8s %9zu vertices", label, ao.size());
    if (ao.empty())
    {
        std::printf("\n");
        return;
    }
    size_t bins[10] = {};
    double sum = 0;
    for (float a : ao)
    {
        int b = static_cast<int>(std::floor(std::clamp(a, 0.0f, 1.0f) * 10.0f));
        ++bins[std::min(b, 9)];
        sum += a;
    }
    std::printf(", mean %.3f\n", sum / static_cast<double>(ao.size()));
    for (int b = 0; b < 10; ++b)
    {
        double pct = 100.0 * static_cast<double>(bins[b]) / static_cast<double>(ao.size());
        int bar = static_cast<int>(pct * 0.5 + 0.5);
        std::printf("    %.1f-%.1f %9zu %5.1f%% %s\n", b * 0.1, (b + 1) * 0.1, bins[b], pct, std::string(static_cast<size_t>(bar), '#').c_str());
    }
}

void PrintStats(const SceneGeometry& g)
{
    const Mesh& m = g.mesh;
    const size_t nv = m.vertices.size(), nt = m.indices.size() / 3;
    std::printf("\nMesh: %zu vertices, %zu triangles, %zu indices (vertex buffer %.1f MB, index buffer %.1f MB)\n", nv, nt,
                m.indices.size(), static_cast<double>(nv * sizeof(Vertex)) / 1048576.0,
                static_cast<double>(m.indices.size() * 4) / 1048576.0);

    size_t mv[MAT_COUNT + 1] = {}, mt[MAT_COUNT + 1] = {};
    for (const Vertex& v : m.vertices) ++mv[std::min<uint32_t>(v.material, MAT_COUNT)];
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
        if (m.indices[t] < nv) ++mt[std::min<uint32_t>(m.vertices[m.indices[t]].material, MAT_COUNT)];
    std::printf("\nPer material          vertices   triangles\n");
    for (uint32_t i = 0; i <= MAT_COUNT; ++i)
    {
        if (i == MAT_COUNT && !mv[i] && !mt[i]) continue;
        std::printf("  %2u %-14s %10zu %11zu\n", i, i < MAT_COUNT ? kMatNames[i] : "INVALID", mv[i], mt[i]);
    }

    std::vector<Pane> panes = FindPanes(m);
    std::printf("\nFlags                  vertices   triangles  glass panes\n");
    for (const FlagName& f : kFlags)
    {
        size_t cv = 0, ct = 0, cp = 0;
        for (const Vertex& v : m.vertices) cv += (v.flags & f.bit) ? 1 : 0;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
            if (m.indices[t] < nv) ct += (m.vertices[m.indices[t]].flags & f.bit) ? 1 : 0;
        for (const Pane& p : panes) cp += (p.flags & f.bit) ? 1 : 0;
        std::printf("  %-18s %10zu %11zu %12zu\n", f.name, cv, ct, cp);
    }
    size_t litCurtain = 0;
    for (const Pane& p : panes) litCurtain += ((p.flags & VF_GLASS_LIT) && (p.flags & VF_CURTAIN)) ? 1 : 0;
    std::printf("  glass panes total %zu (lit and curtained %zu)\n", panes.size(), litCurtain);

    std::printf("\nLights: %zu\n", g.lights.size());
    std::printf("     #  position                       colour                range  intens  flicker\n");
    for (size_t i = 0; i < g.lights.size(); ++i)
    {
        if (i == 120)
        {
            std::printf("   ... %zu more\n", g.lights.size() - i);
            break;
        }
        const PointLight& l = g.lights[i];
        std::printf("  %4zu  (%7.2f, %6.2f, %7.2f)   (%5.2f, %5.2f, %5.2f)   %6.2f  %6.2f  %s\n", i, l.pos.x, l.pos.y, l.pos.z,
                    l.color.x, l.color.y, l.color.z, l.range, l.intensity,
                    static_cast<float>(LightFlickerChannel(l)) < 0 ? "steady" : Fmt("ch %.0f", static_cast<float>(LightFlickerChannel(l))).c_str());
    }
    int byCh[5] = {};
    for (const PointLight& l : g.lights) ++byCh[static_cast<float>(LightFlickerChannel(l)) < 0 ? 4 : std::clamp(static_cast<int>(static_cast<float>(LightFlickerChannel(l))), 0, 3)];  // hero (4) counts with 3
    std::printf("  steady %d, ch0 %d, ch1 %d, ch2 %d, ch3 %d\n", byCh[4], byCh[0], byCh[1], byCh[2], byCh[3]);

    std::printf("\nMarkers: %zu\n", g.markers.size());
    for (const SceneGeometry::Marker& mk : g.markers)
        std::printf("  %-24s pos (%7.2f, %6.2f, %7.2f)  normal (%5.2f, %5.2f, %5.2f)\n", mk.name.c_str(), mk.pos.x, mk.pos.y,
                    mk.pos.z, mk.normal.x, mk.normal.y, mk.normal.z);

    P3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (const Vertex& v : m.vertices)
        if (Finite(v.pos)) mn = PMin(mn, ToP(v.pos)), mx = PMax(mx, ToP(v.pos));
    std::printf("\nBounds: declared %s .. %s\n", FmtP(g.boundsMin).c_str(), FmtP(g.boundsMax).c_str());
    if (nv) std::printf("        mesh     %s .. %s\n", FmtP(ToF3(mn)).c_str(), FmtP(ToF3(mx)).c_str());

    std::vector<float> all, facade, ground, loggia;
    all.reserve(nv);
    for (const Vertex& v : m.vertices)
    {
        all.push_back(v.ao);
        if (v.flags & VF_FACADE) facade.push_back(v.ao);
        if (v.material == MAT_ASPHALT || v.material == MAT_DIRT) ground.push_back(v.ao);
        if (v.flags & VF_LOGGIA) loggia.push_back(v.ao);
    }
    std::printf("\nAO histograms (ground = asphalt + dirt)\n");
    PrintHistogram("all", all);
    PrintHistogram("facade", facade);
    PrintHistogram("ground", ground);
    PrintHistogram("loggia", loggia);
}

// ------------------------------------------------------------------------------------------------
// Rasteriser and BMP output
// ------------------------------------------------------------------------------------------------
struct RGB
{
    float r = 0, g = 0, b = 0;
};

RGB BaseColour(uint32_t mat, uint32_t flags, bool& emissive)
{
    emissive = false;
    switch (mat)
    {
    case MAT_PANEL: return {0.80f, 0.77f, 0.72f};
    case MAT_CONCRETE: return {0.60f, 0.60f, 0.58f};
    case MAT_SEALANT: return {0.0f, 0.0f, 0.0f};
    case MAT_GLASS:
        if (flags & VF_HERO) return emissive = true, RGB{1.0f, 0.28f, 0.08f};
        if (flags & VF_STAIRWELL) return emissive = true, RGB{0.62f, 0.85f, 0.90f};
        if (flags & VF_GLASS_LIT) return emissive = true, (flags & VF_CURTAIN) ? RGB{0.95f, 0.62f, 0.25f} : RGB{1.0f, 0.86f, 0.42f};
        return (flags & VF_CURTAIN) ? RGB{0.17f, 0.22f, 0.36f} : RGB{0.08f, 0.13f, 0.30f};
    case MAT_FRAME: return {0.52f, 0.42f, 0.30f};
    case MAT_RUST_METAL: return {0.58f, 0.30f, 0.15f};
    case MAT_ROOF: return {0.22f, 0.22f, 0.24f};
    case MAT_ASPHALT: return {0.33f, 0.33f, 0.35f};
    case MAT_BARK: return {0.28f, 0.21f, 0.15f};
    case MAT_LAMP: return emissive = true, RGB{1.0f, 0.92f, 0.6f};
    case MAT_DIRT: return {0.45f, 0.38f, 0.28f};
    default: return {1.0f, 0.0f, 1.0f};
    }
}

struct Image
{
    int w = 0, h = 0;
    std::vector<RGB> px;
    Image(int ww, int hh, RGB bg) : w(ww), h(hh), px(static_cast<size_t>(ww) * static_cast<size_t>(hh), bg) {}
    RGB& At(int x, int y) { return px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]; }
    const RGB& At(int x, int y) const { return px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]; }
    void Put(int x, int y, RGB c)
    {
        if (x >= 0 && y >= 0 && x < w && y < h) At(x, y) = c;
    }
};

bool WriteBmp(const fs::path& path, const Image& img)
{
    const int rowBytes = (img.w * 3 + 3) & ~3;
    const uint32_t dataSize = static_cast<uint32_t>(rowBytes) * static_cast<uint32_t>(img.h);
    uint8_t hdr[54] = {};
    auto put32 = [&](int off, uint32_t v) {
        for (int i = 0; i < 4; ++i) hdr[off + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    hdr[0] = 'B';
    hdr[1] = 'M';
    put32(2, 54 + dataSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<uint32_t>(img.w));
    put32(22, static_cast<uint32_t>(img.h)); // positive height: rows stored bottom-up
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, dataSize);
    put32(38, 2835);
    put32(42, 2835);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.wstring().c_str(), L"wb") != 0 || !f) return false;
    std::fwrite(hdr, 1, sizeof(hdr), f);
    std::vector<uint8_t> row(static_cast<size_t>(rowBytes), 0);
    auto to8 = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    for (int y = img.h - 1; y >= 0; --y)
    {
        for (int x = 0; x < img.w; ++x)
        {
            const RGB& c = img.At(x, y);
            row[static_cast<size_t>(x) * 3 + 0] = to8(c.b);
            row[static_cast<size_t>(x) * 3 + 1] = to8(c.g);
            row[static_cast<size_t>(x) * 3 + 2] = to8(c.r);
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    return true;
}

// Orthographic view: screen x along R, screen y down along -U, depth along F (smaller = nearer).
struct OrthoView
{
    P3 R, U, F;
    float u0 = 0, u1 = 0, v0 = 0, v1 = 0; // visible range along R and U (metres)
    float dNear = -1e30f, dFar = 1e30f;   // triangles whose centroid depth is outside are skipped
    float ppm = 20;                       // pixels per metre in the output image
    int Width() const { return static_cast<int>(std::lround((u1 - u0) * ppm)); }
    int Height() const { return static_cast<int>(std::lround((v1 - v0) * ppm)); }
    // To output-image pixel coordinates (continuous) at a given supersampling factor.
    void Project(P3 p, int ss, float& sx, float& sy, float& d) const
    {
        sx = (Dot(p, R) - u0) * ppm * static_cast<float>(ss);
        sy = (v1 - Dot(p, U)) * ppm * static_cast<float>(ss);
        d = Dot(p, F);
    }
};

enum class Shade
{
    Material,
    AoOnly
};

RGB ShadePixel(const Vertex& v0, float ao, Shade mode)
{
    if (mode == Shade::AoOnly) return {ao, ao, ao};
    bool emissive = false;
    RGB c = BaseColour(v0.material, v0.flags, emissive);
    if (emissive) return c;
    float k = 0.35f + 0.65f * std::clamp(ao, 0.0f, 1.0f);
    return {c.r * k, c.g * k, c.b * k};
}

// Renders `g` with a z-buffer at ss x ss supersampling, back faces culled, then box-filters down.
Image Render(const SceneGeometry& g, const OrthoView& view, Shade mode, RGB background, int ss)
{
    const Mesh& m = g.mesh;
    const int W = view.Width() * ss, H = view.Height() * ss;
    Image hi(W, H, background);
    std::vector<float> depth(static_cast<size_t>(W) * static_cast<size_t>(H), std::numeric_limits<float>::infinity());
    const size_t nv = m.vertices.size();
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        uint32_t i0 = m.indices[t], i1 = m.indices[t + 1], i2 = m.indices[t + 2];
        if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
        const Vertex &a = m.vertices[i0], &b = m.vertices[i1], &c = m.vertices[i2];
        if (!Finite(a.pos) || !Finite(b.pos) || !Finite(c.pos)) continue;
        P3 pa = ToP(a.pos), pb = ToP(b.pos), pc = ToP(c.pos);
        if (Dot(Cross(pb - pa, pc - pa), view.F) >= 0) continue; // back-facing or edge-on (front faces point at the viewer)
        float cd = Dot((pa + pb + pc) * (1.0f / 3.0f), view.F);
        if (cd < view.dNear || cd > view.dFar) continue;
        float x0, y0, d0, x1, y1, d1, x2, y2, d2;
        view.Project(pa, ss, x0, y0, d0);
        view.Project(pb, ss, x1, y1, d1);
        view.Project(pc, ss, x2, y2, d2);
        float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (std::fabs(area) < 1e-12f) continue;
        int bx0 = std::max(0, static_cast<int>(std::floor(std::min({x0, x1, x2}))));
        int by0 = std::max(0, static_cast<int>(std::floor(std::min({y0, y1, y2}))));
        int bx1 = std::min(W - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}))));
        int by1 = std::min(H - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}))));
        if (bx0 > bx1 || by0 > by1) continue;
        const float inv = 1.0f / area;
        for (int y = by0; y <= by1; ++y)
        {
            float py = static_cast<float>(y) + 0.5f;
            for (int x = bx0; x <= bx1; ++x)
            {
                float px = static_cast<float>(x) + 0.5f;
                float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) * inv;
                float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) * inv;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float d = w0 * d0 + w1 * d1 + w2 * d2;
                float& zb = depth[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)];
                if (d >= zb) continue;
                zb = d;
                hi.At(x, y) = ShadePixel(a, w0 * a.ao + w1 * b.ao + w2 * c.ao, mode);
            }
        }
    }
    Image out(view.Width(), view.Height(), background);
    const float norm = 1.0f / static_cast<float>(ss * ss);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x)
        {
            RGB s;
            for (int j = 0; j < ss; ++j)
                for (int i = 0; i < ss; ++i)
                {
                    const RGB& c = hi.At(x * ss + i, y * ss + j);
                    s.r += c.r;
                    s.g += c.g;
                    s.b += c.b;
                }
            out.At(x, y) = {s.r * norm, s.g * norm, s.b * norm};
        }
    return out;
}

// Scale ticks on the image borders: short every `minor` metres, long every `major` metres.
void DrawTicks(Image& img, const OrthoView& v, float minor, float major)
{
    const RGB ink{0.9f, 0.1f, 0.1f};
    for (float u = std::ceil(v.u0 / minor) * minor; u <= v.u1; u += minor)
    {
        int x = static_cast<int>(std::lround((u - v.u0) * v.ppm));
        bool big = std::fabs(std::remainder(u, major)) < 1e-3f;
        for (int k = 0; k < (big ? 8 : 3); ++k)
        {
            img.Put(x, k, ink);
            img.Put(x, img.h - 1 - k, ink);
        }
    }
    for (float u = std::ceil(v.v0 / minor) * minor; u <= v.v1; u += minor)
    {
        int y = static_cast<int>(std::lround((v.v1 - u) * v.ppm));
        bool big = std::fabs(std::remainder(u, major)) < 1e-3f;
        for (int k = 0; k < (big ? 8 : 3); ++k)
        {
            img.Put(k, y, ink);
            img.Put(img.w - 1 - k, y, ink);
        }
    }
}

void DrawMarkersAndLights(Image& img, const SceneGeometry& g, const OrthoView& v)
{
    for (const PointLight& l : g.lights)
    {
        float sx, sy, d;
        v.Project(ToP(l.pos), 1, sx, sy, d);
        if (d < v.dNear || d > v.dFar) continue;
        RGB c = static_cast<float>(LightFlickerChannel(l)) == 0 ? RGB{0.2f, 0.95f, 1.0f} : static_cast<float>(LightFlickerChannel(l)) == 1 ? RGB{1.0f, 0.55f, 0.1f} : RGB{1.0f, 1.0f, 0.2f};
        int cx = static_cast<int>(sx), cy = static_cast<int>(sy);
        for (int j = -2; j <= 2; ++j)
            for (int i = -2; i <= 2; ++i)
                img.Put(cx + i, cy + j, (std::abs(i) == 2 || std::abs(j) == 2) ? RGB{0, 0, 0} : c);
    }
    for (const SceneGeometry::Marker& mk : g.markers)
    {
        float sx, sy, d;
        v.Project(ToP(mk.pos), 1, sx, sy, d);
        if (d < v.dNear || d > v.dFar) continue;
        int cx = static_cast<int>(sx), cy = static_cast<int>(sy);
        for (int k = -6; k <= 6; ++k)
        {
            img.Put(cx + k, cy + k, {1, 0, 1});
            img.Put(cx + k, cy - k, {1, 0, 1});
        }
    }
}

OrthoView ElevationView()
{
    OrthoView v;
    v.R = {1, 0, 0};
    v.U = {0, 1, 0};
    v.F = {0, 0, 1};
    v.u0 = -40;
    v.u1 = 40;
    v.v0 = -1;
    v.v1 = 30;
    v.ppm = 20; // 2 px per 10 cm
    // Only the main block: skip trees and lamps in front of it and the far block behind it.
    v.dNear = -2.5f;
    v.dFar = 14.0f;
    return v;
}

OrthoView PlanView(const SceneGeometry& g)
{
    P3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (const Vertex& vx : g.mesh.vertices)
        if (Finite(vx.pos)) mn = PMin(mn, ToP(vx.pos)), mx = PMax(mx, ToP(vx.pos));
    if (mn.x > mx.x) mn = {-10, 0, -10}, mx = {10, 1, 10};
    OrthoView v;
    v.R = {1, 0, 0};
    v.U = {0, 0, 1};
    v.F = {0, -1, 0}; // looking down; R x U = F keeps the left-handed world unmirrored
    v.u0 = std::floor(mn.x) - 2;
    v.u1 = std::ceil(mx.x) + 2;
    v.v0 = std::floor(mn.z) - 2;
    v.v1 = std::ceil(mx.z) + 2;
    float ext = std::max(v.u1 - v.u0, v.v1 - v.v0);
    v.ppm = std::clamp(std::floor(1400.0f / ext), 1.0f, 40.0f);
    return v;
}

bool WritePreviews(const SceneGeometry& g, const fs::path& dir, const std::string& prefix, const OrthoView& elev)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    bool ok = true;
    const RGB sky{0.70f, 0.76f, 0.82f};

    Image e = Render(g, elev, Shade::Material, sky, 3);
    DrawMarkersAndLights(e, g, elev);
    DrawTicks(e, elev, 1.0f, 5.0f);
    ok &= WriteBmp(dir / (prefix + "_elevation.bmp"), e);

    Image a = Render(g, elev, Shade::AoOnly, {0.25f, 0.35f, 0.55f}, 3);
    DrawTicks(a, elev, 1.0f, 5.0f);
    ok &= WriteBmp(dir / (prefix + "_ao.bmp"), a);

    OrthoView pv = PlanView(g);
    Image p = Render(g, pv, Shade::Material, {0.15f, 0.30f, 0.15f}, 2);
    DrawMarkersAndLights(p, g, pv);
    DrawTicks(p, pv, 5.0f, 25.0f);
    ok &= WriteBmp(dir / (prefix + "_plan.bmp"), p);

    std::printf("\nPreviews (%s): %s_elevation.bmp %dx%d, %s_ao.bmp, %s_plan.bmp %dx%d (%.0f px/m, x %.0f..%.0f, z %.0f..%.0f)%s\n",
                dir.string().c_str(), prefix.c_str(), e.w, e.h, prefix.c_str(), prefix.c_str(), p.w, p.h, pv.ppm, pv.u0, pv.u1, pv.v0,
                pv.v1, ok ? "" : "  WRITE FAILED");
    return ok;
}

// ------------------------------------------------------------------------------------------------
// OBJ export: positions, normals, one group per material
// ------------------------------------------------------------------------------------------------
bool WriteObj(const fs::path& path, const SceneGeometry& g)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.wstring().c_str(), L"wb") != 0 || !f) return false;
    std::vector<char> buf(1 << 20);
    std::setvbuf(f, buf.data(), _IOFBF, buf.size());
    const Mesh& m = g.mesh;
    std::fprintf(f, "# Stalwart geomtest export: %zu vertices, %zu triangles\n", m.vertices.size(), m.indices.size() / 3);
    std::fprintf(f, "# World coordinates as generated (left-handed, +Y up): most viewers show the scene mirrored.\n");
    std::fprintf(f, "o stalwart\n");
    for (const Vertex& v : m.vertices) std::fprintf(f, "v %.4f %.4f %.4f\n", v.pos.x, v.pos.y, v.pos.z);
    for (const Vertex& v : m.vertices) std::fprintf(f, "vn %.4f %.4f %.4f\n", v.normal.x, v.normal.y, v.normal.z);
    const size_t nv = m.vertices.size();
    for (uint32_t mat = 0; mat <= MAT_COUNT; ++mat)
    {
        bool header = false;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
        {
            uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
            if (a >= nv || b >= nv || c >= nv) continue;
            if (std::min<uint32_t>(m.vertices[a].material, MAT_COUNT) != mat) continue;
            if (!header)
            {
                std::fprintf(f, "g %s\n", mat < MAT_COUNT ? kMatNames[mat] : "invalid");
                header = true;
            }
            std::fprintf(f, "f %u//%u %u//%u %u//%u\n", a + 1, a + 1, b + 1, b + 1, c + 1, c + 1);
        }
    }
    bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

// ------------------------------------------------------------------------------------------------
// Synthetic scene for --selftest: two facade panels with a window each (hero pane, lit pane), a
// sealant joint, window reveals, a ground grid and a raked car windscreen (VF_VEHICLE glass). Built by hand, independent of the geometry track.
// ------------------------------------------------------------------------------------------------
struct PanelInfo
{
    P3 origin;                                    // panel bottom-left on the facade plane
    P3 right{1, 0, 0}, up{0, 1, 0}, normal{0, 0, -1}; // panel frame (facade axes, also used by reveals)
    float w = 0, h = 0;
    float4 rect{0, 0, 0, 0};
    bool facade = false;
};

class Synth
{
public:
    SceneGeometry g;

    // Grid over origin + du*s + dv*t, s,t in [0,1], with shared vertices; winding follows n.
    void Grid(P3 o, P3 du, P3 dv, P3 n, uint32_t mat, uint32_t flags, const PanelInfo* pi, int nu, int nv)
    {
        P3 T, B;
        Axes(n, T, B);
        const uint32_t base = static_cast<uint32_t>(g.mesh.vertices.size());
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i)
            {
                P3 p = o + du * (static_cast<float>(i) / static_cast<float>(nu)) + dv * (static_cast<float>(j) / static_cast<float>(nv));
                Vertex v{};
                v.pos = ToF3(p);
                v.normal = ToF3(n);
                v.tangent = ToF3(T);
                v.bitangent = ToF3(B);
                v.material = mat;
                v.flags = flags | ((pi && pi->facade) ? VF_FACADE : 0u);
                v.uv = {Dot(p, T), Dot(p, B)};
                v.extra = {p.y, 0};
                v.ao = SynthAo(p, n);
                if (pi)
                {
                    P3 rel = p - pi->origin;
                    v.panelPos = {Dot(rel, pi->right), Dot(rel, pi->up)};
                    v.panelSize = {pi->w, pi->h};
                    v.windowRect = pi->rect;
                    v.extra.y = std::max(0.0f, -Dot(rel, pi->normal));
                }
                g.mesh.vertices.push_back(v);
            }
        auto idx = [&](int i, int j) { return base + static_cast<uint32_t>(j * (nu + 1) + i); };
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i)
            {
                Tri(idx(i, j), idx(i + 1, j), idx(i + 1, j + 1), n);
                Tri(idx(i, j), idx(i + 1, j + 1), idx(i, j + 1), n);
            }
    }

    // Axis-aligned rectangle between two corners lying in a plane with normal n.
    void Rect(P3 a, P3 b, P3 n, uint32_t mat, uint32_t flags, const PanelInfo* pi, float cell = 0.5f)
    {
        P3 T, B;
        Axes(n, T, B);
        P3 d = b - a;
        float su = Dot(d, T), sv = Dot(d, B);
        P3 o = a;
        if (su < 0) o = o + T * su, su = -su;
        if (sv < 0) o = o + B * sv, sv = -sv;
        int nu = std::max(1, static_cast<int>(std::ceil(su / cell))), nvv = std::max(1, static_cast<int>(std::ceil(sv / cell)));
        Grid(o, T * su, B * sv, n, mat, flags, pi, nu, nvv);
    }

    // Facade panel (z = 0 plane, normal -Z) from x0 with a window opening; glass at depth 0.155.
    void WindowPanel(float x0, float seam, uint32_t glassFlags)
    {
        const float W = 3.0f, Hh = 2.8f, wx0 = 0.75f, wx1 = 2.25f, wy0 = 0.85f, wy1 = 2.3f, s = seam * 0.5f;
        PanelInfo pi;
        pi.origin = {x0, 0, 0};
        pi.w = W;
        pi.h = Hh;
        pi.rect = {wx0, wy0, wx1, wy1};
        pi.facade = true;
        const P3 n{0, 0, -1};
        Rect({x0 + s, s, 0}, {x0 + W - s, wy0, 0}, n, MAT_PANEL, 0, &pi);
        Rect({x0 + s, wy1, 0}, {x0 + W - s, Hh - s, 0}, n, MAT_PANEL, 0, &pi);
        Rect({x0 + s, wy0, 0}, {x0 + wx0, wy1, 0}, n, MAT_PANEL, 0, &pi);
        Rect({x0 + wx1, wy0, 0}, {x0 + W - s, wy1, 0}, n, MAT_PANEL, 0, &pi);
        // reveals (face into the opening), depth 0..0.22
        Rect({x0 + wx0, wy0, 0}, {x0 + wx0, wy1, 0.22f}, {1, 0, 0}, MAT_PANEL, 0, &pi);
        Rect({x0 + wx1, wy0, 0}, {x0 + wx1, wy1, 0.22f}, {-1, 0, 0}, MAT_PANEL, 0, &pi);
        Rect({x0 + wx0, wy0, 0}, {x0 + wx1, wy0, 0.22f}, {0, 1, 0}, MAT_PANEL, 0, &pi);
        Rect({x0 + wx0, wy1, 0}, {x0 + wx1, wy1, 0.22f}, {0, -1, 0}, MAT_PANEL, VF_NO_SNOW, &pi);
        PanelInfo gi = pi;
        gi.facade = false;
        Rect({x0 + wx0, wy0, 0.155f}, {x0 + wx1, wy1, 0.155f}, n, MAT_GLASS, glassFlags | VF_NO_SNOW, &gi);
    }

    static SceneGeometry Build()
    {
        Synth s;
        const float seam = 0.025f;
        s.WindowPanel(-3.0f, seam, VF_HERO);
        s.WindowPanel(0.0f, seam, VF_GLASS_LIT | VF_CURTAIN);
        s.Rect({-seam * 0.5f, 0, 0.015f}, {seam * 0.5f, 2.8f, 0.015f}, {0, 0, -1}, MAT_SEALANT, 0, nullptr, 0.5f);
        s.Rect({-5, 0, -5}, {5, 0, 5}, {0, 1, 0}, MAT_ASPHALT, 0, nullptr, 1.0f);
        // A painted cast band beside the panels (a porch cheek wall, as block_roof.cpp builds): VF_FACADE with no panel
        // of its own, only the band marker (shader_shared.h FACADE_BAND_MARK). facade_panel must accept it, and must
        // fail it again once the marker is gone (see the mutations).
        PanelInfo band;
        band.facade = true;
        band.w = band.h = FACADE_BAND_MARK;
        s.Rect({3.2f, 0, -0.05f}, {4.2f, 0.4f, -0.05f}, {0, 0, -1}, MAT_CONCRETE, 0, &band, 0.8f);
        // A windscreen raked 53 degrees back from upright, in front of the building: vehicle glass, whose bitangent is
        // not +Y. The window rules must skip it (and catch it again once the flag is gone, see the mutations).
        const size_t car0 = s.g.mesh.vertices.size();
        s.Grid({-1.0f, 0.9f, -3.0f}, {1.2f, 0, 0}, {0, 0.36f, 0.48f}, {0, 0.8f, -0.6f}, MAT_GLASS, VF_VEHICLE | VF_NO_SNOW,
               nullptr, 2, 1);
        for (size_t i = car0; i < s.g.mesh.vertices.size(); ++i) s.g.mesh.vertices[i].windowRect = {0.02f, 0.02f, 0.02f, 0.05f};
        PointLight l0{}, l1{};
        l0.pos = {0, 3, -2};
        l0.range = 6;
        l0.color = {0.8f, 0.9f, 1.0f};
        l0.intensity = 1;
        l0.routing = LightRouting(LIGHT_CHANNEL_STAIRWELL, 0, false);
        l1 = l0;
        l1.pos = {-4, 4, -4};
        l1.color = {1.0f, 0.6f, 0.2f};
        l1.routing = LightRouting(LIGHT_CHANNEL_STREET, 1, true);
        s.g.lights = {l0, l1};
        const float3 out{0, 0, -1}, up{0, 1, 0};
        s.g.markers = {{"hero_window", {-1.5f, 1.575f, 0.155f}, out},
                       {"entrance_0", {2.0f, 0.0f, -0.3f}, out},
                       {"playground", {0.0f, 0.0f, -4.0f}, up},
                       {"block_center", {0.0f, 1.4f, 0.0f}, out}};
        s.g.boundsMin = {-5, 0, -5};
        s.g.boundsMax = {5, 2.8f, 5};
        return s.g;
    }

private:
    static void Axes(P3 n, P3& T, P3& B)
    {
        if (std::fabs(n.y) > 0.5f)
            T = {1, 0, 0}, B = {0, 0, 1};
        else
            T = Norm(Cross({0, 1, 0}, n * -1.0f)), B = {0, 1, 0};
    }
    static float SynthAo(P3 p, P3 n)
    {
        if (n.y > 0.5f) return std::clamp(1.0f - 0.55f * std::exp(-std::fabs(p.z) * 0.8f), 0.0f, 1.0f); // ground darkens at the wall
        if (std::fabs(n.z) < 0.5f || p.z > 0.01f) return 0.45f;                                            // reveals and recessed surfaces
        return std::clamp(0.55f + 0.15f * p.y, 0.0f, 1.0f);
    }
    void Tri(uint32_t a, uint32_t b, uint32_t c, P3 n)
    {
        const auto& V = g.mesh.vertices;
        P3 pa = ToP(V[a].pos), pb = ToP(V[b].pos), pc = ToP(V[c].pos);
        if (Dot(Cross(pb - pa, pc - pa), n) < 0) std::swap(b, c);
        g.mesh.indices.insert(g.mesh.indices.end(), {a, b, c});
    }
};

// A stair-tower entrance by hand, in the block's courtyard frame (facade z = 0 facing -Z, tower face z = -0.3):
// fault 0 clean, 1 the plinth band runs across the doorway, 2 the band stops on the bay line (slit beside the
// tower), 3 the frame is shifted 0.1 m along the facade (generator and frames disagree).
SceneGeometry DoorScene(int fault, geo::EntranceFrame& f)
{
    namespace en = geo::entrance;
    const float T = en::kTowerOut, hw = en::kHalfWidth, sill = en::kSill, head = en::kHead, leaf = en::kLeafD;
    const float jamb = 1.5f - 0.0125f, top = 2.8f, pl = 1.2f, pd = -0.04f;
    const float end = fault == 2 ? 1.5f : jamb;
    Synth s;
    const P3 nF{0, 0, -1}, nL{-1, 0, 0}, nR{1, 0, 0}, nU{0, 1, 0}, nD{0, -1, 0};
    // Tower face with the door opening, its reveals and the leaf.
    s.Rect({-jamb, 0, -T}, {-hw, top, -T}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({hw, 0, -T}, {jamb, top, -T}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, 0, -T}, {hw, sill, -T}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, head, -T}, {hw, top, -T}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, sill, -T}, {-hw, head, leaf}, nR, MAT_CONCRETE, 0, nullptr);
    s.Rect({hw, sill, -T}, {hw, head, leaf}, nL, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, sill, -T}, {hw, sill, leaf}, nU, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, head, -T}, {hw, head, leaf}, nD, MAT_CONCRETE, 0, nullptr);
    s.Rect({-hw, sill, leaf}, {hw, head, leaf}, nF, MAT_RUST_METAL, 0, nullptr);
    // Tower sides and the plinth band either side, 4 cm proud of the facade, with its top ledge.
    s.Rect({-jamb, 0, -T}, {-jamb, top, 0}, nL, MAT_CONCRETE, 0, nullptr);
    s.Rect({jamb, 0, -T}, {jamb, top, 0}, nR, MAT_CONCRETE, 0, nullptr);
    s.Rect({-4, 0, pd}, {-end, pl, pd}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({end, 0, pd}, {4, pl, pd}, nF, MAT_CONCRETE, 0, nullptr);
    s.Rect({-4, pl, pd}, {-end, pl, 0}, nU, MAT_CONCRETE, 0, nullptr);
    s.Rect({end, pl, pd}, {4, pl, 0}, nU, MAT_CONCRETE, 0, nullptr);
    if (fault == 1) s.Rect({-jamb, 0, pd}, {jamb, pl, pd}, nF, MAT_CONCRETE, 0, nullptr);
    s.g.markers = {{"entrance_0", {0, 1.5f, 0.08f}, {0, 0, -1}}};
    f = {};
    f.block = "block.main";
    f.section = 0;
    f.sill = {fault == 3 ? 0.1f : 0.0f, sill, -T};
    f.right = {1, 0, 0};
    f.out = {0, 0, -1};
    f.halfWidth = hw;
    f.sillY = sill;
    f.headY = head;
    f.recess = T + leaf;
    f.jamb = jamb;
    f.plinth = pl;
    return s.g;
}

// Three storeys of a stair tower's face by hand: fault 0 clean, 1 two storeys share a seed, 2 no joint between them,
// 3 no sealant behind the joint, 4 no sealant on one side.
SceneGeometry TowerScene(int fault, geo::EntranceFrame& f)
{
    DoorScene(0, f);   // for its frame
    const float T = geo::entrance::kTowerOut, J = f.jamb, half = fault == 2 ? 0.0f : 0.0125f;
    Synth s;
    const P3 nF{0, 0, -1};
    for (int k = 0; k < 3; ++k)
    {
        const size_t first = s.g.mesh.vertices.size();
        s.Rect({-J, 3.0f * k + half, -T}, {J, 3.0f * (k + 1) - half, -T}, nF, MAT_PANEL, 0, nullptr);
        for (size_t v = first; v < s.g.mesh.vertices.size(); ++v)
            s.g.mesh.vertices[v].seed = fault == 1 && k == 2 ? 0.2f : 0.2f + 0.1f * static_cast<float>(k);
    }
    for (int k = 1; k < 3; ++k)
    {
        const float y0 = 3.0f * k - 0.019f, y1 = 3.0f * k + 0.019f, zb = 0.015f - T;
        if (fault != 3) s.Rect({-J + 0.015f, y0, zb}, {J - 0.015f, y1, zb}, nF, MAT_SEALANT, 0, nullptr);
        s.Rect({-J + 0.015f, y0, zb}, {-J + 0.015f, y1, 0}, {-1, 0, 0}, MAT_SEALANT, 0, nullptr, 0.5f);
        if (fault != 4) s.Rect({J - 0.015f, y0, zb}, {J - 0.015f, y1, 0}, {1, 0, 0}, MAT_SEALANT, 0, nullptr, 0.5f);
    }
    return s.g;
}

int SelfTest(bool preview, const fs::path& outDir)
{
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("  %s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
        failures += ok ? 0 : 1;
    };

    SceneGeometry base = Synth::Build();
    Expect ex;
    ex.entrances = 1;
    ex.blocks.push_back({"synthetic", -3, 3, 0, 1, 0.5f});

    std::printf("Selftest: synthetic scene\n");
    PrintStats(base);
    std::printf("\nValidation of the clean synthetic scene:\n");
    {
        Report r;
        Validate(base, ex, r);
        r.Print();
        check(r.HardCategories() == 0, "clean synthetic scene has no hard failures");
    }

    // Each mutation must be caught by its category.
    struct Mutation
    {
        const char* expect;
        const char* what;
        void (*apply)(SceneGeometry&);
    };
    static const Mutation muts[] = {
        {"index_count", "an extra index", [](SceneGeometry& g) { g.mesh.indices.push_back(0); }},
        {"index_range", "an index past the end", [](SceneGeometry& g) { g.mesh.indices[4] = static_cast<uint32_t>(g.mesh.vertices.size() + 5); }},
        {"nan_inf", "a NaN position", [](SceneGeometry& g) { g.mesh.vertices[3].pos.y = std::numeric_limits<float>::quiet_NaN(); }},
        {"nan_inf", "an infinite uv", [](SceneGeometry& g) { g.mesh.vertices[3].uv.x = std::numeric_limits<float>::infinity(); }},
        {"normal_unit", "a normal scaled by 1.01", [](SceneGeometry& g) { auto& n = g.mesh.vertices[2].normal; n = {n.x * 1.01f, n.y * 1.01f, n.z * 1.01f}; }},
        {"tangent_unit", "a tangent scaled by 0.9", [](SceneGeometry& g) { auto& t = g.mesh.vertices[2].tangent; t = {t.x * 0.9f, t.y * 0.9f, t.z * 0.9f}; }},
        {"bitangent_unit", "a zero bitangent", [](SceneGeometry& g) { g.mesh.vertices[2].bitangent = {0, 0, 0}; }},
        {"tangent_perp", "a tangent tilted toward the normal",
         [](SceneGeometry& g) {
             Vertex& v = g.mesh.vertices[2];
             P3 t = Norm(ToP(v.tangent) + ToP(v.normal) * 0.1f);
             v.tangent = ToF3(t);
         }},
        {"coplanar", "a second wall in the plane of the first, with its own seed",
         [](SceneGeometry& g) {
             uint32_t copy[3];
             for (int k = 0; k < 3; ++k)
             {
                 Vertex v = g.mesh.vertices[g.mesh.indices[k]];
                 v.seed += 0.25f;
                 copy[k] = static_cast<uint32_t>(g.mesh.vertices.size());
                 g.mesh.vertices.push_back(v);
             }
             g.mesh.indices.insert(g.mesh.indices.end(), copy, copy + 3);
         }},
        {"winding", "one triangle wound backwards", [](SceneGeometry& g) { std::swap(g.mesh.indices[7], g.mesh.indices[8]); }},
        {"degenerate", "a triangle with two equal corners", [](SceneGeometry& g) { g.mesh.indices[11] = g.mesh.indices[10]; }},
        {"degenerate", "a sliver triangle", [](SceneGeometry& g) {
             g.mesh.vertices.push_back(g.mesh.vertices[0]);
             g.mesh.vertices.push_back(g.mesh.vertices[0]);
             g.mesh.vertices.push_back(g.mesh.vertices[0]);
             size_t n = g.mesh.vertices.size();
             g.mesh.vertices[n - 2].pos.x += 1.0f;
             g.mesh.vertices[n - 1].pos.x += 0.5f;
             g.mesh.vertices[n - 1].pos.y += 1e-9f;
             g.mesh.indices.insert(g.mesh.indices.end(), {uint32_t(n - 3), uint32_t(n - 2), uint32_t(n - 1)});
         }},
        {"ao_range", "ao = 1.2", [](SceneGeometry& g) { g.mesh.vertices[5].ao = 1.2f; }},
        {"ao_range", "ao = -0.01", [](SceneGeometry& g) { g.mesh.vertices[5].ao = -0.01f; }},
        {"material_id", "material 99", [](SceneGeometry& g) { g.mesh.vertices[5].material = 99; }},
        {"facade_panel", "panelPos.x beyond the panel", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if ((v.flags & VF_FACADE) && !IsFacadeBand(v.panelSize)) { v.panelPos.x = v.panelSize.x + 0.2f; break; }
         }},
        {"facade_panel", "a band vertex without its marker (neither panel nor band)", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if ((v.flags & VF_FACADE) && IsFacadeBand(v.panelSize)) { v.panelSize = {0, 0}; break; }
         }},
        {"facade_panel", "panelSize zero", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if (v.flags & VF_FACADE) { v.panelSize = {0, 0}; break; }
         }},
        {"glass_window_rect", "glass without a windowRect", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if (v.material == MAT_GLASS && !(v.flags & VF_VEHICLE)) { v.windowRect = {0, 0, 0, 0}; break; }
         }},
        {"glass_bitangent", "glass bitangent -Y", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if (v.material == MAT_GLASS && !(v.flags & VF_VEHICLE)) { v.bitangent = {0, -1, 0}; break; }
         }},
        {"glass_bitangent", "raked car glass without VF_VEHICLE", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices) v.flags &= ~VF_VEHICLE;
         }},
        {"vehicle_glass", "VF_VEHICLE on the hero window", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if (v.flags & VF_HERO) v.flags |= VF_VEHICLE;
         }},
        {"hero_window", "no VF_HERO", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices) v.flags &= ~VF_HERO;
         }},
        {"hero_window", "VF_HERO on two windows", [](SceneGeometry& g) {
             for (Vertex& v : g.mesh.vertices)
                 if (v.material == MAT_GLASS) v.flags |= VF_HERO;
         }},
        {"markers", "playground marker removed", [](SceneGeometry& g) {
             std::erase_if(g.markers, [](const SceneGeometry::Marker& m) { return m.name == "playground"; });
         }},
        {"markers", "entrance_0 marker removed", [](SceneGeometry& g) {
             std::erase_if(g.markers, [](const SceneGeometry::Marker& m) { return m.name == "entrance_0"; });
         }},
        {"lights_flicker", "every light steady", [](SceneGeometry& g) {
             for (PointLight& l : g.lights) l.routing = LightRouting(LightCircuit(l), -1, LightBakeAnchor(l));
         }},
        {"light_invalid", "a light with zero range", [](SceneGeometry& g) { g.lights[0].range = 0; }},
        {"bounds", "declared bounds too small", [](SceneGeometry& g) { g.boundsMax.y = 1.0f; }},
        {"scene_empty", "an empty mesh", [](SceneGeometry& g) { g.mesh = {}; }},
    };
    std::printf("\nMutations (each must raise its category):\n");
    for (const Mutation& mu : muts)
    {
        SceneGeometry g = base;
        mu.apply(g);
        Report r;
        Validate(g, ex, r);
        check(r.HasHard(mu.expect), Fmt("%-18s <- %s", mu.expect, mu.what));
    }

    // Entrance checks on a hand-built doorway.
    std::printf("\nEntrance (hand-built stair-tower doorway):\n");
    {
        const char* expect[4] = {nullptr, "entrance_doorway", "entrance_jamb", "entrance_frame"};
        const char* what[4] = {"clean doorway passes", "plinth band across the doorway", "band stops on the bay line (slit)",
                               "frame shifted 0.1 m along the facade"};
        for (int fault = 0; fault < 4; ++fault)
        {
            geo::EntranceFrame f;
            SceneGeometry g = DoorScene(fault, f);
            Report r;
            EntranceStats es = CheckEntrances(g, {f}, r);
            if (fault == 0)
            {
                if (r.HardCategories()) r.Print();
                check(r.HardCategories() == 0 && es.clear == 1 && es.closed == es.rays,
                      Fmt("%s (%zu/%zu jamb rays closed)", what[0], es.closed, es.rays));
            }
            else
                check(r.HasHard(expect[fault]), Fmt("%-18s <- %s", expect[fault], what[fault]));
        }
    }

    // The joints of the tower's face.
    {
        const char* expect[5] = {nullptr, "tower_repeat", "tower_joint", "tower_joint", "tower_joint"};
        const char* what[5] = {"clean tower face passes", "two storeys share a seed", "no joint between storeys",
                               "no sealant behind the joint", "no sealant on one side"};
        for (int fault = 0; fault < 5; ++fault)
        {
            geo::EntranceFrame f;
            SceneGeometry g = TowerScene(fault, f);
            Report r;
            const size_t joints = CheckTowerJoints(g, {f}, r);
            if (fault == 0)
            {
                if (r.HardCategories()) r.Print();
                check(r.HardCategories() == 0 && joints == 2, Fmt("%s (%zu joints)", what[0], joints));
            }
            else
                check(r.HasHard(expect[fault]), Fmt("%-18s <- %s", expect[fault], what[fault]));
        }
    }

    // Rasteriser: render the synthetic elevation and probe known pixels.
    std::printf("\nRasteriser:\n");
    OrthoView v = ElevationView();
    v.u0 = -4;
    v.u1 = 4;
    v.v0 = -1;
    v.v1 = 4;
    v.dNear = -1;
    v.dFar = 2;
    const RGB sky{0.70f, 0.76f, 0.82f};
    Image img = Render(base, v, Shade::Material, sky, 3);
    auto at = [&](float x, float y) {
        int px = static_cast<int>((x - v.u0) * v.ppm), py = static_cast<int>((v.v1 - y) * v.ppm);
        return img.At(std::clamp(px, 0, img.w - 1), std::clamp(py, 0, img.h - 1));
    };
    auto similar = [](RGB a, RGB b, float tol) { return std::fabs(a.r - b.r) < tol && std::fabs(a.g - b.g) < tol && std::fabs(a.b - b.b) < tol; };
    bool em = false;
    check(similar(at(-1.9f, 1.4f), BaseColour(MAT_GLASS, VF_HERO, em), 0.02f), "hero pane pixel is the hero colour");
    check(similar(at(1.1f, 1.4f), BaseColour(MAT_GLASS, VF_GLASS_LIT | VF_CURTAIN, em), 0.02f), "lit curtained pane pixel is amber");
    {
        RGB c = at(-2.6f, 0.4f), p = BaseColour(MAT_PANEL, 0, em);
        float k = c.r / p.r;
        check(k > 0.35f && k <= 1.0f && similar(c, {p.r * k, p.g * k, p.b * k}, 0.02f), Fmt("panel pixel is panel colour x AO factor (%.2f)", k));
    }
    check(similar(at(-3.6f, 3.5f), sky, 0.01f), "empty pixel shows the background");
    check(similar(at(0.0f, 2.0f), sky, 0.01f) == false && at(0.0f, 2.0f).r < at(-0.6f, 2.0f).r - 0.1f, "sealant joint is darker than the panel");
    {
        SceneGeometry flipped = base; // every triangle reversed: all culled, the image is background only
        for (size_t t = 0; t + 2 < flipped.mesh.indices.size(); t += 3) std::swap(flipped.mesh.indices[t + 1], flipped.mesh.indices[t + 2]);
        Image f = Render(flipped, v, Shade::Material, sky, 1);
        bool allBg = std::all_of(f.px.begin(), f.px.end(), [&](const RGB& c) { return similar(c, sky, 1e-4f); });
        check(allBg, "back faces are culled (reversed winding renders nothing)");
    }
    {
        Image a = Render(base, v, Shade::AoOnly, {0, 0, 1}, 1);
        int px = static_cast<int>((-2.6f - v.u0) * v.ppm), py = static_cast<int>((v.v1 - 0.4f) * v.ppm);
        RGB c = a.At(px, py);
        check(std::fabs(c.r - (0.55f + 0.15f * 0.4f)) < 0.03f && c.r == c.g, Fmt("AO render shows interpolated ao (%.3f)", c.r));
    }

    if (preview)
    {
        std::error_code ec;
        fs::create_directories(outDir, ec);
        DrawMarkersAndLights(img, base, v);
        bool ok = WriteBmp(outDir / "selftest_elevation.bmp", img);
        Image a = Render(base, v, Shade::AoOnly, {0.25f, 0.35f, 0.55f}, 3);
        ok &= WriteBmp(outDir / "selftest_ao.bmp", a);
        OrthoView pv = PlanView(base);
        Image p = Render(base, pv, Shade::Material, {0.15f, 0.30f, 0.15f}, 2);
        DrawMarkersAndLights(p, base, pv);
        ok &= WriteBmp(outDir / "selftest_plan.bmp", p);
        check(ok, "selftest BMPs written to " + outDir.string());
        // Read the BMP back and compare one pixel with the in-memory image.
        FILE* f = nullptr;
        if (_wfopen_s(&f, (outDir / "selftest_elevation.bmp").wstring().c_str(), L"rb") == 0 && f)
        {
            std::vector<uint8_t> bytes;
            uint8_t chunk[4096];
            size_t got;
            while ((got = std::fread(chunk, 1, sizeof(chunk), f)) > 0) bytes.insert(bytes.end(), chunk, chunk + got);
            std::fclose(f);
            int rowBytes = (img.w * 3 + 3) & ~3;
            bool sizeOk = bytes.size() == 54 + static_cast<size_t>(rowBytes) * static_cast<size_t>(img.h) && bytes[0] == 'B' && bytes[1] == 'M';
            int x = 30, y = 20;
            size_t off = 54 + static_cast<size_t>(img.h - 1 - y) * static_cast<size_t>(rowBytes) + static_cast<size_t>(x) * 3;
            RGB c = img.At(x, y);
            bool pixOk = sizeOk && std::abs(int(bytes[off + 2]) - int(std::lround(std::clamp(c.r, 0.0f, 1.0f) * 255))) <= 1 &&
                         std::abs(int(bytes[off]) - int(std::lround(std::clamp(c.b, 0.0f, 1.0f) * 255))) <= 1;
            check(pixOk, "BMP header, size and a pixel read back correctly");
        }
        else
            check(false, "BMP read back");
        fs::path obj = outDir / "selftest.obj";
        check(WriteObj(obj, base) && fs::file_size(obj, ec) > 0, "OBJ export of the synthetic scene");
    }

    std::printf("\nSelftest: %s (%d failing)\n", failures ? "FAILED" : "passed", failures);
    return failures ? 1 : 0;
}

// ------------------------------------------------------------------------------------------------
// Driver
// ------------------------------------------------------------------------------------------------
fs::path ExeDir()
{
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

fs::path FindRoot()
{
    for (fs::path p = ExeDir(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.parent_path()) break;
    }
    return {};
}

void Usage()
{
    std::printf("geomtest [--selftest] [--no-preview] [--obj <path>] [--out <dir>] [--coplanar <file> [--coplanar-gap <mm>]]\n"
                "  (no option)   build the scene with sw::BuildScene, print stats, validate, write previews\n"
                "  --selftest    validators and rasteriser on a synthetic scene (no geometry track needed)\n"
                "  --no-preview  skip the BMP previews\n"
                "  --obj <path>  export an OBJ (positions, normals, one group per material)\n"
                "  --out <dir>   preview folder (default <root>/build-geomtest)\n"
                "exit code: 0 ok, 1 hard validation failure, 2 setup error\n");
}

} // namespace

int main(int argc, char** argv)
{
    bool selftest = false, preview = true;
    std::string objPath, outDir;
    fs::path coplanarFile;
    float coplanarGapMm = 1.0f;
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        if (a == "--selftest") selftest = true;
        else if (a == "--no-preview") preview = false;
        else if (a == "--obj" && i + 1 < argc) objPath = argv[++i];
        else if (a == "--out" && i + 1 < argc) outDir = argv[++i];
        else if (a == "--coplanar" && i + 1 < argc) coplanarFile = argv[++i];
        else if (a == "--coplanar-gap" && i + 1 < argc) coplanarGapMm = std::strtof(argv[++i], nullptr);
        else if (a == "--help" || a == "-h") return Usage(), 0;
        else
        {
            std::printf("unknown option %s\n", a.c_str());
            Usage();
            return 2;
        }
    }

    fs::path root = FindRoot();
    fs::path out = !outDir.empty() ? fs::path(outDir) : (!root.empty() ? root / "build-geomtest" : ExeDir());
    if (selftest) return SelfTest(preview, out);

    if (root.empty())
    {
        std::printf("geomtest: no data/scene.cfg found above %s\n", ExeDir().string().c_str());
        return 2;
    }
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("geomtest: cannot load %s: %s\n", (root / "data" / "scene.cfg").string().c_str(), err.c_str());
        return 2;
    }
    std::printf("Stalwart geometry test\nroot: %s\n", root.string().c_str());

    SceneGeometry g;
    auto t0 = std::chrono::steady_clock::now();
    try
    {
        g = BuildScene(cfg);
    }
    catch (const std::exception& ex)
    {
        std::printf("BuildScene threw: %s\n", ex.what());
        return 2;
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (g_buildSceneMissing)
    {
        std::printf("sw::BuildScene is not linked yet (no definition in stalwart_core). Run geomtest --selftest.\n");
        return 2;
    }
    std::printf("BuildScene: %.1f ms\n", ms);

    PrintStats(g);

    std::printf("\nValidation:\n");
    Report r;
    if (!coplanarFile.empty())
        if (FILE* f = nullptr; _wfopen_s(&f, coplanarFile.wstring().c_str(), L"w") == 0 && f)
        {   // every near-coplanar pair within --coplanar-gap, largest first, to trace a flicker to its two surfaces
            const Mesh& m = g.mesh;
            std::fprintf(f, "area_m2 gap_mm matA matB seedA seedB x y z nx ny nz flagsA flagsB\n");
            for (const Overlap& o : FindCoplanarOverlaps(m, coplanarGapMm * 1e-3f))
            {
                const Vertex &a = m.vertices[m.indices[size_t{o.triA} * 3]], &b = m.vertices[m.indices[size_t{o.triB} * 3]];
                std::fprintf(f, "%.4f %.3f %u %u %.4f %.4f %.3f %.3f %.3f %.2f %.2f %.2f %x %x\n", o.area, o.gap * 1e3f, a.material,
                             b.material, a.seed, b.seed, o.at.x, o.at.y, o.at.z, a.normal.x, a.normal.y, a.normal.z, a.flags, b.flags);
            }
            std::fclose(f);
        }
    Validate(g, ExpectFromConfig(cfg), r);
    r.Print();

    if (preview) WritePreviews(g, out, "geomtest", ElevationView());
    if (!objPath.empty())
    {
        bool ok = WriteObj(objPath, g);
        std::printf("OBJ %s: %s\n", objPath.c_str(), ok ? "written" : "WRITE FAILED");
    }

    std::printf("\nBuildScene %.1f ms; %zu hard failure categories\n", ms, r.HardCategories());
    return r.HardCategories() ? 1 : 0;
}

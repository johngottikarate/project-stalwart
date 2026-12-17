// meshcheck - mesh integrity of the modelled hero flat (qa track).
//
//   meshcheck [--cfg data/scene.cfg] [--limits data/realism_limits.cfg] [--contacts out.json] [--verbose] [--selftest]
//
// Builds the hero flat exactly as tools/interiortest.cpp does (BuildBlock for the flat's block, BuildFacadeLife,
// BuildInteriors), takes every triangle whose three vertices carry VF_INDOOR (opaque and transparent lists), welds
// their vertices by position and splits them into connected pieces. Then:
//   floating   every piece must be held by something: pieces that touch (closest distance <= [mesh] touch) form
//              contact groups, and every group must reach non-indoor geometry (panels, frames, sills: the block the
//              flat is built into). A handle hanging in front of a door, or a lamp that misses its ceiling, forms a
//              group of its own and fails. Contact is vertex-to-triangle in both directions, then, for groups still
//              unheld, exact triangle-to-triangle distance (crossing edges, interpenetration).
//   open       after welding, an edge used by exactly one triangle is open. The scene pass culls back faces, so an
//              open edge lets the viewer look into the solid unless the omitted face is covered. Every sample along
//              each open edge (endpoints, midpoint and every <= [mesh] sample_step) must lie within [mesh] open of
//              a triangle of another piece or of non-indoor geometry. Collinear open edges of the same piece cover
//              each other (T-junctions in subdivided faces are not holes).
// Failures name the smallest layout box (scene.layoutBoxes, clearances excluded) that contains the piece, its
// material, centre, bounds and triangle count. Exemptions come only from [mesh] in data/realism_limits.cfg
// ("open.<label>" / "floating.<label>" = object <name substring> | reason, or material <name> | reason).
//
// A synthetic self-test runs first on every invocation (planted faults must be caught, clean cases must pass);
// each mismatch counts as a failing check. Exit code = number of failing checks (capped at 99), 100 = usage error.
#include "config.h"
#include "geometry/block_gen.h"
#include "geometry/facade_life.h"
#include "geometry/interior.h"
#include "geometry/interior_plan.h"
#include "geometry/mesh_builder.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
namespace fs = std::filesystem;
using sw::Config;
using sw::SceneGeometry;
using sw::geo::V3;
using sw::geo::Xform;
using sw::geo::Cross;
using sw::geo::Dot;
using sw::geo::Length;

constexpr uint32_t kNone = 0xffffffffu;

V3 P(const sw::float3& f) { return {f.x, f.y, f.z}; }
V3 Vmin(V3 a, V3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
V3 Vmax(V3 a, V3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float Comp(V3 v, int k) { return k == 0 ? v.x : (k == 1 ? v.y : v.z); }

std::string Fmt(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

std::string Lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

// ------------------------------------------------------------------ geometry queries
// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection, 5.1.5).
V3 ClosestOnTri(V3 p, V3 a, V3 b, V3 c)
{
    const V3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const V3 bp = p - b;
    const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const V3 cp = p - c;
    const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float den = va + vb + vc;
    if (std::fabs(den) < 1e-30f) return a;
    const float v = vb / den, w = vc / den;
    return a + ab * v + ac * w;
}

float DistPointTri(V3 p, V3 a, V3 b, V3 c) { return Length(p - ClosestOnTri(p, a, b, c)); }

float DistPointSeg(V3 p, V3 a, V3 b)
{
    const V3 ab = b - a;
    const float l2 = Dot(ab, ab);
    const float t = l2 > 1e-24f ? std::clamp(Dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return Length(p - (a + ab * t));
}

// Squared distance between segments p1q1 and p2q2 (Ericson 5.1.9).
float SegSegDist2(V3 p1, V3 q1, V3 p2, V3 q2)
{
    const V3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
    float s = 0, t = 0;
    const float eps = 1e-20f;
    if (a <= eps && e <= eps) return Dot(r, r);
    if (a <= eps)
        t = std::clamp(f / e, 0.0f, 1.0f);
    else
    {
        const float c = Dot(d1, r);
        if (e <= eps)
            s = std::clamp(-c / a, 0.0f, 1.0f);
        else
        {
            const float b = Dot(d1, d2), den = a * e - b * b;
            s = den > eps ? std::clamp((b * f - c * e) / den, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0)
            {
                t = 0;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            }
            else if (t > 1)
            {
                t = 1;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    const V3 d = (p1 + d1 * s) - (p2 + d2 * t);
    return Dot(d, d);
}

// Does segment pq cross triangle abc (Moller-Trumbore restricted to 0 <= t <= 1)?
bool SegHitsTri(V3 p, V3 q, V3 a, V3 b, V3 c)
{
    const V3 d = q - p, e1 = b - a, e2 = c - a, pv = Cross(d, e2);
    const float det = Dot(e1, pv);
    if (std::fabs(det) < 1e-18f) return false;
    const float inv = 1.0f / det;
    const V3 tv = p - a;
    const float u = Dot(tv, pv) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    const V3 qv = Cross(tv, e1);
    const float v = Dot(d, qv) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    const float t = Dot(e2, qv) * inv;
    return t >= 0.0f && t <= 1.0f;
}

// Exact distance between two triangles (0 when they intersect).
float TriTriDist(const V3* A, const V3* B)
{
    for (int i = 0; i < 3; ++i)
    {
        if (SegHitsTri(A[i], A[(i + 1) % 3], B[0], B[1], B[2])) return 0.0f;
        if (SegHitsTri(B[i], B[(i + 1) % 3], A[0], A[1], A[2])) return 0.0f;
    }
    float best = 1e30f;
    for (int i = 0; i < 3; ++i)
    {
        best = std::min(best, DistPointTri(A[i], B[0], B[1], B[2]));
        best = std::min(best, DistPointTri(B[i], A[0], A[1], A[2]));
        for (int j = 0; j < 3; ++j) best = std::min(best, std::sqrt(SegSegDist2(A[i], A[(i + 1) % 3], B[j], B[(j + 1) % 3])));
    }
    return best;
}

// ------------------------------------------------------------------ union-find
struct Dsu
{
    std::vector<uint32_t> p;
    explicit Dsu(size_t n) : p(n)
    {
        for (size_t i = 0; i < n; ++i) p[i] = static_cast<uint32_t>(i);
    }
    uint32_t Find(uint32_t x)
    {
        while (p[x] != x)
        {
            p[x] = p[p[x]];
            x = p[x];
        }
        return x;
    }
    bool Union(uint32_t a, uint32_t b)
    {
        a = Find(a);
        b = Find(b);
        if (a == b) return false;
        if (a < b) std::swap(a, b);   // smaller index becomes the root: deterministic
        p[a] = b;
        return true;
    }
};

// ------------------------------------------------------------------ uniform grid (CSR) over boxes
struct Grid
{
    V3 mn{};
    float h = 0.05f;
    int n[3] = {0, 0, 0};
    std::vector<uint32_t> start, items;

    void Init(V3 lo, V3 hi, float cell, size_t maxCells = 6000000)
    {
        mn = lo;
        h = cell;
        for (;;)
        {
            size_t total = 1;
            for (int k = 0; k < 3; ++k)
            {
                // Use the same cell coordinate as At/Range so the upper boundary is included.
                n[k] = Coord(Comp(hi, k), k) + 1;
                total *= static_cast<size_t>(n[k]);
            }
            if (total <= maxCells) break;
            h *= 1.25f;
        }
    }
    size_t Cells() const { return static_cast<size_t>(n[0]) * static_cast<size_t>(n[1]) * static_cast<size_t>(n[2]); }
    int Coord(float v, int k) const { return static_cast<int>(std::floor((v - Comp(mn, k)) / h)); }
    // Clamped cell range of box [a, b]; false when it misses the grid.
    bool Range(V3 a, V3 b, int lo[3], int hi[3]) const
    {
        for (int k = 0; k < 3; ++k)
        {
            lo[k] = Coord(Comp(a, k), k);
            hi[k] = Coord(Comp(b, k), k);
            if (hi[k] < 0 || lo[k] >= n[k]) return false;
            lo[k] = std::max(lo[k], 0);
            hi[k] = std::min(hi[k], n[k] - 1);
        }
        return true;
    }
    size_t Index(int x, int y, int z) const
    {
        return (static_cast<size_t>(z) * static_cast<size_t>(n[1]) + static_cast<size_t>(y)) * static_cast<size_t>(n[0]) + static_cast<size_t>(x);
    }
    // boxOf(i, a, b) gives item i's box (already grown by any query tolerance).
    template<class F>
    void Build(size_t count, F&& boxOf)
    {
        std::vector<uint32_t> cnt(Cells() + 1, 0);
        int lo[3], hi[3];
        V3 a, b;
        for (int pass = 0; pass < 2; ++pass)
        {
            for (size_t i = 0; i < count; ++i)
            {
                boxOf(i, a, b);
                if (!Range(a, b, lo, hi)) continue;
                for (int z = lo[2]; z <= hi[2]; ++z)
                    for (int y = lo[1]; y <= hi[1]; ++y)
                        for (int x = lo[0]; x <= hi[0]; ++x)
                        {
                            const size_t c = Index(x, y, z);
                            if (pass == 0)
                                ++cnt[c + 1];
                            else
                                items[cnt[c]++] = static_cast<uint32_t>(i);
                        }
            }
            if (pass == 0)
            {
                for (size_t c = 1; c < cnt.size(); ++c) cnt[c] += cnt[c - 1];
                start = cnt;
                items.assign(cnt.back(), 0);
            }
        }
    }
    // Items whose box contains p (p's own cell).
    bool At(V3 p, const uint32_t*& b, const uint32_t*& e) const
    {
        int c[3];
        for (int k = 0; k < 3; ++k)
        {
            c[k] = Coord(Comp(p, k), k);
            if (c[k] < 0 || c[k] >= n[k]) return false;
        }
        const size_t i = Index(c[0], c[1], c[2]);
        b = items.data() + start[i];
        e = items.data() + start[i + 1];
        return b != e;
    }
};

// ------------------------------------------------------------------ input: a triangle soup with metadata
struct Soup
{
    std::vector<V3> pos;
    std::vector<uint32_t> idx;          // 3 per triangle
    std::vector<uint8_t> indoor;        // per triangle: all three vertices carry VF_INDOOR
    std::vector<uint8_t> transparent;   // per triangle: from SceneGeometry::transparentIndices
    std::vector<uint32_t> mat;          // per triangle (first vertex's material)
    std::vector<SceneGeometry::LayoutBox> boxes;
    std::vector<std::string> matNames;
    bool hasLocal = false;
    Xform local;                        // block-local -> world (for reporting block-local coordinates)

    size_t Tris() const { return idx.size() / 3; }
    void Tri(size_t t, V3 out[3]) const
    {
        for (int k = 0; k < 3; ++k) out[k] = pos[idx[t * 3 + static_cast<size_t>(k)]];
    }
};

struct Settings
{
    float weld = 1e-4f;       // vertices closer than this are one vertex
    float touch = 0.002f;     // pieces closer than this touch
    float open = 0.002f;      // an open edge must lie this close to covering geometry
    float sampleStep = 0.1f;  // spacing of the samples along an open edge
    float margin = 0.05f;     // context geometry within this distance of the indoor bounds takes part
    bool collect = false;     // record every touching pair (the contact graph), not just enough to decide pass/fail
};

// One edge of the contact graph: pieces a < b touch (b == Result::pieces means non-indoor geometry, "ext").
struct Contact
{
    uint32_t a = 0, b = 0;
    float dist = 0;           // smallest distance found
    V3 at{};                  // where (a probe vertex, or a vertex of the crossing triangle)
    bool crossing = false;    // found only by the exact triangle-triangle pass (edges cross, interpenetration)
};

struct Allow
{
    std::string key, check, by, what, reason;
    int used = 0;
};

struct Finding
{
    std::string check;            // "floating" or "open"
    std::string object, kind;     // smallest containing layout box ("" if none)
    bool objectWhole = true;      // the box contains the whole piece (false: only its centre)
    std::string material;
    V3 mn{}, mx{}, at{};
    size_t tris = 0, pieces = 0, edges = 0;
    float length = 0, gap = -1;
    std::string allowedBy;
    std::vector<std::string> detail;   // --verbose: the first uncovered edges
};

struct Result
{
    size_t indoorTris = 0, contextTris = 0, pieces = 0, groups = 0, openEdges = 0, gridItems = 0;
    float gridCell = 0;
    std::vector<Finding> findings;
    // With Settings::collect: every piece (check = "piece", allowedBy = "held" or "floating") and every contact.
    std::vector<Finding> pieceInfo;
    std::vector<uint32_t> pieceGroup;
    std::vector<Contact> contacts;
};

// Smallest layout box (clearances excluded) containing all points; else the smallest containing their centre.
void NameObject(const Soup& s, const std::vector<V3>& pts, V3 centre, Finding& f)
{
    float best = 1e30f, bestC = 1e30f;
    int bi = -1, bc = -1;
    for (size_t i = 0; i < s.boxes.size(); ++i)
    {
        const auto& b = s.boxes[i];
        if (b.kind == "clearance") continue;
        const float a = b.yawDegrees * (3.14159265358979f / 180.0f);
        const V3 ax{std::cos(a), 0, -std::sin(a)}, az{std::sin(a), 0, std::cos(a)};
        const V3 c = P(b.center), he = P(b.halfExtent);
        const float tol = 0.01f;
        auto inside = [&](V3 p) {
            const V3 d = p - c;
            return std::fabs(Dot(d, ax)) <= he.x + tol && std::fabs(d.y) <= he.y + tol && std::fabs(Dot(d, az)) <= he.z + tol;
        };
        const float vol = he.x * he.y * he.z;
        if (vol < best && std::all_of(pts.begin(), pts.end(), inside))
        {
            best = vol;
            bi = static_cast<int>(i);
        }
        if (vol < bestC && inside(centre))
        {
            bestC = vol;
            bc = static_cast<int>(i);
        }
    }
    const int use = bi >= 0 ? bi : bc;
    f.objectWhole = bi >= 0;
    if (use >= 0)
    {
        f.object = s.boxes[static_cast<size_t>(use)].name;
        f.kind = s.boxes[static_cast<size_t>(use)].kind;
    }
}

std::string MatName(const Soup& s, uint32_t m)
{
    return m < s.matNames.size() ? s.matNames[m] : Fmt("material%u", m);
}

// ------------------------------------------------------------------ the analysis
Result Analyse(const Soup& s, const Settings& st)
{
    Result R;
    const size_t nt = s.Tris();
    std::vector<V3> tmn(nt), tmx(nt);
    std::vector<uint8_t> degenerate(nt, 0);
    V3 imn{1e30f, 1e30f, 1e30f}, imx{-1e30f, -1e30f, -1e30f};
    for (size_t t = 0; t < nt; ++t)
    {
        V3 v[3];
        s.Tri(t, v);
        tmn[t] = Vmin(v[0], Vmin(v[1], v[2]));
        tmx[t] = Vmax(v[0], Vmax(v[1], v[2]));
        degenerate[t] = Length(Cross(v[1] - v[0], v[2] - v[0])) < 1e-12f;
        if (s.indoor[t])
        {
            imn = Vmin(imn, tmn[t]);
            imx = Vmax(imx, tmx[t]);
            ++R.indoorTris;
        }
    }
    if (R.indoorTris == 0) return R;
    const V3 g{st.margin, st.margin, st.margin};
    const V3 rmn = imn - g, rmx = imx + g;
    auto inRegion = [&](size_t t) {
        return tmx[t].x >= rmn.x && tmn[t].x <= rmx.x && tmx[t].y >= rmn.y && tmn[t].y <= rmx.y && tmx[t].z >= rmn.z && tmn[t].z <= rmx.z;
    };

    // ---- weld indoor vertices (0.1 mm): snap to a grid, look in the 27 neighbouring cells for a representative
    std::vector<uint32_t> weldOf(s.pos.size(), kNone);
    std::vector<V3> wpos;
    {
        std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
        cells.reserve(R.indoorTris * 2);
        auto q = [&](float v, float o) { return static_cast<int64_t>(std::floor((v - o) / st.weld)); };
        auto key = [](int64_t x, int64_t y, int64_t z) {
            return (static_cast<uint64_t>(x) & 0x1fffffull) | ((static_cast<uint64_t>(y) & 0x1fffffull) << 21) |
                   ((static_cast<uint64_t>(z) & 0x1fffffull) << 42);
        };
        for (size_t t = 0; t < nt; ++t)
        {
            if (!s.indoor[t]) continue;
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t vi = s.idx[t * 3 + static_cast<size_t>(k)];
                if (weldOf[vi] != kNone) continue;
                const V3 p = s.pos[vi];
                const int64_t cx = q(p.x, rmn.x), cy = q(p.y, rmn.y), cz = q(p.z, rmn.z);
                uint32_t found = kNone;
                for (int dz = -1; dz <= 1 && found == kNone; ++dz)
                    for (int dy = -1; dy <= 1 && found == kNone; ++dy)
                        for (int dx = -1; dx <= 1 && found == kNone; ++dx)
                        {
                            auto it = cells.find(key(cx + dx, cy + dy, cz + dz));
                            if (it == cells.end()) continue;
                            for (uint32_t w : it->second)
                                if (Length(wpos[w] - p) <= st.weld)
                                {
                                    found = w;
                                    break;
                                }
                        }
                if (found == kNone)
                {
                    found = static_cast<uint32_t>(wpos.size());
                    wpos.push_back(p);
                    cells[key(cx, cy, cz)].push_back(found);
                }
                weldOf[vi] = found;
            }
        }
    }
    auto W = [&](size_t t, int k) { return weldOf[s.idx[t * 3 + static_cast<size_t>(k)]]; };

    // ---- pieces: connected components of indoor triangles through shared welded vertices
    std::vector<uint32_t> pieceOfW(wpos.size(), kNone);
    std::vector<uint32_t> owner(nt, kNone);   // piece id, EXT for context geometry, kNone if not taking part
    uint32_t nPieces = 0;
    {
        Dsu d(wpos.size());
        for (size_t t = 0; t < nt; ++t)
            if (s.indoor[t])
            {
                d.Union(W(t, 0), W(t, 1));
                d.Union(W(t, 0), W(t, 2));
            }
        std::vector<uint32_t> rootId(wpos.size(), kNone);
        for (size_t t = 0; t < nt; ++t)   // number pieces in triangle order: deterministic
        {
            if (!s.indoor[t]) continue;
            const uint32_t r = d.Find(W(t, 0));
            if (rootId[r] == kNone) rootId[r] = nPieces++;
            owner[t] = rootId[r];
        }
        for (size_t w = 0; w < wpos.size(); ++w) pieceOfW[w] = rootId[d.Find(static_cast<uint32_t>(w))];
    }
    const uint32_t EXT = nPieces;
    for (size_t t = 0; t < nt; ++t)
        if (!s.indoor[t] && inRegion(t))
        {
            owner[t] = EXT;
            ++R.contextTris;
        }
    R.pieces = nPieces;

    // ---- triangle grid (boxes grown by the larger tolerance, so a point query needs only its own cell)
    const float qtol = std::max(st.touch, st.open);
    std::vector<uint32_t> gtris;   // triangles in the grid
    for (size_t t = 0; t < nt; ++t)
        if (owner[t] != kNone && !degenerate[t]) gtris.push_back(static_cast<uint32_t>(t));
    Grid grid;
    grid.Init(rmn, rmx, 0.05f);
    const V3 qg{qtol, qtol, qtol};
    grid.Build(gtris.size(), [&](size_t i, V3& a, V3& b) {
        a = tmn[gtris[i]] - qg;
        b = tmx[gtris[i]] + qg;
    });
    R.gridItems = grid.items.size();
    R.gridCell = grid.h;
    auto triPts = [&](uint32_t t, V3 out[3]) { s.Tri(t, out); };

    // ---- contact graph: vertex-to-triangle in both directions (every probe vertex against every other owner)
    Dsu contact(static_cast<size_t>(nPieces) + 1);
    // Contact graph edges (only with st.collect; otherwise the union-find alone decides, skipping known pairs).
    std::unordered_map<uint64_t, uint32_t> pairIndex;
    auto pairKey = [](uint32_t a, uint32_t b) { return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b); };
    auto known = [&](uint32_t a, uint32_t b) {
        return st.collect ? pairIndex.count(pairKey(a, b)) != 0 : contact.Find(a) == contact.Find(b);
    };
    auto record = [&](uint32_t a, uint32_t b, float d, V3 at, bool crossing) {
        contact.Union(a, b);
        if (!st.collect) return;
        auto it = pairIndex.find(pairKey(a, b));
        if (it == pairIndex.end())
        {
            pairIndex.emplace(pairKey(a, b), static_cast<uint32_t>(R.contacts.size()));
            R.contacts.push_back({std::min(a, b), std::max(a, b), d, at, crossing});
        }
        else if (d < R.contacts[it->second].dist)
        {
            R.contacts[it->second].dist = d;
            R.contacts[it->second].at = at;
        }
    };
    auto probe = [&](V3 p, uint32_t o) {
        const uint32_t *b, *e;
        if (!grid.At(p, b, e)) return;
        for (; b != e; ++b)
        {
            const uint32_t t = gtris[*b];
            const uint32_t ot = owner[t];
            if (ot == o || (!st.collect && contact.Find(ot) == contact.Find(o))) continue;
            V3 v[3];
            triPts(t, v);
            const float d = DistPointTri(p, v[0], v[1], v[2]);
            if (d <= st.touch) record(ot, o, d, p, false);
        }
    };
    for (size_t w = 0; w < wpos.size(); ++w) probe(wpos[w], pieceOfW[w]);
    {
        std::vector<uint8_t> seen(s.pos.size(), 0);
        for (size_t t = 0; t < nt; ++t)
        {
            if (owner[t] != EXT) continue;
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t vi = s.idx[t * 3 + static_cast<size_t>(k)];
                if (seen[vi]) continue;
                seen[vi] = 1;
                const V3 p = s.pos[vi];
                if (p.x < rmn.x || p.y < rmn.y || p.z < rmn.z || p.x > rmx.x || p.y > rmx.y || p.z > rmx.z) continue;
                probe(p, EXT);
            }
        }
    }

    // triangles per piece (CSR)
    std::vector<uint32_t> pstart(static_cast<size_t>(nPieces) + 1, 0), ptris;
    for (size_t t = 0; t < nt; ++t)
        if (s.indoor[t]) ++pstart[owner[t] + 1];
    for (size_t i = 1; i < pstart.size(); ++i) pstart[i] += pstart[i - 1];
    ptris.resize(pstart.back());
    {
        std::vector<uint32_t> fill(pstart.begin(), pstart.end() - 1);
        for (size_t t = 0; t < nt; ++t)
            if (s.indoor[t]) ptris[fill[owner[t]]++] = static_cast<uint32_t>(t);
    }

    // ---- exact triangle-triangle pass for groups not yet held (crossing edges, one solid inside another). With
    // st.collect it runs over every piece, so the contact graph also has the crossings between held pieces.
    std::vector<uint32_t> stamp(nt, kNone);
    uint32_t visit = 0;
    for (bool changed = true; changed;)
    {
        changed = false;
        for (uint32_t pc = 0; pc < nPieces; ++pc)
        {
            if (!st.collect && contact.Find(pc) == contact.Find(EXT)) continue;
            bool merged = false;
            for (uint32_t i = pstart[pc]; i < pstart[pc + 1] && !merged; ++i)
            {
                const uint32_t t = ptris[i];
                if (degenerate[t]) continue;
                int lo[3], hi[3];
                if (!grid.Range(tmn[t] - qg, tmx[t] + qg, lo, hi)) continue;
                V3 A[3];
                triPts(t, A);
                ++visit;
                for (int z = lo[2]; z <= hi[2] && !merged; ++z)
                    for (int y = lo[1]; y <= hi[1] && !merged; ++y)
                        for (int x = lo[0]; x <= hi[0] && !merged; ++x)
                        {
                            const size_t c = grid.Index(x, y, z);
                            for (uint32_t j = grid.start[c]; j < grid.start[c + 1]; ++j)
                            {
                                const uint32_t t2 = gtris[grid.items[j]];
                                if (stamp[t2] == visit) continue;
                                stamp[t2] = visit;
                                const uint32_t o2 = owner[t2];
                                if (o2 == pc || known(o2, pc)) continue;
                                if (tmx[t2].x < tmn[t].x - st.touch || tmn[t2].x > tmx[t].x + st.touch || tmx[t2].y < tmn[t].y - st.touch ||
                                    tmn[t2].y > tmx[t].y + st.touch || tmx[t2].z < tmn[t].z - st.touch || tmn[t2].z > tmx[t].z + st.touch)
                                    continue;
                                V3 B[3];
                                triPts(t2, B);
                                const float d = TriTriDist(A, B);
                                if (d <= st.touch)
                                {
                                    record(o2, pc, d, A[0], true);
                                    changed = !st.collect;   // collect mode visits every piece once anyway
                                    merged = !st.collect;
                                    if (merged) break;
                                }
                            }
                        }
            }
        }
    }

    auto majorityMat = [&](const std::vector<uint32_t>& tris) {
        std::vector<size_t> c;
        for (uint32_t t : tris)
        {
            if (s.mat[t] >= c.size()) c.resize(s.mat[t] + 1, 0);
            ++c[s.mat[t]];
        }
        return static_cast<uint32_t>(std::max_element(c.begin(), c.end()) - c.begin());
    };
    auto describe = [&](const std::vector<uint32_t>& tris, Finding& f) {
        std::vector<V3> pts;
        f.mn = {1e30f, 1e30f, 1e30f};
        f.mx = {-1e30f, -1e30f, -1e30f};
        for (uint32_t t : tris)
            for (int k = 0; k < 3; ++k)
            {
                const V3 p = s.pos[s.idx[t * 3 + static_cast<size_t>(k)]];
                pts.push_back(p);
                f.mn = Vmin(f.mn, p);
                f.mx = Vmax(f.mx, p);
            }
        f.tris = tris.size();
        f.material = MatName(s, majorityMat(tris));
        NameObject(s, pts, (f.mn + f.mx) * 0.5f, f);
    };

    // ---- floating groups
    {
        std::vector<std::vector<uint32_t>> groups(static_cast<size_t>(nPieces) + 1);
        const uint32_t held = contact.Find(EXT);
        std::vector<uint32_t> groupOrder;
        for (uint32_t pc = 0; pc < nPieces; ++pc)
        {
            const uint32_t r = contact.Find(pc);
            if (groups[r].empty()) groupOrder.push_back(r);
            groups[r].push_back(pc);
        }
        R.groups = groupOrder.size();
        for (uint32_t r : groupOrder)
        {
            if (r == held) continue;
            Finding f;
            f.check = "floating";
            f.pieces = groups[r].size();
            std::vector<uint32_t> tris;
            for (uint32_t pc : groups[r])
                for (uint32_t i = pstart[pc]; i < pstart[pc + 1]; ++i) tris.push_back(ptris[i]);
            describe(tris, f);
            f.at = (f.mn + f.mx) * 0.5f;
            // gap: nearest geometry outside the group within 0.25 m of its vertices
            const float reach = 0.25f;
            float gap = 1e30f;
            std::vector<uint8_t> inGroup(static_cast<size_t>(nPieces) + 1, 0);
            for (uint32_t pc : groups[r]) inGroup[pc] = 1;
            std::vector<uint8_t> seenT(nt, 0);
            std::vector<uint32_t> verts;
            for (uint32_t t : tris)
                for (int k = 0; k < 3; ++k) verts.push_back(W(t, k));
            std::sort(verts.begin(), verts.end());
            verts.erase(std::unique(verts.begin(), verts.end()), verts.end());
            if (verts.size() <= 20000)
                for (uint32_t w : verts)
                {
                    const V3 p = wpos[w];
                    int lo[3], hi[3];
                    if (!grid.Range(p - V3{reach, reach, reach}, p + V3{reach, reach, reach}, lo, hi)) continue;
                    for (int z = lo[2]; z <= hi[2]; ++z)
                        for (int y = lo[1]; y <= hi[1]; ++y)
                            for (int x = lo[0]; x <= hi[0]; ++x)
                            {
                                const size_t c = grid.Index(x, y, z);
                                for (uint32_t j = grid.start[c]; j < grid.start[c + 1]; ++j)
                                {
                                    const uint32_t t2 = gtris[grid.items[j]];
                                    if (inGroup[owner[t2]]) continue;
                                    V3 B[3];
                                    triPts(t2, B);
                                    gap = std::min(gap, DistPointTri(p, B[0], B[1], B[2]));
                                }
                            }
                }
            f.gap = gap < 1e29f ? gap : -1.0f;
            R.findings.push_back(f);
        }
    }

    if (st.collect)
    {
        const uint32_t held = contact.Find(EXT);
        for (uint32_t pc = 0; pc < nPieces; ++pc)
        {
            Finding f;
            f.check = "piece";
            f.pieces = 1;
            std::vector<uint32_t> tris(ptris.begin() + pstart[pc], ptris.begin() + pstart[pc + 1]);
            describe(tris, f);
            f.at = (f.mn + f.mx) * 0.5f;
            f.allowedBy = contact.Find(pc) == held ? "held" : "floating";
            R.pieceInfo.push_back(f);
            R.pieceGroup.push_back(contact.Find(pc));
        }
    }

    // ---- open edges
    struct Edge
    {
        uint64_t key;
        uint32_t piece;
    };
    std::vector<Edge> edges;
    for (size_t t = 0; t < nt; ++t)
    {
        if (!s.indoor[t]) continue;
        const uint32_t w[3] = {W(t, 0), W(t, 1), W(t, 2)};
        if (w[0] == w[1] || w[1] == w[2] || w[0] == w[2]) continue;   // collapsed by the weld
        for (int k = 0; k < 3; ++k)
        {
            const uint32_t a = std::min(w[k], w[(k + 1) % 3]), b = std::max(w[k], w[(k + 1) % 3]);
            edges.push_back({(static_cast<uint64_t>(a) << 32) | b, owner[t]});
        }
    }
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.key < b.key; });
    std::vector<Edge> open;
    for (size_t i = 0; i < edges.size();)
    {
        size_t j = i + 1;
        while (j < edges.size() && edges[j].key == edges[i].key) ++j;
        if (j - i == 1) open.push_back(edges[i]);
        i = j;
    }
    R.openEdges = open.size();
    auto ea = [&](const Edge& e) { return wpos[static_cast<uint32_t>(e.key >> 32)]; };
    auto eb = [&](const Edge& e) { return wpos[static_cast<uint32_t>(e.key & 0xffffffffull)]; };
    Grid egrid;
    egrid.Init(rmn, rmx, 0.05f);
    const V3 og{st.open, st.open, st.open};
    egrid.Build(open.size(), [&](size_t i, V3& a, V3& b) {
        a = Vmin(ea(open[i]), eb(open[i])) - og;
        b = Vmax(ea(open[i]), eb(open[i])) + og;
    });
    auto covered = [&](V3 p, uint32_t piece, size_t self) {
        const uint32_t *b, *e;
        if (grid.At(p, b, e))
            for (; b != e; ++b)
            {
                const uint32_t t = gtris[*b];
                if (owner[t] == piece) continue;
                V3 v[3];
                triPts(t, v);
                if (DistPointTri(p, v[0], v[1], v[2]) <= st.open) return true;
            }
        if (egrid.At(p, b, e))
        {
            const V3 d0 = eb(open[self]) - ea(open[self]);
            for (; b != e; ++b)
            {
                if (*b == self || open[*b].piece != piece) continue;
                const V3 a2 = ea(open[*b]), b2 = eb(open[*b]);
                const V3 d1 = b2 - a2;
                const float cr = Length(Cross(d0, d1)), l = Length(d0) * Length(d1);
                if (cr > 0.01f * l) continue;   // not collinear: a corner of a hole, not a T-junction
                if (DistPointSeg(p, a2, b2) <= st.open) return true;
            }
        }
        return false;
    };
    std::vector<std::vector<uint32_t>> badEdges(nPieces);
    for (size_t i = 0; i < open.size(); ++i)
    {
        const V3 a = ea(open[i]), b = eb(open[i]);
        const float len = Length(b - a);
        const int segs = std::max(2, static_cast<int>(std::ceil(len / st.sampleStep)));
        bool ok = true;
        for (int k = 0; k <= segs && ok; ++k)
            ok = covered(a + (b - a) * (static_cast<float>(k) / static_cast<float>(segs)), open[i].piece, i);
        if (!ok) badEdges[open[i].piece].push_back(static_cast<uint32_t>(i));
    }
    for (uint32_t pc = 0; pc < nPieces; ++pc)
    {
        if (badEdges[pc].empty()) continue;
        Finding f;
        f.check = "open";
        f.pieces = 1;
        std::vector<uint32_t> tris(ptris.begin() + pstart[pc], ptris.begin() + pstart[pc + 1]);
        describe(tris, f);
        f.edges = badEdges[pc].size();
        for (uint32_t i : badEdges[pc]) f.length += Length(eb(open[i]) - ea(open[i]));
        const Edge& e0 = open[badEdges[pc][0]];
        f.at = (ea(e0) + eb(e0)) * 0.5f;
        for (size_t k = 0; k < std::min<size_t>(6, badEdges[pc].size()); ++k)
        {
            const Edge& e = open[badEdges[pc][k]];
            const V3 a = ea(e), b = eb(e), m = (a + b) * 0.5f;
            // nearest geometry of another piece (or the building) to the edge's midpoint, within 0.1 m
            float near = 1e30f;
            int lo[3], hi[3];
            const V3 r{0.1f, 0.1f, 0.1f};
            if (grid.Range(m - r, m + r, lo, hi))
                for (int z = lo[2]; z <= hi[2]; ++z)
                    for (int y = lo[1]; y <= hi[1]; ++y)
                        for (int x = lo[0]; x <= hi[0]; ++x)
                        {
                            const size_t c = grid.Index(x, y, z);
                            for (uint32_t j = grid.start[c]; j < grid.start[c + 1]; ++j)
                            {
                                const uint32_t t2 = gtris[grid.items[j]];
                                if (owner[t2] == pc) continue;
                                V3 B[3];
                                triPts(t2, B);
                                near = std::min(near, DistPointTri(m, B[0], B[1], B[2]));
                            }
                        }
            f.detail.push_back(Fmt("edge (%.4f, %.4f, %.4f)-(%.4f, %.4f, %.4f), %.3f m; other geometry at the midpoint: %s", a.x, a.y, a.z, b.x, b.y,
                                   b.z, Length(b - a), near < 1e29f ? Fmt("%.4f m", near).c_str() : "none within 0.1 m"));
        }        R.findings.push_back(f);
    }
    return R;
}

// ------------------------------------------------------------------ allow-list ([mesh] in realism_limits.cfg)
bool LoadSettings(const Config& L, Settings& st, std::vector<Allow>& allow, std::vector<std::string>& errors)
{
    auto readDistance = [&](const char* key, float& setting, bool allowZero = false) {
        if (!L.Has("mesh", key)) return;
        const std::string value = L.Str("mesh", key);
        char* end = nullptr;
        errno = 0;
        const float distance = std::strtof(value.c_str(), &end);
        if (end != value.c_str() + value.size() || end == value.c_str() || errno == ERANGE ||
            !std::isfinite(distance) || (allowZero ? distance < 0.0f : distance <= 0.0f))
        {
            errors.push_back(std::string("[mesh] ") + key + (allowZero ? " must be finite and nonnegative" : " must be finite and positive"));
            return;
        }
        setting = distance;
    };
    readDistance("weld", st.weld);
    readDistance("touch", st.touch);
    readDistance("open", st.open);
    readDistance("sample_step", st.sampleStep);
    readDistance("context_margin", st.margin, true);
    for (const std::string& k : L.Keys("mesh"))
    {
        const size_t dot = k.find('.');
        if (dot == std::string::npos) continue;
        Allow a;
        a.key = k;
        a.check = k.substr(0, dot);
        const std::string v = L.Str("mesh", k);
        const size_t bar = v.find('|');
        const std::string head = Trim(v.substr(0, bar));
        a.reason = bar == std::string::npos ? "" : Trim(v.substr(bar + 1));
        const size_t sp = head.find(' ');
        a.by = Lower(Trim(head.substr(0, sp)));
        a.what = sp == std::string::npos ? "" : Lower(Trim(head.substr(sp + 1)));
        if ((a.check != "open" && a.check != "floating") || (a.by != "object" && a.by != "material") || a.what.empty() || a.reason.empty())
        {
            errors.push_back("[mesh] " + k + " = " + v + ": expected open.<label> or floating.<label> = object|material <name> | <reason>");
            continue;
        }
        allow.push_back(a);
    }
    return errors.empty();
}

void ApplyAllow(Result& r, std::vector<Allow>& allow)
{
    for (Finding& f : r.findings)
        for (Allow& a : allow)
        {
            if (a.check != f.check) continue;
            const bool hit = a.by == "object" ? Lower(f.object).find(a.what) != std::string::npos : Lower(f.material) == a.what;
            if (!hit) continue;
            f.allowedBy = a.key;
            ++a.used;
            break;
        }
}

void Print(const Soup& s, const Finding& f, bool exempt, bool verbose = false)
{
    std::string obj = f.object.empty() ? std::string("(no layout box)") : f.object + " (" + f.kind + (f.objectWhole ? ")" : ", centre only)");
    const V3 c = (f.mn + f.mx) * 0.5f;
    std::string where = Fmt("centre (%.3f, %.3f, %.3f), AABB (%.3f, %.3f, %.3f)-(%.3f, %.3f, %.3f)", c.x, c.y, c.z, f.mn.x, f.mn.y, f.mn.z,
                            f.mx.x, f.mx.y, f.mx.z);
    if (s.hasLocal)
    {
        const V3 l = s.local.InvPoint(f.at);
        where += Fmt(", block-local (%.3f, %.3f, %.3f)", l.x, l.y, l.z);
    }
    const char* tag = exempt ? "EXEMPT" : "FAIL";
    if (f.check == "floating")
        std::printf("%s [floating] %s: %zu piece(s), %zu tris, %s; held by nothing (nearest other geometry %s); %s%s%s\n", tag, obj.c_str(),
                    f.pieces, f.tris, f.material.c_str(), f.gap >= 0 ? Fmt("%.3f m", f.gap).c_str() : "> 0.25 m", where.c_str(),
                    exempt ? " - allowed by " : "", exempt ? f.allowedBy.c_str() : "");
    else
        std::printf("%s [open] %s: %zu uncovered open edge(s), %.3f m, in a piece of %zu tris, %s; first at (%.3f, %.3f, %.3f); %s%s%s\n", tag,
                    obj.c_str(), f.edges, f.length, f.tris, f.material.c_str(), f.at.x, f.at.y, f.at.z, where.c_str(),
                    exempt ? " - allowed by " : "", exempt ? f.allowedBy.c_str() : "");
    if (verbose)
        for (const std::string& d : f.detail) std::printf("      %s\n", d.c_str());
}

// ------------------------------------------------------------------ contact graph export (--contacts out.json)
// Pieces (welded connected parts) and every touching pair, in world metres. Meant as the seed of a physics joint
// graph: a piece is a rigid part, a contact a joint candidate, "ext" the building that holds everything.
std::string JsonStr(const std::string& s)
{
    std::string o = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o + "\"";
}

bool WriteContacts(const char* path, const Result& r, const Settings& st)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    std::fprintf(f, "{\n  \"about\": \"meshcheck contact graph: pieces are welded connected parts of the VF_INDOOR mesh; a contact "
                    "joins two pieces closer than touch (b = \\\"ext\\\": the non-indoor building)\",\n");
    std::fprintf(f, "  \"touch\": %.4f, \"weld\": %.5f,\n  \"pieces\": [\n", st.touch, st.weld);
    for (size_t i = 0; i < r.pieceInfo.size(); ++i)
    {
        const Finding& p = r.pieceInfo[i];
        std::fprintf(f,
                     "    {\"id\": %zu, \"object\": %s, \"kind\": %s, \"material\": %s, \"tris\": %zu, \"group\": %u, \"held\": %s, "
                     "\"min\": [%.4f, %.4f, %.4f], \"max\": [%.4f, %.4f, %.4f]}%s\n",
                     i, JsonStr(p.object).c_str(), JsonStr(p.kind).c_str(), JsonStr(p.material).c_str(), p.tris, r.pieceGroup[i],
                     p.allowedBy == "held" ? "true" : "false", p.mn.x, p.mn.y, p.mn.z, p.mx.x, p.mx.y, p.mx.z,
                     i + 1 < r.pieceInfo.size() ? "," : "");
    }
    std::fprintf(f, "  ],\n  \"contacts\": [\n");
    for (size_t i = 0; i < r.contacts.size(); ++i)
    {
        const Contact& c = r.contacts[i];
        const std::string b = c.b == r.pieces ? std::string("\"ext\"") : std::to_string(c.b);
        std::fprintf(f, "    {\"a\": %u, \"b\": %s, \"dist\": %.5f, \"at\": [%.4f, %.4f, %.4f], \"crossing\": %s}%s\n", c.a, b.c_str(), c.dist,
                     c.at.x, c.at.y, c.at.z, c.crossing ? "true" : "false", i + 1 < r.contacts.size() ? "," : "");
    }
    std::fprintf(f, "  ]\n}\n");
    std::fclose(f);
    return true;
}

// ------------------------------------------------------------------ self-test
struct SoupBuilder
{
    Soup s;
    bool indoor = true;
    uint32_t mat = 18;
    void Tri(V3 a, V3 b, V3 c)
    {
        const uint32_t base = static_cast<uint32_t>(s.pos.size());
        s.pos.push_back(a);
        s.pos.push_back(b);
        s.pos.push_back(c);
        for (uint32_t k = 0; k < 3; ++k) s.idx.push_back(base + k);
        s.indoor.push_back(indoor ? 1 : 0);
        s.transparent.push_back(0);
        s.mat.push_back(mat);
    }
    void Quad(V3 a, V3 b, V3 c, V3 d)
    {
        Tri(a, b, c);
        Tri(a, c, d);
    }
    // Axis-aligned box with separate vertices per face (as MeshBuilder emits it); skip = sw::geo::F_* mask.
    void Box(V3 a, V3 b, uint32_t skip = 0)
    {
        using namespace sw::geo;
        auto c = [&](int i) { return V3{(i & 1) ? b.x : a.x, (i & 2) ? b.y : a.y, (i & 4) ? b.z : a.z}; };
        if (!(skip & F_NX)) Quad(c(0), c(4), c(6), c(2));
        if (!(skip & F_PX)) Quad(c(1), c(3), c(7), c(5));
        if (!(skip & F_NY)) Quad(c(0), c(1), c(5), c(4));
        if (!(skip & F_PY)) Quad(c(2), c(6), c(7), c(3));
        if (!(skip & F_NZ)) Quad(c(0), c(2), c(3), c(1));
        if (!(skip & F_PZ)) Quad(c(4), c(5), c(7), c(6));
    }
    // Capped tube along a polyline (square-ish cross section is enough for contact and closure).
    void Tube(const std::vector<V3>& pts, float r, int sides)
    {
        const float kTau = 6.28318530718f;
        std::vector<std::vector<V3>> rings;
        for (size_t i = 0; i < pts.size(); ++i)
        {
            const V3 d = sw::geo::Normalize(pts[std::min(i + 1, pts.size() - 1)] - pts[i > 0 ? i - 1 : 0]);
            const V3 u = sw::geo::AnyPerp(d), v = Cross(d, u);
            std::vector<V3> ring;
            for (int k = 0; k < sides; ++k)
            {
                const float a = kTau * static_cast<float>(k) / static_cast<float>(sides);
                ring.push_back(pts[i] + u * (r * std::cos(a)) + v * (r * std::sin(a)));
            }
            rings.push_back(ring);
        }
        const size_t n = static_cast<size_t>(sides);
        for (size_t i = 0; i + 1 < rings.size(); ++i)
            for (size_t k = 0; k < n; ++k) Quad(rings[i][k], rings[i][(k + 1) % n], rings[i + 1][(k + 1) % n], rings[i + 1][k]);
        for (size_t k = 0; k < n; ++k)
        {
            Tri(pts.front(), rings.front()[(k + 1) % n], rings.front()[k]);
            Tri(pts.back(), rings.back()[k], rings.back()[(k + 1) % n]);
        }
    }
    void Layout(const std::string& name, V3 mn, V3 mx)
    {
        const V3 c = (mn + mx) * 0.5f, h = (mx - mn) * 0.5f;
        s.boxes.push_back({name, "furniture", {c.x, c.y, c.z}, {h.x, h.y, h.z}, 0.0f});
    }
};

struct Case
{
    const char* name;
    int floating, open;
    const char* object;   // expected object name of the first failure ("" = not checked)
    Soup soup;
};

std::vector<Case> SelfTestCases()
{
    using namespace sw::geo;
    // Every case stands in a corner of a non-indoor room shell: floor y = 0 and wall x = 0.
    auto room = [](SoupBuilder& b) {
        b.indoor = false;
        b.mat = 0;
        b.Quad({0, 0, 0}, {0, 0, 4}, {4, 0, 4}, {4, 0, 0});
        b.Quad({0, 0, 0}, {0, 3, 0}, {0, 3, 4}, {0, 0, 4});
        b.indoor = true;
        b.mat = 18;
    };
    // A door leaf on the wall, closed box, 18 mm thick.
    auto door = [](SoupBuilder& b) {
        b.Box({0.0f, 0.1f, 0.2f}, {0.018f, 0.8f, 0.6f});
        b.Layout("unit", {0.0f, 0.0f, 0.1f}, {0.2f, 1.0f, 0.7f});
    };
    auto handle = [](SoupBuilder& b, float x0) {
        b.mat = 20;
        b.Tube({{x0, 0.5f, 0.35f}, {0.06f, 0.5f, 0.35f}, {0.06f, 0.5f, 0.45f}, {x0, 0.5f, 0.45f}}, 0.005f, 6);
        b.Layout("unit_handle", {0.0f, 0.49f, 0.34f}, {0.07f, 0.51f, 0.46f});
        b.mat = 18;
    };
    std::vector<Case> cs;
    {
        SoupBuilder b;
        room(b);
        door(b);
        handle(b, 0.038f);   // ends 2 cm in front of the door face (x = 0.018)
        cs.push_back({"handle 2 cm in front of its door", 1, 0, "unit_handle", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        door(b);
        handle(b, 0.018f);   // ends on the door face
        cs.push_back({"handle touching its door", 0, 0, "", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        b.Box({1.0f, 0.0f, 1.0f}, {1.5f, 0.4f, 1.5f}, F_PX);   // side face missing, nothing beside it
        b.Layout("seat", {1.0f, 0.0f, 1.0f}, {1.5f, 0.4f, 1.5f});
        cs.push_back({"box missing a side face in the open", 0, 1, "seat", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        b.Box({0.0f, 0.0f, 2.0f}, {0.4f, 0.8f, 2.5f}, F_NX | F_NY);   // back face flush on the wall, bottom on the floor
        cs.push_back({"box with its back face omitted against a wall", 0, 0, "", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        b.Box({2.0f, 0.3f, 2.0f}, {2.4f, 0.5f, 2.4f});   // two boxes touching each other, 0.3 m above the floor
        b.Box({2.4f, 0.3f, 2.0f}, {2.6f, 0.6f, 2.4f});
        b.Layout("shelf_pair", {2.0f, 0.3f, 2.0f}, {2.6f, 0.6f, 2.4f});
        cs.push_back({"two touching boxes hovering together", 1, 0, "shelf_pair", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        // Closed box on the floor whose top is split into two quads with a mid vertex on the +Z edge only:
        // the side face's single top edge meets two top edges (a T-junction, not a hole).
        const float x0 = 3.0f, x1 = 3.5f, xm = 3.25f, z0 = 1.0f, z1 = 1.5f, y1 = 0.5f;
        b.Box({x0, 0.0f, z0}, {x1, y1, z1}, F_PY);
        b.Tri({x0, y1, z0}, {x0, y1, z1}, {xm, y1, z1});
        b.Tri({x0, y1, z0}, {xm, y1, z1}, {x1, y1, z0});
        b.Tri({x1, y1, z0}, {xm, y1, z1}, {x1, y1, z1});
        cs.push_back({"closed box with a T-junction", 0, 0, "", b.s});
    }
    {
        SoupBuilder b;
        room(b);
        // A rod pushed through a closed box: no vertex of either lies near the other's triangles.
        b.Box({1.0f, 0.0f, 3.0f}, {1.4f, 0.6f, 3.4f});
        b.Tube({{0.8f, 0.3f, 3.2f}, {1.6f, 0.3f, 3.2f}}, 0.01f, 6);
        cs.push_back({"rod pushed through a box", 0, 0, "", b.s});
    }
    for (Case& c : cs)
    {
        c.soup.matNames = {"panel"};
        c.soup.matNames.resize(21, "?");
        c.soup.matNames[18] = "wood";
        c.soup.matNames[20] = "metal";
    }
    return cs;
}

int RunSelfTest(const Settings& st, bool verbose)
{
    int bad = 0;
    for (const Case& c : SelfTestCases())
    {
        Result r = Analyse(c.soup, st);
        int fl = 0, op = 0;
        const Finding* first = nullptr;
        for (const Finding& f : r.findings)
        {
            (f.check == "floating" ? fl : op)++;
            if (!first) first = &f;
        }
        bool ok = fl == c.floating && op == c.open;
        if (ok && c.object[0] && (!first || first->object != c.object)) ok = false;
        if (!ok || verbose)
            std::printf("selftest %-48s expected %d floating, %d open%s%s; got %d, %d%s%s: %s\n", c.name, c.floating, c.open,
                        c.object[0] ? " on " : "", c.object, fl, op, first ? " on " : "", first ? first->object.c_str() : "", ok ? "ok" : "MISMATCH");
        if (!ok)
        {
            ++bad;
            for (const Finding& f : r.findings) Print(c.soup, f, false);
        }
    }
    return bad;
}

// ------------------------------------------------------------------ the hero flat
fs::path FindData(const char* exe, const char* name)
{
    std::error_code ec;
    for (fs::path p = fs::absolute(exe, ec).parent_path(); !p.empty(); p = p.parent_path())
    {
        const auto c = p / "data" / name;
        if (fs::is_regular_file(c, ec)) return c;
        if (p == p.parent_path()) break;
    }
    return fs::path("data") / name;
}

// Same construction as tools/interiortest.cpp BuildFlat: the flat's block, its facade life, the interiors.
SceneGeometry BuildFlat(const Config& cfg, const sw::geo::interior::FlatPlan& plan)
{
    using namespace sw::geo;
    SceneGeometry scene;
    MeshBuilder b(scene.mesh);
    std::vector<BlockInfo> blocks;
    blocks.push_back(BuildBlock(cfg, plan.block, plan.block == "block.main", b, scene));
    b.xf = Xform{};
    BuildFacadeLife(cfg, blocks, b, scene);
    b.xf = Xform{};
    BuildInteriors(cfg, blocks, b, scene);
    return scene;
}

Soup SoupFromScene(const SceneGeometry& sc, const Config& cfg)
{
    Soup s;
    const auto& m = sc.mesh;
    s.pos.reserve(m.vertices.size());
    for (const auto& v : m.vertices) s.pos.push_back(P(v.pos));
    auto add = [&](const std::vector<uint32_t>& ix, uint8_t transparent) {
        for (size_t t = 0; t + 2 < ix.size(); t += 3)
        {
            bool in = true;
            for (size_t k = 0; k < 3; ++k)
            {
                s.idx.push_back(ix[t + k]);
                in = in && (m.vertices[ix[t + k]].flags & VF_INDOOR) != 0u;
            }
            s.indoor.push_back(in ? 1 : 0);
            s.transparent.push_back(transparent);
            s.mat.push_back(m.vertices[ix[t]].material);
        }
    };
    add(m.indices, 0);
    add(sc.transparentIndices, 1);
    s.boxes = sc.layoutBoxes;
    for (const std::string& sec : cfg.SectionsWithPrefix("material.")) s.matNames.push_back(sec.substr(std::strlen("material.")));
    return s;
}

} // namespace

int main(int argc, char** argv)
{
    std::string cfgArg, limitsArg, contactsArg;
    bool verbose = false, selftestOnly = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--cfg" && i + 1 < argc)
            cfgArg = argv[++i];
        else if (a == "--limits" && i + 1 < argc)
            limitsArg = argv[++i];
        else if (a == "--contacts" && i + 1 < argc)
            contactsArg = argv[++i];
        else if (a == "--verbose")
            verbose = true;
        else if (a == "--selftest")
            selftestOnly = true;
        else
        {
            std::printf("usage: meshcheck [--cfg data/scene.cfg] [--limits data/realism_limits.cfg] [--contacts out.json] [--verbose] [--selftest]\n");
            return 100;
        }
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    const fs::path cfgPath = cfgArg.empty() ? FindData(argv[0], "scene.cfg") : fs::path(cfgArg);
    const fs::path limPath = limitsArg.empty() ? FindData(argv[0], "realism_limits.cfg") : fs::path(limitsArg);

    Config cfg, lim;
    std::string err;
    if (!lim.Load(limPath.string(), &err))
    {
        std::printf("meshcheck: FAIL (cannot load %s: %s)\n", limPath.string().c_str(), err.c_str());
        return 1;
    }
    Settings st;
    std::vector<Allow> allow;
    std::vector<std::string> cfgErrors;
    if (!LoadSettings(lim, st, allow, cfgErrors))
    {
        for (const auto& e : cfgErrors) std::printf("FAIL [config] %s\n", e.c_str());
        return std::min(99, static_cast<int>(cfgErrors.size()));
    }

    // ---- self-test (every run)
    const int selfBad = RunSelfTest(st, verbose);
    const double tSelf = secs();
    if (selftestOnly)
    {
        std::printf("meshcheck selftest: %s (%.2f s)\n", selfBad ? "FAILED" : "passed", tSelf);
        return std::min(99, selfBad);
    }

    if (!cfg.Load(cfgPath.string(), &err))
    {
        std::printf("meshcheck: FAIL (cannot load %s: %s)\n", cfgPath.string().c_str(), err.c_str());
        return 1;
    }
    const sw::geo::interior::FlatPlan plan = sw::geo::interior::PlanFlat(cfg);
    if (!plan.enabled)
    {
        std::printf("meshcheck: FAIL ([interior] enabled = 0 or missing: no modelled flat to check)\n");
        return 1;
    }
    const SceneGeometry scene = BuildFlat(cfg, plan);
    const double tBuild = secs() - tSelf;
    Soup soup = SoupFromScene(scene, cfg);
    soup.hasLocal = true;
    soup.local = plan.xf;
    st.collect = !contactsArg.empty();
    Result r = Analyse(soup, st);
    const double tCheck = secs() - tSelf - tBuild;
    ApplyAllow(r, allow);
    if (st.collect)
    {
        if (WriteContacts(contactsArg.c_str(), r, st))
            std::printf("[meshcheck] contact graph: %zu pieces, %zu contacts -> %s\n", r.pieceInfo.size(), r.contacts.size(), contactsArg.c_str());
        else
            std::printf("WARN cannot write %s\n", contactsArg.c_str());
    }

    std::printf("[meshcheck] selftest %.2f s, build %.2f s, check %.2f s; %zu indoor tris -> %zu pieces in %zu contact groups; "
                "%zu context tris; %zu open edges; grid %.3f m, %zu entries\n",
                tSelf, tBuild, tCheck, r.indoorTris, r.pieces, r.groups, r.contextTris, r.openEdges, r.gridCell, r.gridItems);
    int failing = selfBad;
    int nFloat = 0, nOpen = 0, nExempt = 0;
    for (const Finding& f : r.findings)
    {
        const bool exempt = !f.allowedBy.empty();
        if (exempt)
        {
            ++nExempt;
            if (verbose) Print(soup, f, true, true);
            continue;
        }
        Print(soup, f, false, verbose);
        (f.check == "floating" ? nFloat : nOpen)++;
        ++failing;
    }
    for (const Allow& a : allow)
    {
        if (a.used)
            std::printf("[meshcheck] allow %s (%s %s): %d piece(s) exempt - %s\n", a.key.c_str(), a.by.c_str(), a.what.c_str(), a.used, a.reason.c_str());
        else
            std::printf("WARN [config] [mesh] %s matched nothing: remove it\n", a.key.c_str());
    }
    if (r.indoorTris == 0)
    {
        std::printf("meshcheck: FAIL (no VF_INDOOR triangles: the modelled flat is missing)\n");
        return std::min(99, failing + 1);
    }
    std::printf("meshcheck: %s (%d failing checks: %d floating, %d open, %d selftest; %zu pieces, %d exempt; %.1f s)\n",
                failing ? "FAIL" : "pass", failing, nFloat, nOpen, selfBad, r.pieces, nExempt, secs());
    return std::min(99, failing);
}

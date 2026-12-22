// scenerytest.cpp - validates geo::BuildScenery against the real blocks and writes a top-down preview.
//   scenerytest [--strict-seams] [out.bmp]  (default scenery_top.bmp beside the test executable)
// Loads data/scene.cfg (walking up from the exe and the working directory), builds every [block.*] with
// geo::BuildBlock, then BuildScenery on the same builder. Checks only what BuildScenery appended:
// unit normals / tangents, tangent perpendicular to the normal, winding vs every vertex normal, index range,
// degenerate triangles, NaNs, planned ground seams and what hides their height steps, no scenery vertex inside a footprint, markers, lamps and flicker channels,
// per-material triangle counts and the tree triangle budget. Exit code 0 ok, 1 failures, 2 setup error.
//
// If scenery_trees.cpp / scenery_props.cpp are not on disk yet, SCENERYTEST_STANDINS stand-ins are compiled
// here (and the tree / prop checks are reported as skipped).
#include "geometry/block_gen.h"
#include "shared/light_desc.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery.h"
#include "geometry/scenery_parts.h"
#include "geometry/street.h"
#include "interfaces.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#if !__has_include("geometry/scenery_trees.cpp")
#define SCENERYTEST_STANDINS
#define SCENERYTEST_NO_TREES
#endif
#if !__has_include("geometry/scenery_props.cpp")
#ifndef SCENERYTEST_STANDINS
#define SCENERYTEST_STANDINS
#endif
#define SCENERYTEST_NO_PROPS
#endif

#ifdef SCENERYTEST_STANDINS
namespace sw::geo {
#ifdef SCENERYTEST_NO_TREES
void BuildTrees(const Config&, const ScenerySite&, MeshBuilder&, SceneGeometry&) {}
#endif
#ifdef SCENERYTEST_NO_PROPS
void BuildProps(const Config&, const ScenerySite&, MeshBuilder&, SceneGeometry&) {}
#endif
} // namespace sw::geo
#endif

namespace fs = std::filesystem;
using namespace sw;
using geo::V3;

namespace {

int g_fail = 0;
void Fail(const char* what, size_t count, const std::string& example)
{
    if (!count) return;
    ++g_fail;
    std::printf("  FAIL %-22s %zu  (e.g. %s)\n", what, count, example.c_str());
}

V3 P(const float3& f) { return {f.x, f.y, f.z}; }
std::string Fmt(V3 p)
{
    char buf[96];
    std::snprintf(buf, sizeof(buf), "(%.2f, %.2f, %.2f)", p.x, p.y, p.z);
    return buf;
}
bool Finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// One millimetre is wider than float round-off at the courtyard extents and much
// smaller than the generator's 50 mm grid-line merge and 30 mm slab undercut.
constexpr float kSeamTolerance = 0.001f;

struct Seam
{
    int axis;             // fixed x (0) or fixed z (1)
    float line, lo, hi;   // interval on the other axis
    bool corners = true;  // rectangle corners are requested grid vertices
};

struct GridEdge
{
    float line, lo, hi, y0, y1;
    int side;             // side of the incident triangle, 0 below / 1 above the line

    float Height(float at) const { return y0 + (y1 - y0) * (at - lo) / (hi - lo); }
};
using EdgeLists = std::array<std::vector<GridEdge>, 2>;

float Across(V3 p, int axis) { return axis == 0 ? p.x : p.z; }

std::vector<Seam> RequestedSeams(const geo::ScenerySite& site)
{
    std::vector<Seam> seams;
    auto add = [&](const geo::Area& a) {
        seams.insert(seams.end(), {{0, a.x0, a.z0, a.z1}, {0, a.x1, a.z0, a.z1},
                                    {1, a.z0, a.x0, a.x1}, {1, a.z1, a.x0, a.x1}});
    };
    for (const geo::Area& a : site.verges) add(a);
    if (site.street && site.street->enabled)
    {
        for (const geo::Area& a : site.street->hardAreas) add(a);
        const size_t rectEdges = seams.size();
        for (const geo::StreetPlan::Curb& curb : site.street->curbs)
            for (size_t i = 1; i < curb.pts.size(); ++i)
                for (int axis = 0; axis < 2; ++axis)
                {
                    const V3 a = curb.pts[i - 1], b = curb.pts[i];
                    const float line = Across(a, axis);
                    if (std::fabs(line - Across(b, axis)) > kSeamTolerance) continue;
                    const float lo = std::min(Across(a, 1 - axis), Across(b, 1 - axis));
                    const float hi = std::max(Across(a, 1 - axis), Across(b, 1 - axis));
                    if (hi - lo <= kSeamTolerance) continue;
                    for (size_t j = 0; j < rectEdges; ++j)
                        if (seams[j].axis == axis && std::fabs(seams[j].line - line) <= kSeamTolerance)
                        {
                            seams.push_back({axis, seams[j].line, lo, hi, false});
                            break;
                        }
                }
    }
    // Curved fillets and individual stone edges don't set grid lines.
    auto key = [](const Seam& s) { return std::tie(s.axis, s.line, s.lo, s.hi); };
    std::stable_sort(seams.begin(), seams.end(), [&](const Seam& a, const Seam& b) { return key(a) < key(b); });
    seams.erase(std::unique(seams.begin(), seams.end(), [&](const Seam& a, const Seam& b) { return key(a) == key(b); }),
                seams.end());
    return seams;
}

// Ground::Grid emits the initial asphalt/dirt vertex run with world x/z UVs, before any curb concrete.
// The ground is a height field, so its normals point up; the vertical skirts Grid emits right after it (same
// materials) are not ground. Returns one past its last vertex.
size_t GroundEnd(const Mesh& mesh, size_t firstVertex)
{
    size_t end = firstVertex;
    for (; end < mesh.vertices.size(); ++end)
    {
        const Vertex& v = mesh.vertices[end];
        if (v.material != MAT_ASPHALT && v.material != MAT_DIRT) break;
        if (v.uv.x != v.pos.x || v.uv.y != v.pos.z || v.normal.y < 0.5f) break;
    }
    return end;
}

EdgeLists GroundEdges(const Mesh& mesh, size_t firstVertex, size_t firstIndex)
{
    // Only the ground run: keep later meshes from hiding a ground fault.
    const size_t end = GroundEnd(mesh, firstVertex);
    EdgeLists edges;
    for (size_t i = firstIndex; i + 2 < mesh.indices.size(); i += 3)
    {
        const uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        if (std::min({a, b, c}) < firstVertex || std::max({a, b, c}) >= end) break;
        const V3 p[] = {P(mesh.vertices[a].pos), P(mesh.vertices[b].pos), P(mesh.vertices[c].pos)};
        for (int j = 0; j < 3; ++j)
            for (int axis = 0; axis < 2; ++axis)
            {
                V3 lo = p[j], hi = p[(j + 1) % 3];
                const float line = Across(lo, axis);
                if (line != Across(hi, axis)) continue;
                const int along = 1 - axis;
                if (Across(lo, along) > Across(hi, along)) std::swap(lo, hi);
                const float start = Across(lo, along), stop = Across(hi, along);
                if (start == stop) continue;
                edges[axis].push_back({line, start, stop, lo.y, hi.y,
                                       Across(p[(j + 2) % 3], axis) > line ? 1 : 0});
            }
    }
    return edges;
}

bool ExpectsGround(const geo::ScenerySite& site, const geo::Area& extent, const Seam& seam, float at, int side)
{
    const float line = seam.line + (side == 0 ? -2.0f : 2.0f) * kSeamTolerance;
    const float x = seam.axis == 0 ? line : at, z = seam.axis == 0 ? at : line;
    auto inside = [=](const geo::Area& a) { return x > a.x0 && x < a.x1 && z > a.z0 && z < a.z1; };
    return inside(extent) && std::none_of(site.footprints.begin(), site.footprints.end(),
                                           [&](const geo::Footprint& f) { return inside(f.area); });
}

constexpr size_t kNoEdge = std::numeric_limits<size_t>::max();

// A stretch of seam where the two ground sides meet at different heights: a vertical crack that something
// solid (a curb, a slab, a wall) has to hide. Heights of both sides at both ends, linear in between.
struct StepSpan
{
    int axis;
    float line, lo, hi;
    float a0, a1, b0, b1;   // side 0 at lo / hi, side 1 at lo / hi

    V3 At(float along) const { return axis == 0 ? V3{line, 0, along} : V3{along, 0, line}; }
    float Low(float at) const { return std::min(Lerp(a0, a1, at), Lerp(b0, b1, at)); }
    float High(float at) const { return std::max(Lerp(a0, a1, at), Lerp(b0, b1, at)); }
    float Lerp(float y0, float y1, float at) const { return y0 + (y1 - y0) * (at - lo) / (hi - lo); }
};

struct SeamResult
{
    size_t spans = 0, missing = 0, tJunctions = 0, heightSteps = 0, missingCorners = 0;
    float worstGap = 0.0f, worstHeight = 0.0f, worstOffset = 0.0f;
    bool unmeasuredOffset = false;
    size_t mutationEdge = kNoEdge;
};

SeamResult InspectSeam(const geo::ScenerySite& site, const geo::Area& extent, const Seam& s,
                       const std::vector<GridEdge>& edges, std::vector<StepSpan>* steps = nullptr)
{
    // Split the seam at both edge chains' vertices and at footprint boundaries
    // where one side of the ground surface can legitimately be absent.
    constexpr float kSearch = 0.052f;  // covers the generator's 50 mm line merge
    std::vector<size_t> candidates;
    std::vector<float> cuts{s.lo, s.hi};
    auto cut = [&](float at) { if (at > s.lo && at < s.hi) cuts.push_back(at); };
    for (const geo::Footprint& f : site.footprints)
    {
        cut(s.axis == 0 ? f.area.z0 : f.area.x0);
        cut(s.axis == 0 ? f.area.z1 : f.area.x1);
    }
    for (size_t i = 0; i < edges.size(); ++i)
    {
        const GridEdge& e = edges[i];
        if (std::fabs(e.line - s.line) > kSearch || e.lo >= s.hi || e.hi <= s.lo) continue;
        candidates.push_back(i);
        cut(e.lo);
        cut(e.hi);
    }
    std::sort(cuts.begin(), cuts.end());
    SeamResult result;
    float gap = 0.0f;
    for (size_t i = 1; i < cuts.size(); ++i)
    {
        const float lo = cuts[i - 1], hi = cuts[i], mid = lo + (hi - lo) * 0.5f;
        if (hi - lo < kSeamTolerance) continue;
        const GridEdge* match[2]{};
        float offset[2]{kSearch, kSearch};
        for (size_t j : candidates)
        {
            const GridEdge& e = edges[j];
            const float d = std::fabs(e.line - s.line);
            if (mid < e.lo || mid > e.hi || d >= offset[e.side]) continue;
            offset[e.side] = d;
            match[e.side] = &e;
        }
        const bool expected[2] = {ExpectsGround(site, extent, s, mid, 0), ExpectsGround(site, extent, s, mid, 1)};
        if (!expected[0] && !expected[1]) { gap = 0.0f; continue; }
        ++result.spans;
        bool missing = false;
        for (int side = 0; side < 2; ++side)
        {
            if (!expected[side]) continue;
            missing |= offset[side] > kSeamTolerance;
            if (match[side]) result.worstOffset = std::max(result.worstOffset, offset[side]);
            else result.unmeasuredOffset = true;
            if (!s.corners || offset[side] > kSeamTolerance) continue;
            if (lo == s.lo && std::fabs(match[side]->lo - lo) > kSeamTolerance) ++result.missingCorners;
            if (hi == s.hi && std::fabs(match[side]->hi - hi) > kSeamTolerance) ++result.missingCorners;
        }
        gap = missing ? gap + (hi - lo) : 0.0f;
        if (missing)
        {
            ++result.missing;
            result.worstGap = std::max(result.worstGap, gap);
        }
        if (missing || !expected[0] || !expected[1]) continue;
        const GridEdge& a = *match[0], &b = *match[1];
        const bool tJunction = std::fabs(std::max(s.lo, a.lo) - std::max(s.lo, b.lo)) > kSeamTolerance ||
                               std::fabs(std::min(s.hi, a.hi) - std::min(s.hi, b.hi)) > kSeamTolerance;
        if (tJunction) ++result.tJunctions;
        const float height = std::max(std::fabs(a.Height(lo) - b.Height(lo)), std::fabs(a.Height(hi) - b.Height(hi)));
        result.worstHeight = std::max(result.worstHeight, height);
        if (height > kSeamTolerance)
        {
            ++result.heightSteps;
            if (steps) steps->push_back({s.axis, s.line, lo, hi, a.Height(lo), a.Height(hi), b.Height(lo), b.Height(hi)});
        }
        else if (!tJunction && offset[0] == 0.0f && offset[1] == 0.0f)
            result.mutationEdge = static_cast<size_t>(match[1] - edges.data());
    }
    return result;
}

// ---- step cover: is every height step in the ground hidden by something solid?
// The ground is not watertight in height on purpose: raised verges and ground lowered under slabs leave
// vertical cracks along seams, and the generator relies on curbs, slabs and walls standing over them. An
// uncovered crack shows as a dark slit or a see-through gap at walking height, so each step span is sampled
// every 2 mm along its line. A sample is covered in one of two ways:
//  - over: a vertical line through it crosses a non-ground scenery surface at or above the step's higher side,
//    on a solid whose lowest point reaches the lower side (a curb stone or slab standing over the crack);
//  - wall: vertical non-ground faces lying in the crack itself (within 1 mm of the step line) span, between
//    them, the whole height from the lower side to the higher side at that point (the ground skirts). The crack
//    is the vertical gap between the two ground edges, so a face that fills it from edge to edge closes it from
//    every viewpoint; a vertical face beside the line, or one that stops short of either edge, does not count.
// Solids are the scenery's non-ground triangles welded by position (a stone's faces share corners, neighbouring
// stones do not). An uncovered sample with a solid within kSlitMax across the line is a slit (a stone standing
// beside the step instead of over it, a few mm off); otherwise it is open. Open runs up to kJointMax long are the
// joints between stones and the split of cracked stones; longer ones are exposed steps (a missing stone, or no
// curb on that line) and fail. The stones alone are measured too (walls off), so the skirt's share is visible.
constexpr float kCoverStep = 0.002f;
constexpr float kSlitMax = 0.006f;
constexpr float kJointMax = 0.040f;   // joints 12 mm, cracked halves about 24 mm apart plus twist

struct Solids
{
    std::vector<uint32_t> tris;        // first index of each non-ground scenery triangle
    std::vector<uint32_t> solid;       // per triangle: its welded solid
    std::vector<uint8_t> wall;         // per triangle: vertical (no height at a point; can fill a crack)
    std::vector<float> solidMinY;
    float cell = 0.25f;
    std::unordered_map<int64_t, std::vector<uint32_t>> grid;   // xz cell -> triangle slots

    static int64_t Key(int ix, int iz) { return (static_cast<int64_t>(ix) << 32) ^ static_cast<uint32_t>(iz); }
};

Solids BuildSolids(const Mesh& mesh, size_t groundBegin, size_t groundEnd, size_t firstIndex)
{
    Solids s;
    const auto& V = mesh.vertices;
    const auto& I = mesh.indices;
    std::vector<uint32_t> parent(V.size());
    for (uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
    auto find = [&](uint32_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    auto isGround = [&](uint32_t v) { return v >= groundBegin && v < groundEnd; };
    // Weld by position at 0.1 mm so a box's separately-normalled faces join into one solid.
    std::unordered_map<int64_t, uint32_t> weld;
    auto q = [](float f) { return static_cast<int64_t>(std::llround(f * 10000.0f)) & 0x1fffff; };
    for (size_t t = firstIndex; t + 2 < I.size(); t += 3)
    {
        const uint32_t a = I[t], b = I[t + 1], c = I[t + 2];
        if (isGround(a) || isGround(b) || isGround(c)) continue;
        s.tris.push_back(static_cast<uint32_t>(t));
        for (uint32_t v : {a, b, c})
        {
            const float3& p = V[v].pos;
            const int64_t key = (q(p.x) << 42) | (q(p.y) << 21) | q(p.z);
            auto [it, fresh] = weld.try_emplace(key, v);
            if (!fresh) parent[find(v)] = find(it->second);
        }
        parent[find(b)] = find(a);
        parent[find(c)] = find(a);
    }
    std::unordered_map<uint32_t, uint32_t> id;
    s.solid.resize(s.tris.size());
    s.wall.resize(s.tris.size());
    for (size_t k = 0; k < s.tris.size(); ++k)
    {
        const V3 a = P(V[I[s.tris[k]]].pos), b = P(V[I[s.tris[k] + 1]].pos), c = P(V[I[s.tris[k] + 2]].pos);
        const V3 n = geo::Cross(b - a, c - a);
        s.wall[k] = geo::Length(n) > 0.0f && std::fabs(n.y) < 1e-3f * geo::Length(n) ? 1 : 0;
        const uint32_t root = find(I[s.tris[k]]);
        auto [it, fresh] = id.try_emplace(root, static_cast<uint32_t>(s.solidMinY.size()));
        if (fresh) s.solidMinY.push_back(std::numeric_limits<float>::max());
        s.solid[k] = it->second;
        float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
        for (int j = 0; j < 3; ++j)
        {
            const float3& p = V[I[s.tris[k] + j]].pos;
            s.solidMinY[it->second] = std::min(s.solidMinY[it->second], p.y);
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            z0 = std::min(z0, p.z); z1 = std::max(z1, p.z);
        }
        for (int ix = static_cast<int>(std::floor(x0 / s.cell)); ix <= static_cast<int>(std::floor(x1 / s.cell)); ++ix)
            for (int iz = static_cast<int>(std::floor(z0 / s.cell)); iz <= static_cast<int>(std::floor(z1 / s.cell)); ++iz)
                s.grid[Solids::Key(ix, iz)].push_back(static_cast<uint32_t>(k));
    }
    return s;
}

using Skip = std::vector<uint32_t>;   // solids taken away (the mutation)

// Height interval a vertical triangle spans on the vertical line through (x, z), if that line lies in its plane
// (within kSeamTolerance) and passes through it.
bool WallSpan(const float3& a, const float3& b, const float3& c, float x, float z, float& y0, float& y1)
{
    const V3 n = geo::Cross(P(b) - P(a), P(c) - P(a));
    const float h = std::sqrt(n.x * n.x + n.z * n.z);
    if (h <= 0.0f) return false;
    const float nx = n.x / h, nz = n.z / h;
    if (std::fabs((x - a.x) * nx + (z - a.z) * nz) > kSeamTolerance) return false;
    // Along the plane: s = position on the horizontal direction (-nz, nx).
    auto along = [&](const float3& p) { return (p.x - a.x) * -nz + (p.z - a.z) * nx; };
    const float sp = (x - a.x) * -nz + (z - a.z) * nx;
    const float3* v[3] = {&a, &b, &c};
    y0 = std::numeric_limits<float>::max();
    y1 = -std::numeric_limits<float>::max();
    for (int e = 0; e < 3; ++e)
    {
        const float3& p = *v[e];
        const float3& q = *v[(e + 1) % 3];
        const float s0 = along(p), s1 = along(q);
        if (sp < std::min(s0, s1) - 1e-5f || sp > std::max(s0, s1) + 1e-5f) continue;
        if (std::fabs(s1 - s0) <= 1e-7f)
        {   // a vertical edge through the point: all of it
            y0 = std::min({y0, p.y, q.y});
            y1 = std::max({y1, p.y, q.y});
            continue;
        }
        const float t = std::clamp((sp - s0) / (s1 - s0), 0.0f, 1.0f);
        const float y = p.y + (q.y - p.y) * t;
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    return y1 >= y0;
}

// Is the step at (x, z) between low and high hidden: under a surface at height >= high on a solid reaching down to
// low, or (walls) filled by vertical faces in the crack from low to high? Solids in `skip` are ignored; `by`
// receives one solid that does it.
bool Covered(const Mesh& mesh, const Solids& s, float x, float z, float low, float high, const Skip& skip, bool walls,
             uint32_t* by = nullptr)
{
    const auto it = s.grid.find(Solids::Key(static_cast<int>(std::floor(x / s.cell)), static_cast<int>(std::floor(z / s.cell))));
    if (it == s.grid.end()) return false;
    std::vector<std::pair<float, float>> spans;   // wall height intervals at (x, z)
    std::vector<uint32_t> spanBy;
    for (uint32_t k : it->second)
    {
        if (std::find(skip.begin(), skip.end(), s.solid[k]) != skip.end()) continue;
        const float3& a = mesh.vertices[mesh.indices[s.tris[k]]].pos;
        const float3& b = mesh.vertices[mesh.indices[s.tris[k] + 1]].pos;
        const float3& c = mesh.vertices[mesh.indices[s.tris[k] + 2]].pos;
        float y0, y1;
        if (walls && s.wall[k] && WallSpan(a, b, c, x, z, y0, y1))
        {
            spans.push_back({y0, y1});
            spanBy.push_back(s.solid[k]);
        }
        if (s.solidMinY[s.solid[k]] > low + kSeamTolerance) continue;
        const float d = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
        if (std::fabs(d) < 1e-9f) continue;   // vertical face: no height at a point
        const float w1 = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / d;
        const float w2 = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / d;
        if (w1 < -1e-5f || w2 < -1e-5f || w1 + w2 > 1.0f + 1e-5f) continue;
        if (a.y + w1 * (b.y - a.y) + w2 * (c.y - a.y) < high - kSeamTolerance) continue;
        if (by) *by = s.solid[k];
        return true;
    }
    // Walls: the union of the spans must reach from the lower side up to the higher side without a gap.
    std::vector<size_t> order(spans.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t i, size_t j) { return spans[i].first < spans[j].first; });
    float reach = low + kSeamTolerance;   // filled from below up to here
    bool started = false;
    for (size_t i : order)
    {
        if (!started && spans[i].first > low + kSeamTolerance) break;
        if (spans[i].first > reach + kSeamTolerance) break;
        if (spans[i].second > reach)
        {
            reach = spans[i].second;
            if (by) *by = spanBy[i];
        }
        started = true;
    }
    return started && reach >= high - kSeamTolerance;
}

struct CoverResult
{
    size_t samples = 0, uncovered = 0, slitSamples = 0, joints = 0, exposed = 0;
    float slitLength = 0.0f, worstSlit = 0.0f, worstJoint = 0.0f, worstExposed = 0.0f, worstExposedStep = 0.0f;
    V3 worstAt{}, worstSlitAt{};
    struct Run { V3 from; int axis; float length, step; };
    std::vector<Run> runs;   // every exposed run
};

// Nearest solid across the step line from an uncovered point, on either side, up to kSlitMax (else -1).
float SlitWidth(const Mesh& mesh, const Solids& s, const StepSpan& st, V3 p, float low, float high, const Skip& skip)
{
    for (float d = 0.0005f; d <= kSlitMax + 1e-6f; d += 0.0005f)
        for (float sgn : {-1.0f, 1.0f})
        {
            const float x = st.axis == 0 ? p.x + sgn * d : p.x, z = st.axis == 0 ? p.z : p.z + sgn * d;
            if (Covered(mesh, s, x, z, low, high, skip, false)) return d;   // a stone beside the line
        }
    return -1.0f;
}

CoverResult CoverSpan(const Mesh& mesh, const Solids& s, const StepSpan& st, bool walls, const Skip& skip = {})
{
    CoverResult r;
    const int n = std::max(1, static_cast<int>(std::ceil((st.hi - st.lo) / kCoverStep)));
    const float step = (st.hi - st.lo) / static_cast<float>(n);
    float run = 0.0f, runStep = 0.0f, runAt = st.lo;   // the current open run
    auto close = [&]() {
        if (run <= 0.0f) return;
        if (run <= kJointMax)
        {
            ++r.joints;
            r.worstJoint = std::max(r.worstJoint, run);
        }
        else
        {
            ++r.exposed;
            r.runs.push_back({st.At(runAt), 1 - st.axis, run, runStep});
            if (run > r.worstExposed)
            {
                r.worstExposed = run;
                r.worstExposedStep = runStep;
                r.worstAt = st.At(runAt);
            }
        }
        run = runStep = 0.0f;
    };
    for (int i = 0; i < n; ++i)
    {
        const float at = st.lo + step * (static_cast<float>(i) + 0.5f);
        const V3 p = st.At(at);
        const float low = st.Low(at), high = st.High(at);
        ++r.samples;
        if (high - low <= kSeamTolerance || Covered(mesh, s, p.x, p.z, low, high, skip, walls))
        {
            close();
            continue;
        }
        ++r.uncovered;
        const float width = SlitWidth(mesh, s, st, p, low, high, skip);
        if (width >= 0.0f)
        {
            close();
            ++r.slitSamples;
            r.slitLength += step;
            if (width > r.worstSlit)
            {
                r.worstSlit = width;
                r.worstSlitAt = p;
            }
            continue;
        }
        if (run == 0.0f) runAt = at;
        run += step;
        runStep = std::max(runStep, high - low);
    }
    close();
    return r;
}

void CheckStepCover(const Mesh& mesh, size_t groundBegin, size_t firstIndex, std::vector<StepSpan> steps, bool strict)
{
    // Seams overlap where a curb run and a plan border share a line: count each stretch once.
    auto key = [](const StepSpan& a) { return std::tie(a.axis, a.line, a.lo, a.hi); };
    std::sort(steps.begin(), steps.end(), [&](const StepSpan& a, const StepSpan& b) { return key(a) < key(b); });
    steps.erase(std::unique(steps.begin(), steps.end(), [&](const StepSpan& a, const StepSpan& b) { return key(a) == key(b); }),
                steps.end());
    const Solids solids = BuildSolids(mesh, groundBegin, GroundEnd(mesh, groundBegin), firstIndex);
    float length = 0.0f;
    for (const StepSpan& st : steps) length += st.hi - st.lo;
    const StepSpan* longest = nullptr;
    auto measure = [&](bool walls) {
        CoverResult total;
        for (const StepSpan& st : steps)
        {
            const CoverResult r = CoverSpan(mesh, solids, st, walls);
            total.samples += r.samples;
            total.uncovered += r.uncovered;
            total.slitSamples += r.slitSamples;
            total.slitLength += r.slitLength;
            total.joints += r.joints;
            total.exposed += r.exposed;
            total.runs.insert(total.runs.end(), r.runs.begin(), r.runs.end());
            total.worstJoint = std::max(total.worstJoint, r.worstJoint);
            if (r.worstSlit > total.worstSlit)
            {
                total.worstSlit = r.worstSlit;
                total.worstSlitAt = r.worstSlitAt;
            }
            if (r.worstExposed > total.worstExposed)
            {
                total.worstExposed = r.worstExposed;
                total.worstExposedStep = r.worstExposedStep;
                total.worstAt = r.worstAt;
            }
            if (walls && !r.uncovered && (!longest || st.hi - st.lo > longest->hi - longest->lo)) longest = &st;
        }
        return total;
    };
    // The stones alone (what stands over the steps), then with the skirts that fill them (scenery.cpp Skirts).
    const CoverResult stones = measure(false);
    const CoverResult total = measure(true);
    std::printf("  step cover: %zu step spans, %.1f m, sampled every %.0f mm; %zu of %zu samples neither under a solid nor "
                "walled\n", steps.size(), length, kCoverStep * 1000.0f, total.uncovered, total.samples);
    std::printf("    stones alone (no walls): %zu samples open, slits %.2f m, %zu open joints, %zu exposed runs (longest %.0f mm)\n",
                stones.uncovered, stones.slitLength, stones.joints, stones.exposed, stones.worstExposed * 1000.0f);
    std::printf("    slits (a solid within %.0f mm across the line): %.2f m, widest %.1f mm at %s\n", kSlitMax * 1000.0f,
                total.slitLength, total.worstSlit * 1000.0f, Fmt(total.worstSlitAt).c_str());
    std::printf("    open joints (<= %.0f mm along the line): %zu, longest %.0f mm; exposed runs: %zu\n", kJointMax * 1000.0f,
                total.joints, total.worstJoint * 1000.0f, total.exposed);
    for (const CoverResult::Run& run : total.runs)
        std::printf("    exposed: from %s along %c, %.0f mm long, step up to %.0f mm\n", Fmt(run.from).c_str(),
                    run.axis == 0 ? 'x' : 'z', run.length * 1000.0f, run.step * 1000.0f);
    // Tipped curb stones sink below the verge line and cracked ones open about 5 cm between their halves
    // (scenery.cpp CurbRun, intended); the skirt behind them closes the step. The registered test reports what
    // is left and strict mode fails on it.
    if (strict)
        Fail("step_exposed", total.exposed, total.exposed ? "ground height step with nothing solid over it at " + Fmt(total.worstAt) : "");
    Fail("step_cover_coverage", steps.empty() ? 1u : 0u, "no height steps found to check");

    // Self-check: take away everything that hides the middle of the longest fully covered step (the stone over it
    // and the skirt in it); the check must then report that stretch as exposed (longer than any joint).
    if (!longest) return;
    const float mid = 0.5f * (longest->lo + longest->hi);
    const V3 p = longest->At(mid);
    Skip gone;
    for (uint32_t by = ~0u; Covered(mesh, solids, p.x, p.z, longest->Low(mid), longest->High(mid), gone, true, &by);)
        gone.push_back(by);
    const CoverResult removed = CoverSpan(mesh, solids, *longest, true, gone);
    std::printf("  step cover mutation: without the %zu solid(s) hiding %s the %.2f m step shows %zu exposed run(s), %.0f mm (%s)\n",
                gone.size(), Fmt(p).c_str(), longest->hi - longest->lo, removed.exposed, removed.worstExposed * 1000.0f,
                removed.exposed ? "caught" : "missed");
    Fail("step_cover_mutation", removed.exposed ? 0u : 1u, "removing the covering solids left no exposed step");
}

void CheckGroundSeams(const Config& cfg, const geo::ScenerySite& site, const Mesh& mesh, size_t firstVertex,
                      size_t firstIndex, bool strict)
{
    const float margin = cfg.Num("scenery", "ground_margin", 30.0f);
    const geo::Area& c = site.courtyard;
    const geo::Area extent{c.x0 - margin, c.z0 - margin, c.x1 + margin, c.z1 + margin};
    EdgeLists edges = GroundEdges(mesh, firstVertex, firstIndex);
    const auto seams = RequestedSeams(site);
    SeamResult total;
    Seam worstHeightSeam{};
    bool mutationRun = false;
    std::vector<StepSpan> steps;
    for (const Seam& s : seams)
    {
        const SeamResult r = InspectSeam(site, extent, s, edges[s.axis], &steps);
        total.spans += r.spans;
        total.missing += r.missing;
        total.tJunctions += r.tJunctions;
        total.heightSteps += r.heightSteps;
        total.missingCorners += r.missingCorners;
        total.worstGap = std::max(total.worstGap, r.worstGap);
        if (r.worstHeight > total.worstHeight)
        {
            total.worstHeight = r.worstHeight;
            worstHeightSeam = s;
        }
        total.worstOffset = std::max(total.worstOffset, r.worstOffset);
        total.unmeasuredOffset |= r.unmeasuredOffset;
        if (mutationRun || r.mutationEdge == kNoEdge) continue;

        // Perturb one triangle's edge in the test data, leaving the neighbor as built.
        GridEdge& edge = edges[s.axis][r.mutationEdge];
        const GridEdge original = edge;
        constexpr float kPlantedGap = 0.005f;
        edge.line += kPlantedGap;
        const SeamResult gap = InspectSeam(site, extent, s, edges[s.axis]);
        edge = original;
        edge.y0 += kPlantedGap;
        edge.y1 += kPlantedGap;
        const SeamResult step = InspectSeam(site, extent, s, edges[s.axis]);
        edge = original;
        mutationRun = true;
        const bool caught = gap.missing > r.missing && step.heightSteps > r.heightSteps;
        std::printf("  seam mutations: %.1f mm gap gave %zu -> %zu missing spans; %.1f mm rise gave %zu -> %zu height steps (%s)\n",
                    1000.0f * kPlantedGap, r.missing, gap.missing, 1000.0f * kPlantedGap,
                    r.heightSteps, step.heightSteps, caught ? "caught both" : "missed");
        Fail("seam_mutation", caught ? 0u : 1u, "a displaced incident triangle edge passed the seam check");
    }
    Fail("seam_coverage", total.spans == 0 || edges[0].empty() || edges[1].empty() ? 1u : 0u, "no ground seams inspected");
    Fail("seam_mutation", mutationRun ? 0u : 1u, "no intact two-sided edge for the mutation");
    Fail("seam_topology", total.missing + total.tJunctions + total.missingCorners, "see ground seam counts below");
    // Raised verges and ground lowered beneath slabs are existing height splits.
    // The registered test reports them; strict mode checks a continuous ground mesh.
    if (strict) Fail("seam_height", total.heightSteps, "adjacent ground edges disagree by more than 1 mm");
    std::printf("  ground seams: %zu requested, %zu spans, %zu missing/off-line, %zu T-junctions, %zu height steps, %zu missing corners\n",
                seams.size(), total.spans, total.missing, total.tJunctions, total.heightSteps, total.missingCorners);
    std::printf("  worst missing run %.3f m; worst measured line offset %.2f mm%s; worst height step %.2f mm\n",
                total.worstGap, total.worstOffset * 1000.0f, total.unmeasuredOffset ? " (some exceed search)" : "",
                total.worstHeight * 1000.0f);
    if (total.heightSteps)
        std::printf("  height steps remain in the ground mesh (worst seam %c=%.3f, along %.3f..%.3f m)\n",
                    worstHeightSeam.axis == 0 ? 'x' : 'z', worstHeightSeam.line, worstHeightSeam.lo, worstHeightSeam.hi);
    CheckStepCover(mesh, firstVertex, firstIndex, steps, strict);
}

const char* kMat[] = {
    "panel", "concrete", "sealant", "glass", "frame", "rust_metal", "roof", "asphalt", "bark", "lamp", "dirt",
    "statue", "paving", "cloth", "plaster", "wallpaper", "tile", "flooring", "wood", "enamel", "metal",
    "fabric", "plastic", "glassware", "bulb", "painted_metal", "snow", "pvc_frame", "plywood", "tread"};
static_assert(std::size(kMat) == MAT_COUNT, "a missing name crashes the failure report instead of printing it");

struct RGB { float r, g, b; };
RGB MatColour(uint32_t m)
{
    switch (m)
    {
    case MAT_PANEL: return {0.72f, 0.70f, 0.66f};
    case MAT_CONCRETE: return {0.85f, 0.84f, 0.80f};
    case MAT_SEALANT: return {0.1f, 0.1f, 0.1f};
    case MAT_GLASS: return {0.2f, 0.3f, 0.4f};
    case MAT_FRAME: return {0.55f, 0.42f, 0.28f};
    case MAT_RUST_METAL: return {0.75f, 0.35f, 0.12f};
    case MAT_ROOF: return {0.25f, 0.25f, 0.27f};
    case MAT_ASPHALT: return {0.30f, 0.30f, 0.32f};
    case MAT_BARK: return {0.12f, 0.35f, 0.10f}; // green in the preview so trees stand out
    case MAT_LAMP: return {1.0f, 0.9f, 0.3f};
    case MAT_DIRT: return {0.45f, 0.34f, 0.22f};
    default: return {1, 0, 1};
    }
}

bool WriteBmp(const fs::path& path, int w, int h, const std::vector<RGB>& px)
{
    const int row = (w * 3 + 3) & ~3;
    const uint32_t dataSize = static_cast<uint32_t>(row * h), fileSize = 54 + dataSize;
    unsigned char hdr[54] = {'B', 'M'};
    auto put32 = [&](int off, uint32_t v) {
        for (int i = 0; i < 4; ++i) hdr[off + i] = static_cast<unsigned char>(v >> (8 * i));
    };
    put32(2, fileSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<uint32_t>(w));
    put32(22, static_cast<uint32_t>(h));
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, dataSize);
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(hdr), 54);
    std::vector<unsigned char> line(static_cast<size_t>(row), 0);
    for (int y = h - 1; y >= 0; --y) // bottom-up
    {
        for (int x = 0; x < w; ++x)
        {
            const RGB& c = px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            auto q = [](float v) { return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            line[static_cast<size_t>(x) * 3 + 0] = q(c.b);
            line[static_cast<size_t>(x) * 3 + 1] = q(c.g);
            line[static_cast<size_t>(x) * 3 + 2] = q(c.r);
        }
        f.write(reinterpret_cast<const char*>(line.data()), row);
    }
    return static_cast<bool>(f);
}

// Top-down orthographic preview: +X right, +Z up the image; the highest surface wins.
void Preview(const SceneGeometry& g, const fs::path& out, float x0, float z0, float x1, float z1, float ppm)
{
    const int W = static_cast<int>((x1 - x0) * ppm), H = static_cast<int>((z1 - z0) * ppm);
    std::vector<RGB> img(static_cast<size_t>(W) * static_cast<size_t>(H), RGB{0.05f, 0.05f, 0.08f});
    std::vector<float> depth(img.size(), -1e30f);
    const V3 L = geo::Normalize({-0.4f, 1.0f, 0.3f});
    const auto& v = g.mesh.vertices;
    const auto& ix = g.mesh.indices;
    for (size_t t = 0; t + 2 < ix.size(); t += 3)
    {
        V3 a = P(v[ix[t]].pos), b = P(v[ix[t + 1]].pos), c = P(v[ix[t + 2]].pos);
        V3 n = geo::Normalize(geo::Cross(b - a, c - a));
        if (n.y < 0) continue; // seen from above: front faces only
        RGB base = MatColour(v[ix[t]].material);
        float s = 0.35f + 0.65f * std::max(0.0f, geo::Dot(n, L));
        auto toPx = [&](V3 p) { return std::pair<float, float>{(p.x - x0) * ppm, (z1 - p.z) * ppm}; };
        auto [ax, ay] = toPx(a);
        auto [bx, by] = toPx(b);
        auto [cx, cy] = toPx(c);
        int minX = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
        int maxX = std::min(W - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
        int minY = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
        int maxY = std::min(H - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (std::fabs(area) < 1e-9f) continue;
        const bool thin = std::fabs(area) < 0.5f; // sub-pixel triangle (twigs): splat its centroid
        if (thin)
        {
            int px = static_cast<int>((ax + bx + cx) / 3), py = static_cast<int>((ay + by + cy) / 3);
            if (px < 0 || py < 0 || px >= W || py >= H) continue;
            float d = (a.y + b.y + c.y) / 3;
            size_t k = static_cast<size_t>(py) * static_cast<size_t>(W) + static_cast<size_t>(px);
            if (d > depth[k]) depth[k] = d, img[k] = {base.r * s, base.g * s, base.b * s};
            continue;
        }
        for (int y = minY; y <= maxY; ++y)
            for (int x = minX; x <= maxX; ++x)
            {
                float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
                float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
                float w2 = 1 - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float d = w0 * a.y + w1 * b.y + w2 * c.y;
                size_t k = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                if (d > depth[k])
                {
                    depth[k] = d;
                    // Height tint: tall things brighter so blocks and trees read against the ground.
                    float hb = 1.0f + std::min(d, 30.0f) * 0.01f;
                    img[k] = {base.r * s * hb, base.g * s * hb, base.b * s * hb};
                }
            }
    }
    auto dot = [&](float wx, float wz, float r, RGB c, bool ring) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                float dx = (static_cast<float>(x) + 0.5f) / ppm + x0 - wx, dz = z1 - (static_cast<float>(y) + 0.5f) / ppm - wz;
                float d = std::sqrt(dx * dx + dz * dz);
                if (ring ? std::fabs(d - r) < 0.6f / ppm * 1.5f : d < r)
                    img[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] = c;
            }
    };
    for (const PointLight& l : g.lights)
        if (l.range > 10) // street lamps only
        {
            dot(l.pos.x, l.pos.z, 8.0f, {0.9f, 0.6f, 0.2f}, true);
            dot(l.pos.x, l.pos.z, 0.8f, static_cast<float>(LightFlickerChannel(l)) == 1.0f ? RGB{1, 0.2f, 1} : RGB{1, 0.85f, 0.3f}, false);
        }
    for (const auto& m : g.markers)
        if (m.name == "playground" || m.name == "block_center") dot(m.pos.x, m.pos.z, 1.0f, {1, 0.1f, 0.1f}, false);
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (WriteBmp(out, W, H, img))
        std::printf("preview: %s (%d x %d, %.0f px/m, x %.0f..%.0f, z %.0f..%.0f)\n", out.string().c_str(), W, H, ppm, x0, x1, z0, z1);
    else
    {
        std::printf("  FAIL could not write %s\n", out.string().c_str());
        ++g_fail;
    }
}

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

} // namespace

int main(int argc, char** argv)
{
    const bool strictSeams = argc > 1 && std::string(argv[1]) == "--strict-seams";
    const fs::path root = FindRoot(argv[0]);
    if (root.empty())
    {
        std::printf("scenerytest: data/scene.cfg not found\n");
        return 2;
    }
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("scenerytest: config error: %s\n", err.c_str());
        return 2;
    }
#ifdef SCENERYTEST_STANDINS
    std::printf("NOTE: stand-ins compiled for%s%s (checks for them skipped)\n",
#ifdef SCENERYTEST_NO_TREES
                " BuildTrees",
#else
                "",
#endif
#ifdef SCENERYTEST_NO_PROPS
                " BuildProps"
#else
                ""
#endif
    );
#endif

    SceneGeometry scene;
    geo::MeshBuilder b(scene.mesh);
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (size_t i = 0; i < sections.size(); ++i)
        blocks.push_back(geo::BuildBlock(cfg, sections[i], sections[i] == "block.main", b, scene));
    if (blocks.empty())
    {
        std::printf("scenerytest: no [block.*] sections\n");
        return 2;
    }
    const size_t v0 = scene.mesh.vertices.size(), i0 = scene.mesh.indices.size(), l0 = scene.lights.size(),
                 m0 = scene.markers.size();
    geo::BuildScenery(cfg, blocks, b, scene);
    const auto& V = scene.mesh.vertices;
    const auto& I = scene.mesh.indices;
    const size_t nv = V.size();
    std::printf("blocks: %zu verts, %zu tris; scenery: %zu verts, %zu tris, %zu lights, %zu markers\n", v0, i0 / 3, nv - v0,
                (I.size() - i0) / 3, scene.lights.size() - l0, scene.markers.size() - m0);

    std::printf("\nChecks (scenery only)\n");
    // ---- vertices
    size_t nNan = 0, nNorm = 0, nTan = 0, nBit = 0, nPerp = 0, nInside = 0, nExtra = 0;
    std::string eNan, eNorm, eTan, eBit, ePerp, eInside, eExtra;
    for (size_t i = v0; i < nv; ++i)
    {
        const Vertex& v = V[i];
        V3 p = P(v.pos), n = P(v.normal), t = P(v.tangent), bt = P(v.bitangent);
        if (!Finite(p) || !Finite(n) || !Finite(t) || !Finite(bt) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y) ||
            !std::isfinite(v.extra.x) || !std::isfinite(v.seed))
        {
            if (!nNan++) eNan = Fmt(p);
            continue;
        }
        if (std::fabs(geo::Length(n) - 1) > 1e-3f && !nNorm++) eNorm = Fmt(p) + " " + kMat[std::min<uint32_t>(v.material, MAT_COUNT - 1)];
        if (std::fabs(geo::Length(t) - 1) > 1e-3f && !nTan++) eTan = Fmt(p);
        if (std::fabs(geo::Length(bt) - 1) > 1e-3f && !nBit++) eBit = Fmt(p);
        if (std::fabs(geo::Dot(t, n)) > 1e-3f && !nPerp++) ePerp = Fmt(p);
        if (std::fabs(v.extra.x - v.pos.y) > 1e-4f && !nExtra++) eExtra = Fmt(p);
        for (const geo::BlockInfo& bl : blocks)
        {
            V3 l = bl.xf.InvPoint(p);
            if (l.x > -bl.length * 0.5f + 0.05f && l.x < bl.length * 0.5f - 0.05f && l.z > 0.05f && l.z < bl.depth - 0.05f &&
                p.y < bl.parapetTopY + 1.0f)
                if (!nInside++) eInside = Fmt(p) + " " + kMat[std::min<uint32_t>(v.material, MAT_COUNT - 1)] + " in " + bl.name;
        }
    }
    Fail("nan_inf", nNan, eNan);
    Fail("normal_unit", nNorm, eNorm);
    Fail("tangent_unit", nTan, eTan);
    Fail("bitangent_unit", nBit, eBit);
    Fail("tangent_perp", nPerp, ePerp);
    Fail("extra_x_height", nExtra, eExtra);
    Fail("inside_footprint", nInside, eInside);

    // ---- triangles
    size_t nIdx = 0, nDeg = 0, nWind = 0;
    std::string eIdx, eDeg, eWind;
    size_t triByMat[MAT_COUNT] = {}, vertByMat[MAT_COUNT] = {};
    if ((I.size() - i0) % 3) Fail("index_count", 1, "not a multiple of 3");
    for (size_t t = i0; t + 2 < I.size(); t += 3)
    {
        uint32_t a = I[t], bb = I[t + 1], c = I[t + 2];
        if (a < v0 || bb < v0 || c < v0 || a >= nv || bb >= nv || c >= nv)
        {
            if (!nIdx++) eIdx = std::to_string(a) + "," + std::to_string(bb) + "," + std::to_string(c);
            continue;
        }
        V3 pa = P(V[a].pos), pb = P(V[bb].pos), pc = P(V[c].pos);
        V3 cr = geo::Cross(pb - pa, pc - pa);
        if (!(0.5f * geo::Length(cr) > 1e-8f))
        {
            if (!nDeg++) eDeg = Fmt(pa) + " " + kMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
            continue;
        }
        float worst = std::min({geo::Dot(cr, P(V[a].normal)), geo::Dot(cr, P(V[bb].normal)), geo::Dot(cr, P(V[c].normal))});
        if (!(worst > 0) && !nWind++) eWind = Fmt(pa) + " " + kMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
        ++triByMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
    }
    for (size_t i = v0; i < nv; ++i) ++vertByMat[std::min<uint32_t>(V[i].material, MAT_COUNT - 1)];
    Fail("index_range", nIdx, eIdx);
    Fail("degenerate", nDeg, eDeg);
    Fail("winding", nWind, eWind);

    // ---- ground coverage: every asphalt/dirt triangle is outside the footprints (checked above) and the
    // ground spans the courtyard.
    const geo::ScenerySite site = geo::ComputeSite(cfg, blocks);
    CheckGroundSeams(cfg, site, scene.mesh, v0, i0, strictSeams);

    // Ask the life builder for its object ranges so the finish and height
    // checks cover whole objects, including their lids, knots and cut edges.
    {
        SceneGeometry life;
        geo::MeshBuilder lifeBuilder(life.mesh);
        std::vector<geo::CourtyardObject> objects;
        geo::BuildCourtyardLife(cfg, site, lifeBuilder, life, &objects);
        size_t bins = 0, bags = 0, swans = 0, planters = 0, lidSnow = 0;
        std::set<int> binPaint;   // red to blue ratio: the hue, whatever the fading
        for (const auto& object : objects)
        {
            const bool bin = object.name.starts_with("bin_container_");
            const bool bag = object.name.starts_with("rubbish_bag_");
            const bool swan = object.name.starts_with("tyre_swan_");
            const bool planter = object.name.starts_with("tyre_planter_");
            if (!bin && !bag && !swan && !planter) continue;
            bins += bin;
            bags += bag;
            swans += swan;
            planters += planter;
            float top = -1.0f;
            size_t finish = 0, badPaint = 0, proud = 0, groove = 0, other = 0;
            for (size_t i = object.firstVertex; i < object.firstVertex + object.vertexCount; ++i)
            {
                const Vertex& v = life.mesh.vertices[i];
                top = std::max(top, v.pos.y - object.position.y);
                const bool enamel = v.material == MAT_PAINTED_METAL && v.panelSize.y <= -3.0f;
                if (bin && enamel)
                    ++finish;
                if (enamel)
                {   // yard enamel: rubber under a swan, steel under a bin; pale paint, wear and sheet place in range
                    const float lum = 0.2126f * v.windowRect.x + 0.7152f * v.windowRect.y + 0.0722f * v.windowRect.z;
                    const bool onSheet = v.panelSize.x <= 0.0f || (v.panelPos.x >= 0 && v.panelPos.x <= v.panelSize.x &&
                                                                 v.panelPos.y >= 0 && v.panelPos.y <= -3.0f - v.panelSize.y + 1e-4f);
                    if ((v.panelSize.x < 0) != swan || !(v.flags & VF_ALBEDO_OVERRIDE) || lum < 0.18f || lum > 0.75f ||
                        v.windowRect.w < 0.6f || v.extra.y < 0 || v.extra.y > 1 || !onSheet)
                        ++badPaint;
                    if (bin) binPaint.insert(static_cast<int>(std::lround(20.0f * v.windowRect.x / v.windowRect.z)));
                    if (swan) (v.extra.y > 0.9f ? proud : v.extra.y < 0.01f ? groove : other)++;
                }
                if (bin && v.material == MAT_SNOW)
                    ++lidSnow;
                if ((swan && enamel) ||
                    (planter && v.material == MAT_CLOTH))
                    ++finish;
            }
            if (badPaint > 0)
                Fail("yard_enamel", static_cast<int>(badPaint), object.name + " has paint, wear or sheet values out of range");
            if (swan && (proud == 0 || groove == 0))
                Fail("swan_wear", 1, object.name + " does not wear on the tread before the grooves");
            if (bin && (finish < 200 || top < 1.18f))
                Fail("bin_shell", 1, object.name + " lacks a formed body, rim or trunnions");
            if (bag && (object.vertexCount < 200 || top < 0.19f))
                Fail("bag_profile", 1, object.name + " lacks gathered profile");
            if (swan && (finish < 400 || top < 0.65f))
                Fail("swan_profile", 1, object.name + " lacks a raised tread strip");
            if (planter && (finish < 400 || top < 0.15f))
                Fail("planter_profile", 1, object.name + " lacks the tyre bead and tread");
            std::printf("  decor %-18s %s yaw %.1f: %u tris\n", object.name.c_str(),
                        Fmt(object.position).c_str(), object.yaw, object.indexCount / 3);
        }
        if (site.binPad.valid && bins && (bins != static_cast<size_t>(std::clamp(cfg.Int("life", "bins", 4), 3, 4)) || bags != 6))
            Fail("bin_pad_objects", 1, "placed bin pad has a partial set of bins or bags");
        if (bins > 1 && binPaint.size() != 2)
            Fail("bin_paint", 1, "the bins are not one lot of paint and one odd one out");
        std::printf("  bins: %zu paints, %zu lid snow vertices\n", binPaint.size(), lidSnow);
        std::printf("  tested %zu bins, %zu bags, %zu swans, %zu planters\n", bins, bags, swans, planters);
    }

    float gx0 = 1e30f, gx1 = -1e30f, gz0 = 1e30f, gz1 = -1e30f;
    for (size_t i = v0; i < nv; ++i)
        if (V[i].material == MAT_ASPHALT || V[i].material == MAT_DIRT)
        {
            gx0 = std::min(gx0, V[i].pos.x);
            gx1 = std::max(gx1, V[i].pos.x);
            gz0 = std::min(gz0, V[i].pos.z);
            gz1 = std::max(gz1, V[i].pos.z);
        }
    if (!(gx0 <= site.courtyard.x0 && gx1 >= site.courtyard.x1 && gz0 <= site.courtyard.z0 && gz1 >= site.courtyard.z1))
        Fail("ground_extent", 1, "ground does not cover the courtyard");
    std::printf("  ground spans x %.1f..%.1f, z %.1f..%.1f (courtyard x %.1f..%.1f, z %.1f..%.1f)\n", gx0, gx1, gz0, gz1,
                site.courtyard.x0, site.courtyard.x1, site.courtyard.z0, site.courtyard.z1);
    if (SiteBlocked(site, site.footprints[0].area.x0 + 1, site.footprints[0].area.z0 + 1, 0) == false)
        Fail("site_blocked", 1, "SiteBlocked false inside the main footprint");

    // ---- markers and lights
    auto countMarker = [&](const char* name) {
        size_t c = 0;
        for (const auto& m : scene.markers) c += m.name == name ? 1 : 0;
        return c;
    };
    if (countMarker("block_center") != 1) Fail("marker_block_center", 1, std::to_string(countMarker("block_center")) + " found");
#ifndef SCENERYTEST_NO_PROPS
    if (countMarker("playground") != 1) Fail("marker_playground", 1, std::to_string(countMarker("playground")) + " found");
    size_t flick1 = 0, lamps = 0;
    for (size_t i = 0; i < scene.lights.size(); ++i)
    {
        flick1 += LightFlickerChannel(scene.lights[i]) == 1.0f ? 1 : 0;
        lamps += i >= l0 ? 1 : 0;
    }
    if (flick1 != 1) Fail("flicker_channel_1", 1, std::to_string(flick1) + " lights on channel 1 (want exactly 1)");
    const int wantLamps = cfg.Int("scenery", "lamps", 4);
    if (static_cast<int>(lamps) < wantLamps) Fail("lamps", 1, std::to_string(lamps) + " scenery lights, want " + std::to_string(wantLamps));
#else
    std::printf("  (skipped: playground marker, lamps, flicker channel 1 - BuildProps is a stand-in)\n");
#endif
#ifndef SCENERYTEST_NO_TREES
    if (triByMat[MAT_BARK] == 0) Fail("trees", 1, "no MAT_BARK triangles");
    if (triByMat[MAT_BARK] >= 275000) Fail("tree_budget", 1, std::to_string(triByMat[MAT_BARK]) + " bark triangles");
#else
    std::printf("  (skipped: tree checks - BuildTrees is a stand-in)\n");
#endif
    {
        const auto& mk = scene.markers;
        for (const auto& m : mk)
            if (m.name == "block_center" || m.name == "playground")
                std::printf("  marker %-14s (%.2f, %.2f, %.2f) n (%.2f, %.2f, %.2f)\n", m.name.c_str(), m.pos.x, m.pos.y, m.pos.z,
                            m.normal.x, m.normal.y, m.normal.z);
    }

    std::printf("\nScenery per material      vertices   triangles\n");
    for (uint32_t m = 0; m < MAT_COUNT; ++m)
        if (vertByMat[m] || triByMat[m]) std::printf("  %2u %-14s %10zu %11zu\n", m, kMat[m], vertByMat[m], triByMat[m]);
    std::printf("Scenery lights:\n");
    for (size_t i = l0; i < scene.lights.size(); ++i)
    {
        const PointLight& l = scene.lights[i];
        std::printf("  (%7.2f, %5.2f, %7.2f) colour (%.2f, %.2f, %.2f) range %.1f intensity %.1f flicker %.0f\n", l.pos.x, l.pos.y,
                    l.pos.z, l.color.x, l.color.y, l.color.z, l.range, l.intensity, static_cast<float>(LightFlickerChannel(l)));
    }

    const int outputArg = strictSeams ? 2 : 1;
    fs::path out = argc > outputArg ? fs::path(argv[outputArg]) : fs::absolute(argv[0]).parent_path() / "scenery_top.bmp";
    const float pad = 4;
    Preview(scene, out, site.courtyard.x0 - pad, site.courtyard.z0 - pad - 25, site.courtyard.x1 + pad, site.courtyard.z1 + pad, 4.0f);

    std::printf("\nscenerytest: %s (%d failing check%s)\n", g_fail ? "FAILED" : "passed", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}

// interiortest [path/to/scene.cfg] - checks the modelled hero flat (interior track).
//
// Builds the flat's block, its facade life and the interiors (no scene-wide AO bake) twice, then checks:
//   vertices      finite, unit normals, winding agrees with the normals, indices in range, no degenerate triangles
//   flags         VF_INDOOR | VF_NO_SNOW on every interior vertex
//   panes         VF_REAL_INTERIOR exactly on the glass in front of the modelled rooms
//   shell         rays from inside each room leave it only through its glazed openings
//   overlaps      furniture / appliance / fixture boxes do not overlap beyond declared contacts
//   support       every furniture / appliance object stands on an upward surface (within 5 mm)
//   clearances    every clearance box is free of geometry
//   dimensions    key sizes within the researched ranges (docs/agent-reports/interior.md)
//   joints        jointed furniture (the armchair): every declared joint is a real contact between its two
//                 parts, every part is joined, the joint graph is one piece that reaches the floor, and the
//                 design's functional sizes are within the researched ranges
//   lights        two indoor lamps on the hero channel; the kitchen pendant is the shadowed light
//   determinism   two builds hash identical
//   budget        triangles of the flat <= 150k
// Exit code 0 when everything passes.
#include "config.h"
#include "shared/light_desc.h"
#include "geometry/block_gen.h"
#include "geometry/facade_life.h"
#include "geometry/interior.h"
#include "geometry/interior_kit.h"
#include "geometry/interior_parts.h"
#include "geometry/interior_plan.h"
#include "geometry/mesh_builder.h"
#include <algorithm>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {
using namespace sw;
using namespace sw::geo;
namespace fs = std::filesystem;

constexpr size_t kTriangleBudget = 150000;
constexpr float kSupportTol = 0.005f;     // bottom within 5 mm of a supporting surface
constexpr float kOverlapTol = 0.003f;     // boxes may touch / overlap by up to 3 mm
constexpr float kClearanceShrink = 0.001f;
constexpr int kShellRays = 384;           // per origin

fs::path FindConfig(const char* exe)
{
    std::error_code ec;
    for (fs::path p = fs::absolute(exe, ec).parent_path(); !p.empty(); p = p.parent_path())
    {
        const auto c = p / "data" / "scene.cfg";
        if (fs::is_regular_file(c, ec)) return c;
        if (p == p.parent_path()) break;
    }
    return "data/scene.cfg";
}

struct Checks
{
    int total = 0, failed = 0;
    bool Expect(bool ok, const char* group, const char* fmt, ...)
    {
        ++total;
        if (ok) return true;
        ++failed;
        std::printf("FAIL [%s] ", group);
        va_list ap;
        va_start(ap, fmt);
        std::vprintf(fmt, ap);
        va_end(ap);
        std::printf("\n");
        return false;
    }
};

V3 P(const float3& v) { return {v.x, v.y, v.z}; }
bool Finite(const float3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

struct Build
{
    SceneGeometry scene;
    size_t v0 = 0, i0 = 0;
    double seconds = 0;
};

Build BuildFlat(const Config& cfg, const interior::FlatPlan& plan)
{
    const auto t0 = std::chrono::steady_clock::now();
    Build out;
    MeshBuilder b(out.scene.mesh);
    std::vector<BlockInfo> blocks;
    blocks.push_back(BuildBlock(cfg, plan.block, plan.block == "block.main", b, out.scene));
    b.xf = Xform{};
    BuildFacadeLife(cfg, blocks, b, out.scene);
    b.xf = Xform{};
    out.v0 = out.scene.mesh.vertices.size();
    out.i0 = out.scene.mesh.indices.size();
    BuildInteriors(cfg, blocks, b, out.scene);
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

uint64_t Fnv(uint64_t h, const void* data, size_t n)
{
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

uint64_t HashBuild(const Build& b)
{
    uint64_t h = 1469598103934665603ull;
    const Mesh& m = b.scene.mesh;
    h = Fnv(h, m.vertices.data() + b.v0, (m.vertices.size() - b.v0) * sizeof(Vertex));
    h = Fnv(h, m.indices.data() + b.i0, (m.indices.size() - b.i0) * sizeof(uint32_t));
    h = Fnv(h, b.scene.lights.data(), b.scene.lights.size() * sizeof(PointLight));
    for (const auto& lb : b.scene.layoutBoxes)
    {
        h = Fnv(h, lb.name.data(), lb.name.size());
        h = Fnv(h, &lb.center, sizeof(lb.center));
        h = Fnv(h, &lb.halfExtent, sizeof(lb.halfExtent));
    }
    return h;
}

struct Box
{
    V3 mn, mx;
};
Box FlatBox(const SceneGeometry::LayoutBox& lb, const interior::FlatPlan& plan)
{
    const V3 c = plan.xf.InvPoint(P(lb.center));
    const V3 h = P(lb.halfExtent);
    return {c - h, c + h};
}
bool Inside(V3 p, V3 mn, V3 mx) { return p.x >= mn.x && p.x <= mx.x && p.y >= mn.y && p.y <= mx.y && p.z >= mn.z && p.z <= mx.z; }

// Ray vs triangle (Moller-Trumbore), both faces. Returns t or -1.
float RayTri(V3 o, V3 d, V3 a, V3 b, V3 c)
{
    const V3 e1 = b - a, e2 = c - a, pv = Cross(d, e2);
    const float det = Dot(e1, pv);
    if (std::fabs(det) < 1e-12f) return -1.0f;
    const float inv = 1.0f / det;
    const V3 tv = o - a;
    const float u = Dot(tv, pv) * inv;
    if (u < -1e-5f || u > 1.0f + 1e-5f) return -1.0f;
    const V3 qv = Cross(tv, e1);
    const float v = Dot(d, qv) * inv;
    if (v < -1e-5f || u + v > 1.0f + 1e-5f) return -1.0f;
    const float t = Dot(e2, qv) * inv;
    return t > 1e-5f ? t : -1.0f;
}

// Slab test; returns entry / exit along the ray (exit < entry: miss).
void RayBox(V3 o, V3 d, V3 mn, V3 mx, float& t0, float& t1)
{
    t0 = 0.0f;
    t1 = 1e30f;
    for (int k = 0; k < 3; ++k)
    {
        if (std::fabs(d[k]) < 1e-12f)
        {
            if (o[k] < mn[k] || o[k] > mx[k]) t1 = -1.0f;
            continue;
        }
        float a = (mn[k] - o[k]) / d[k], b = (mx[k] - o[k]) / d[k];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
}

// Triangle vs axis-aligned box overlap (separating axis test).
bool TriBox(V3 a, V3 b, V3 c, V3 mn, V3 mx)
{
    const V3 ctr = (mn + mx) * 0.5f, h = (mx - mn) * 0.5f;
    const V3 v[3] = {a - ctr, b - ctr, c - ctr};
    for (int k = 0; k < 3; ++k)
    {
        const float lo = std::min({v[0][k], v[1][k], v[2][k]}), hi = std::max({v[0][k], v[1][k], v[2][k]});
        if (lo > h[k] || hi < -h[k]) return false;
    }
    const V3 e[3] = {v[1] - v[0], v[2] - v[1], v[0] - v[2]};
    const V3 n = Cross(e[0], e[1]);
    {
        const float r = h.x * std::fabs(n.x) + h.y * std::fabs(n.y) + h.z * std::fabs(n.z);
        if (std::fabs(Dot(n, v[0])) > r) return false;
    }
    const V3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const V3& ei : e)
        for (const V3& u : axes)
        {
            const V3 ax = Cross(u, ei);
            if (Dot(ax, ax) < 1e-18f) continue;
            const float p0 = Dot(v[0], ax), p1 = Dot(v[1], ax), p2 = Dot(v[2], ax);
            const float r = h.x * std::fabs(ax.x) + h.y * std::fabs(ax.y) + h.z * std::fabs(ax.z);
            if (std::min({p0, p1, p2}) > r || std::max({p0, p1, p2}) < -r) return false;
        }
    return true;
}

bool StartsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

bool Declared(const std::string& a, const std::string& b)
{
    for (const auto& [x, y] : interior::DeclaredContacts())
        if ((StartsWith(a, x) && StartsWith(b, y)) || (StartsWith(a, y) && StartsWith(b, x))) return true;
    return false;
}

struct Range
{
    const char* what;
    float value, lo, hi;
};

// Separating-axis test of two furniture parts' oriented boxes, each grown by `tol` (touching counts).
bool PartsTouch(const interior::FurniturePart& p, const interior::FurniturePart& q, float tol)
{
    const V3 pa[3] = {p.ax, p.ay, p.az}, qa[3] = {q.ax, q.ay, q.az};
    const float ph[3] = {p.half.x + tol, p.half.y + tol, p.half.z + tol}, qh[3] = {q.half.x + tol, q.half.y + tol, q.half.z + tol};
    const V3 d = q.c - p.c;
    auto separated = [&](V3 axis) {
        const float len = Length(axis);
        if (len < 1e-6f) return false;
        axis = axis * (1.0f / len);
        float rp = 0, rq = 0;
        for (int i = 0; i < 3; ++i)
        {
            rp += ph[i] * std::fabs(Dot(pa[i], axis));
            rq += qh[i] * std::fabs(Dot(qa[i], axis));
        }
        return std::fabs(Dot(d, axis)) > rp + rq;
    };
    for (int i = 0; i < 3; ++i)
    {
        if (separated(pa[i]) || separated(qa[i])) return false;
        for (int j = 0; j < 3; ++j)
            if (separated(Cross(pa[i], qa[j]))) return false;
    }
    return true;
}

float PartBottom(const interior::FurniturePart& p)
{
    if (p.kind == interior::FurniturePart::Leg)   // the foot's rim: centre minus the radius across the tilt
    {
        const V3 foot = p.c - p.ay * p.half.y;
        return foot.y - p.r1 * std::sqrt(std::max(0.0f, 1.0f - p.ay.y * p.ay.y));
    }
    return p.c.y - p.half.x * std::fabs(p.ax.y) - p.half.y * std::fabs(p.ay.y) - p.half.z * std::fabs(p.az.y);
}

} // namespace

int main(int argc, char** argv)
{
    const fs::path cfgPath = argc > 1 ? fs::path(argv[1]) : FindConfig(argv[0]);
    Config cfg;
    std::string err;
    if (!cfg.Load(cfgPath.string(), &err))
    {
        std::printf("FAIL cannot load %s: %s\n", cfgPath.string().c_str(), err.c_str());
        return 1;
    }
    Checks ck;
    const interior::FlatPlan plan = interior::PlanFlat(cfg);
    if (!ck.Expect(plan.enabled, "config", "[interior] enabled = 0 or missing")) return 1;

    // ---- primitive orientation: a lathed cylinder and a tube must face outward (front faces visible)
    {
        SceneGeometry tmp;
        MeshBuilder tb(tmp.mesh);
        interior::Kit kit(tb, tmp, plan);
        kit.Use(interior::Look{});
        const V3 base = plan.rooms[0].inner.mn + V3{0.5f, 0.0f, 0.5f};
        kit.Lathe(base, {{0, 0}, {0.1f, 0}, {0.1f, 0.2f}, {0, 0.2f}}, 12);
        float worst = 1.0f;
        const V3 axisW = plan.xf.Point(base);
        for (const Vertex& v : tmp.mesh.vertices)
        {
            V3 rel = P(v.pos) - axisW;
            rel.y -= 0.1f;   // cylinder centre
            worst = std::min(worst, Dot(Normalize(rel), P(v.normal)));
        }
        ck.Expect(worst > 0.0f, "orientation", "lathe normals point into the solid (worst %.2f)", worst);
    }

    Build A = BuildFlat(cfg, plan);
    Build B = BuildFlat(cfg, plan);
    const SceneGeometry& sc = A.scene;
    const Mesh& m = sc.mesh;
    const size_t nv = m.vertices.size();
    const size_t flatTris = (m.indices.size() - A.i0) / 3;
    std::printf("[interiortest] build %.2f s; flat %zu verts, %zu tris\n", A.seconds, nv - A.v0, flatTris);

    // ---- determinism and budget
    ck.Expect(HashBuild(A) == HashBuild(B), "determinism", "two builds differ");
    ck.Expect(flatTris > 0 && flatTris <= kTriangleBudget, "budget", "%zu triangles (budget %zu)", flatTris, kTriangleBudget);

    // ---- vertices and flags
    size_t badV = 0, badFlags = 0;
    for (size_t i = A.v0; i < nv; ++i)
    {
        const Vertex& v = m.vertices[i];
        const float nl = Length(P(v.normal));
        if (!Finite(v.pos) || !Finite(v.normal) || !Finite(v.tangent) || std::fabs(nl - 1.0f) > 1e-3f)
        {
            if (badV++ < 5) std::printf("  bad vertex %zu at (%.3f %.3f %.3f) |n| %.4f\n", i, v.pos.x, v.pos.y, v.pos.z, nl);
        }
        if ((v.flags & (VF_INDOOR | VF_NO_SNOW)) != (VF_INDOOR | VF_NO_SNOW) || (v.flags & VF_FACADE) != 0u)
        {
            if (badFlags++ < 5) std::printf("  vertex %zu flags 0x%x\n", i, v.flags);
        }
    }
    ck.Expect(badV == 0, "vertices", "%zu invalid vertices", badV);
    ck.Expect(badFlags == 0, "flags", "%zu interior vertices without VF_INDOOR | VF_NO_SNOW", badFlags);
    size_t badIdx = 0, degen = 0, wind = 0;
    for (size_t t = A.i0; t + 2 < m.indices.size(); t += 3)
    {
        const uint32_t ia = m.indices[t], ib = m.indices[t + 1], ic = m.indices[t + 2];
        if (ia >= nv || ib >= nv || ic >= nv || ia < A.v0 || ib < A.v0 || ic < A.v0)
        {
            ++badIdx;
            continue;
        }
        const Vertex &a = m.vertices[ia], &b = m.vertices[ib], &c = m.vertices[ic];
        const V3 cr = Cross(P(b.pos) - P(a.pos), P(c.pos) - P(a.pos));
        if (!(0.5f * Length(cr) > 1e-8f))
        {
            if (degen++ < 5) std::printf("  degenerate triangle %zu at (%.3f %.3f %.3f) mat %u\n", t / 3, a.pos.x, a.pos.y, a.pos.z, a.material);
            continue;
        }
        const float worst = std::min({Dot(cr, P(a.normal)), Dot(cr, P(b.normal)), Dot(cr, P(c.normal))});
        if (!(worst > 0))
        {
            if (wind++ < 5) std::printf("  winding triangle %zu at (%.3f %.3f %.3f) mat %u\n", t / 3, a.pos.x, a.pos.y, a.pos.z, a.material);
        }
    }
    ck.Expect(badIdx == 0, "vertices", "%zu triangles index outside the flat's vertices", badIdx);
    ck.Expect(degen == 0, "vertices", "%zu degenerate triangles", degen);
    ck.Expect(wind == 0, "vertices", "%zu triangles wound against their normals", wind);

    // ---- panes: VF_REAL_INTERIOR exactly on the glass of the modelled rooms
    const interior::Opening& kw = plan.openings[0];
    const Box paneRegions[2] = {
        {kw.box.mn - V3{0.05f, 0.05f, 0.30f}, kw.box.mx + V3{0.05f, 0.05f, 0.0f}},
        {{plan.bayX0L, plan.floorY - 0.05f, -0.40f}, {plan.bayX0L + plan.panelW, plan.floorY + plan.floorH, plan.rooms[1].inner.mn.z}},
    };
    size_t realIn = 0, realOut = 0, missing = 0;
    for (size_t i = 0; i < A.v0; ++i)
    {
        const Vertex& v = m.vertices[i];
        if (v.material != MAT_GLASS) continue;
        const V3 p = plan.xf.InvPoint(P(v.pos));
        const bool in = Inside(p, paneRegions[0].mn, paneRegions[0].mx) || Inside(p, paneRegions[1].mn, paneRegions[1].mx);
        const bool real = (v.flags & VF_REAL_INTERIOR) != 0u;
        if (in && real) ++realIn;
        if (!in && real) ++realOut;
        if (in && !real) ++missing;
    }
    ck.Expect(realIn > 0, "panes", "no VF_REAL_INTERIOR pane in front of the flat");
    ck.Expect(realOut == 0, "panes", "%zu VF_REAL_INTERIOR glass vertices outside the flat", realOut);
    ck.Expect(missing == 0, "panes", "%zu glass vertices of the flat without VF_REAL_INTERIOR", missing);

    // ---- triangles near the flat (local space) for the ray and box tests
    V3 fmn = plan.rooms[0].inner.mn, fmx = plan.rooms[0].inner.mx;
    for (const auto& r : plan.rooms)
    {
        fmn = Min(fmn, r.inner.mn);
        fmx = Max(fmx, r.inner.mx);
    }
    fmn = fmn - V3{1.0f, 1.0f, 1.5f};
    fmx = fmx + V3{1.0f, 1.0f, 1.0f};
    struct Tri { V3 a, b, c; uint32_t mat; bool flat; };
    std::vector<Tri> near, nearAll;   // near: opaque (glass excluded); nearAll: everything
    auto collect = [&](const std::vector<uint32_t>& idx) {
        for (size_t t = 0; t + 2 < idx.size(); t += 3)
        {
            const Vertex& va = m.vertices[idx[t]];
            Tri tr{plan.xf.InvPoint(P(va.pos)), plan.xf.InvPoint(P(m.vertices[idx[t + 1]].pos)),
                   plan.xf.InvPoint(P(m.vertices[idx[t + 2]].pos)), va.material, idx[t] >= A.v0};
            if (!Inside(tr.a, fmn, fmx) && !Inside(tr.b, fmn, fmx) && !Inside(tr.c, fmn, fmx)) continue;
            nearAll.push_back(tr);
            if (tr.mat != MAT_GLASS && tr.mat != MAT_GLASSWARE) near.push_back(tr);
        }
    };
    collect(m.indices);
    collect(sc.transparentIndices);

    // ---- shell closure
    for (size_t r = 0; r < plan.rooms.size(); ++r)
    {
        const interior::Room& room = plan.rooms[r];
        const V3 c = (room.inner.mn + room.inner.mx) * 0.5f;
        const float F = room.inner.mn.y;
        size_t escaped = 0, leaks = 0;
        for (float h : {0.6f, 1.3f, 1.9f})
        {
            const V3 o{c.x, F + h, c.z};
            for (int i = 0; i < kShellRays; ++i)
            {   // Fibonacci sphere
                const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(kShellRays);
                const float rr = std::sqrt(std::max(0.0f, 1.0f - y * y)), ph = 2.39996323f * static_cast<float>(i);
                const V3 d{rr * std::cos(ph), y, rr * std::sin(ph)};
                bool hit = false;
                for (const Tri& t : near)
                    if (RayTri(o, d, t.a, t.b, t.c) > 0.0f)
                    {
                        hit = true;
                        break;
                    }
                if (hit) continue;
                ++escaped;
                bool viaOpening = false;
                for (const interior::Opening& op : plan.openings)
                {
                    if (op.room != static_cast<int>(r) || !op.glazed) continue;
                    float t0, t1;
                    RayBox(o, d, op.box.mn - V3{0.01f, 0.01f, 0.01f}, op.box.mx + V3{0.01f, 0.01f, 0.01f}, t0, t1);
                    viaOpening = viaOpening || t1 >= t0;
                }
                if (!viaOpening && leaks++ < 3)
                    std::printf("  %s: ray from (%.2f %.2f %.2f) dir (%.3f %.3f %.3f) escapes\n", room.name.c_str(), o.x, o.y, o.z, d.x,
                                d.y, d.z);
            }
        }
        std::printf("[interiortest] shell %s: %zu of %d rays leave through the glazing\n", room.name.c_str(), escaped, 3 * kShellRays);
        ck.Expect(leaks == 0, "shell", "%s: %zu rays escape outside the openings", room.name.c_str(), leaks);
        ck.Expect(escaped > 0, "shell", "%s: no ray reaches the window (closed glazing?)", room.name.c_str());
    }

    // ---- layout: our boxes (kitchen_* / living_*)
    std::vector<const SceneGeometry::LayoutBox*> objs, clears;
    std::vector<Box> objBox;
    for (const auto& lb : sc.layoutBoxes)
    {
        if (!StartsWith(lb.name, "kitchen") && !StartsWith(lb.name, "living")) continue;
        if (lb.kind == "clearance") clears.push_back(&lb);
        else if (lb.kind != "room")
        {
            objs.push_back(&lb);
            objBox.push_back(FlatBox(lb, plan));
        }
    }
    ck.Expect(objs.size() > 40, "layout", "only %zu object boxes", objs.size());
    ck.Expect(clears.size() >= 8, "layout", "only %zu clearance boxes", clears.size());

    // overlaps
    for (size_t i = 0; i < objs.size(); ++i)
        for (size_t j = i + 1; j < objs.size(); ++j)
        {
            const Box &a = objBox[i], &b = objBox[j];
            const V3 ov = Min(a.mx, b.mx) - Max(a.mn, b.mn);
            if (ov.x <= kOverlapTol || ov.y <= kOverlapTol || ov.z <= kOverlapTol) continue;
            if (Declared(objs[i]->name, objs[j]->name)) continue;
            ck.Expect(false, "overlap", "%s and %s overlap by (%.3f %.3f %.3f) m", objs[i]->name.c_str(), objs[j]->name.c_str(), ov.x,
                      ov.y, ov.z);
        }

    // support: an upward-facing triangle (not glass) at the object's bottom inside its footprint
    for (size_t i = 0; i < objs.size(); ++i)
    {
        if (objs[i]->kind != "furniture" && objs[i]->kind != "appliance") continue;
        const Box& bx = objBox[i];
        bool ok = false;
        for (const Tri& t : near)
        {
            const V3 n = Cross(t.b - t.a, t.c - t.a);
            if (n.y <= 0.7f * Length(n)) continue;
            const float tmin = std::min({t.a.y, t.b.y, t.c.y}), tmax = std::max({t.a.y, t.b.y, t.c.y});
            if (tmax < bx.mn.y - kSupportTol || tmin > bx.mn.y + kSupportTol) continue;
            const float x0 = std::min({t.a.x, t.b.x, t.c.x}), x1 = std::max({t.a.x, t.b.x, t.c.x});
            const float z0 = std::min({t.a.z, t.b.z, t.c.z}), z1 = std::max({t.a.z, t.b.z, t.c.z});
            if (x1 < bx.mn.x || x0 > bx.mx.x || z1 < bx.mn.z || z0 > bx.mx.z) continue;
            ok = true;
            break;
        }
        ck.Expect(ok, "support", "%s (bottom %.3f m above the floor) stands on nothing", objs[i]->name.c_str(),
                  bx.mn.y - plan.floorY);
    }

    // clearances
    for (const auto* cl : clears)
    {
        Box bx = FlatBox(*cl, plan);
        bx.mn = bx.mn + V3{kClearanceShrink, kClearanceShrink, kClearanceShrink};
        bx.mx = bx.mx - V3{kClearanceShrink, kClearanceShrink, kClearanceShrink};
        size_t hits = 0;
        V3 where{};
        for (const Tri& t : nearAll)
            if (TriBox(t.a, t.b, t.c, bx.mn, bx.mx))
            {
                if (hits++ == 0) where = (t.a + t.b + t.c) * (1.0f / 3.0f);
            }
        ck.Expect(hits == 0, "clearance", "%s: %zu triangles inside, first at (%.3f %.3f %.3f)", cl->name.c_str(), hits, where.x, where.y,
                  where.z);
    }

    // ---- key dimensions
    auto boxOf = [&](const char* name) -> const Box* {
        for (size_t i = 0; i < objs.size(); ++i)
            if (objs[i]->name == name) return &objBox[i];
        return nullptr;
    };
    auto clearOf = [&](const char* name) -> Box {
        for (const auto* c : clears)
            if (c->name == name) return FlatBox(*c, plan);
        return {};
    };
    const float F = plan.floorY;
    const interior::Room& kr = plan.rooms[0];
    std::vector<Range> ranges;
    ranges.push_back({"ceiling height", kr.inner.mx.y - kr.inner.mn.y, 2.50f, 2.70f});
    ranges.push_back({"kitchen area m2", (kr.inner.mx.x - kr.inner.mn.x) * (kr.inner.mx.z - kr.inner.mn.z), 5.9f, 9.4f});
    ranges.push_back({"window sill above floor", kw.box.mn.y - F, 0.80f, 0.90f});
    ranges.push_back({"kitchen door height", plan.openings[1].box.mx.y - F, 1.95f, 2.10f});
    const char* need[] = {"kitchen_table", "kitchen_base_cabinet", "kitchen_stove", "kitchen_fridge", "kitchen_stool_a",
                          "kitchen_wall_cupboards", "kitchen_radiator", "living_sofa", "living_stenka"};
    bool all = true;
    for (const char* n : need) all = ck.Expect(boxOf(n) != nullptr, "layout", "missing object %s", n) && all;
    if (all)
    {
        const Box &tb = *boxOf("kitchen_table"), &cb = *boxOf("kitchen_base_cabinet"), &st = *boxOf("kitchen_stove");
        const Box &fr = *boxOf("kitchen_fridge"), &sa = *boxOf("kitchen_stool_a"), &wc = *boxOf("kitchen_wall_cupboards");
        const Box &rd = *boxOf("kitchen_radiator"), &so = *boxOf("living_sofa"), &un = *boxOf("living_stenka");
        ranges.push_back({"table height", tb.mx.y - F, 0.70f, 0.78f});
        ranges.push_back({"counter height", cb.mx.y - F, 0.82f, 0.90f});
        ranges.push_back({"base cabinet depth", cb.mx.x - cb.mn.x, 0.50f, 0.65f});
        ranges.push_back({"wall cupboard depth (with knobs)", wc.mx.x - wc.mn.x, 0.25f, 0.35f});
        ranges.push_back({"stove height (with back guard)", st.mx.y - F, 0.85f, 1.00f});
        ranges.push_back({"stove width", st.mx.z - st.mn.z, 0.45f, 0.60f});
        ranges.push_back({"fridge height", fr.mx.y - F, 1.20f, 1.75f});
        ranges.push_back({"stool seat height", sa.mx.y - F, 0.40f, 0.47f});
        ranges.push_back({"table top above seat", tb.mx.y - sa.mx.y, 0.27f, 0.33f});
        ranges.push_back({"radiator depth (with 40 mm wall gap)", rd.mx.z - rd.mn.z, 0.17f, 0.20f});
        ranges.push_back({"sofa seat depth", so.mx.x - so.mn.x, 0.80f, 0.95f});
        ranges.push_back({"wall unit height", un.mx.y - F, 1.90f, 2.40f});
        ranges.push_back({"wall unit depth", un.mx.x - un.mn.x, 0.40f, 0.60f});
    }
    const Box kroute = clearOf("kitchen_route_window"), lroute = clearOf("living_route");
    ranges.push_back({"kitchen route width", kroute.mx.x - kroute.mn.x, 0.899f, 2.0f});
    ranges.push_back({"living route width", lroute.mx.x - lroute.mn.x, 0.899f, 2.0f});
    for (const Range& r : ranges)
    {
        std::printf("[interiortest] %-38s %.3f  [%.2f, %.2f]\n", r.what, static_cast<double>(r.value), static_cast<double>(r.lo),
                    static_cast<double>(r.hi));
        ck.Expect(r.value >= r.lo && r.value <= r.hi, "dimensions", "%s = %.3f outside [%.2f, %.2f]", r.what, r.value, r.lo, r.hi);
    }

    // ---- jointed furniture: the armchair's declared joints against its geometry
    {
        const interior::FurnitureDesign chair = interior::ArmchairDesign();
        const auto& parts = chair.parts;
        const size_t np = parts.size();
        std::vector<int> degree(np, 0);
        std::vector<std::vector<int>> adj(np);
        for (const auto& j : chair.joints)
        {
            const bool idx = j.a >= 0 && j.b >= 0 && static_cast<size_t>(j.a) < np && static_cast<size_t>(j.b) < np && j.a != j.b;
            if (!ck.Expect(idx, "joints", "armchair joint (%d, %d) names no pair of parts", j.a, j.b)) continue;
            const auto &pa = parts[static_cast<size_t>(j.a)], &pb = parts[static_cast<size_t>(j.b)];
            ck.Expect(PartsTouch(pa, pb, 0.001f), "joints", "armchair %s joint between %s and %s: the parts do not touch", j.how,
                      pa.name.c_str(), pb.name.c_str());
            ++degree[static_cast<size_t>(j.a)];
            ++degree[static_cast<size_t>(j.b)];
            adj[static_cast<size_t>(j.a)].push_back(j.b);
            adj[static_cast<size_t>(j.b)].push_back(j.a);
        }
        // every part joined, and the graph one piece reached from the parts standing on the floor
        std::vector<char> seen(np, 0);
        std::vector<int> stack;
        int onFloor = 0;
        for (size_t i = 0; i < np; ++i)
        {
            ck.Expect(degree[i] > 0, "joints", "armchair part %s is joined to nothing", parts[i].name.c_str());
            const float b = PartBottom(parts[i]);
            ck.Expect(b > -0.001f, "joints", "armchair part %s goes %.4f m through the floor", parts[i].name.c_str(), -b);
            if (b < 0.001f)
            {
                ++onFloor;
                seen[i] = 1;
                stack.push_back(static_cast<int>(i));
            }
        }
        while (!stack.empty())
        {
            const int i = stack.back();
            stack.pop_back();
            for (int j : adj[static_cast<size_t>(i)])
                if (!seen[static_cast<size_t>(j)]) { seen[static_cast<size_t>(j)] = 1; stack.push_back(j); }
        }
        ck.Expect(onFloor == 4, "joints", "armchair stands on %d parts (expected four legs)", onFloor);
        for (size_t i = 0; i < np; ++i)
            ck.Expect(seen[i] != 0, "joints", "armchair part %s is not connected to the legs", parts[i].name.c_str());
        std::printf("[interiortest] armchair: %zu parts, %zu joints, %d on the floor\n", np, chair.joints.size(), onFloor);
        // Sources: docs/agent-reports/interior.md "Armchair" (GOST 13025.2-85 seat depth and width; dealer listings).
        const Range cr[] = {{"armchair seat height", chair.seatHeight, 0.38f, 0.45f},
                            {"armchair seat depth (GOST 450-600)", chair.seatDepth, 0.45f, 0.60f},
                            {"armchair seat width (GOST >= 480)", chair.seatWidth, 0.48f, 0.60f},
                            {"armchair arm height", chair.armHeight, 0.52f, 0.60f},
                            {"armchair between arms", chair.betweenArms, 0.48f, 0.60f},
                            {"armchair back rake deg", chair.backRakeDeg, 8.0f, 20.0f}};
        for (const Range& r : cr)
        {
            std::printf("[interiortest] %-38s %.3f  [%.2f, %.2f]\n", r.what, static_cast<double>(r.value), static_cast<double>(r.lo),
                        static_cast<double>(r.hi));
            ck.Expect(r.value >= r.lo && r.value <= r.hi, "dimensions", "%s = %.3f outside [%.2f, %.2f]", r.what, r.value, r.lo, r.hi);
        }
        if (const Box* ab = boxOf("living_armchair"); ck.Expect(ab != nullptr, "layout", "missing object living_armchair"))
        {
            const Range ar[] = {{"armchair width", ab->mx.z - ab->mn.z, 0.58f, 0.72f},
                                {"armchair depth", ab->mx.x - ab->mn.x, 0.68f, 0.82f},
                                {"armchair height", ab->mx.y - F, 0.75f, 0.90f}};
            for (const Range& r : ar)
            {
                std::printf("[interiortest] %-38s %.3f  [%.2f, %.2f]\n", r.what, static_cast<double>(r.value),
                            static_cast<double>(r.lo), static_cast<double>(r.hi));
                ck.Expect(r.value >= r.lo && r.value <= r.hi, "dimensions", "%s = %.3f outside [%.2f, %.2f]", r.what, r.value, r.lo,
                          r.hi);
            }
        }
    }

    // ---- lights and markers
    int kitchenLights = 0;
    std::vector<V3> livingBulbs;
    const PointLight* firstShadow = nullptr;
    for (const PointLight& l : sc.lights)
    {
        if (l.shadowSlot > 0.5f && !firstShadow) firstShadow = &l;
        if (l.indoor < 0.5f) continue;
        const V3 p = plan.xf.InvPoint(P(l.pos));
        if (LightCircuit(l) == LIGHT_CHANNEL_HERO)
        {
            ++kitchenLights;
            ck.Expect(Inside(p, kr.inner.mn, kr.inner.mx) && l.axis.y < -0.99f && l.radius > 0.0f,
                      "lights", "hero pendant must be in the kitchen with a downward shade");
        }
        else if (LightCircuit(l) == LIGHT_CHANNEL_LIVING)
        {
            livingBulbs.push_back(p);
            const auto& room = plan.rooms[1].inner;
            ck.Expect(Inside(p, room.mn, room.mx) && l.axis.y > 0.99f && l.radius > 0.0f && l.shadowSlot == 0.0f,
                      "lights", "living bulb must be in the living room with an upward shade and no shadow cube");
        }
        else
            ck.Expect(false, "lights", "unexpected indoor light channel %.1f", static_cast<double>(LightCircuit(l)));
        ck.Expect(l.range > 0.5f && l.range <= 4.0f, "lights", "indoor light range %.2f", l.range);
    }
    ck.Expect(kitchenLights == 1, "lights", "%d HERO pendant lights (expected 1)", kitchenLights);
    ck.Expect(livingBulbs.size() == 3, "lights", "%zu LIVING bulbs (expected 3)", livingBulbs.size());
    for (size_t i = 0; i < livingBulbs.size(); ++i)
        for (size_t j = i + 1; j < livingBulbs.size(); ++j)
            ck.Expect(std::abs(Length(livingBulbs[i] - livingBulbs[j]) - 0.24f * std::sqrt(3.0f)) < 0.002f,
                      "lights", "the living bulbs must follow the three evenly spaced chandelier arms");
    if (ck.Expect(firstShadow != nullptr, "lights", "no light with shadowSlot = 1"))
    {
        const V3 p = plan.xf.InvPoint(P(firstShadow->pos));
        ck.Expect(firstShadow->indoor > 0.5f && Inside(p, kr.inner.mn, kr.inner.mx), "lights",
                  "the first shadowed light is not the kitchen lamp");
    }
    for (const char* mk : {"interior_kitchen", "interior_living"})
    {
        bool found = false;
        for (const auto& k : sc.markers) found = found || k.name == mk;
        ck.Expect(found, "markers", "missing marker %s", mk);
    }

    std::printf("[interiortest] %d checks, %d failed\n", ck.total, ck.failed);
    return ck.failed == 0 ? 0 : 1;
}

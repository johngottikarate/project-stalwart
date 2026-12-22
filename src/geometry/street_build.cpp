// street_build.cpp - BuildStreet: the street track's geometry, lights and layout records.
//
// Everything is real geometry with thickness, seated on the plan's analytic design heights (street_plan.cpp):
//   curbs        BR 100.30.15 road curbs (1.0 x 0.30 x 0.15 m, exposed 0.15 m, dropped to 0.015 m at the
//                accessible crossing) and BR 100.20.8 garden curbs, a few settled or chipped stones;
//   sidewalks    asphalt slabs 0.15 m above the carriageway datum, ramped down at the dropped curbs;
//   porch        landing and risers, cast canopy on two steel posts with roofing felt, a steel drip edge and
//                icicles, a wall lamp (outdoor PointLight), bench, concrete litter urn, intercom, pram rails;
//   inlets       cast-iron grates in the gutter at the profile's low points;
//   lamps        tapered concrete poles with steel bracket arms and cobra heads (DRL light);
//   snow         ploughed banks and corner piles (MAT_SNOW), a trodden desire line, standing water in
//                settled asphalt, darker asphalt repairs, the concrete bin pad, a muddy informal parking spot.
// MAT_SNOW sub-kinds go to Vertex.extra.y (0 ploughed, 1 trodden, 2 water, 3 ice), read by street_mat.hlsli.
// MAT_PAINTED_METAL colours use VF_ALBEDO_OVERRIDE (windowRect.rgb linear albedo, windowRect.a roughness).
#include "geometry/block_roof.h"
#include "geometry/slab_shade.h"
#include "shared/light_desc.h"
#include "shared/roof_shared.h"
#include "geometry/street.h"
#include "geometry/street_snow.h"
#include "shared/cloth_shared.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

namespace sw::geo {
namespace {

constexpr V3 kUp{0, 1, 0};
constexpr float kRoadCurbH = 0.30f, kRoadCurbW = 0.15f;     // GOST 6665-91 BR 100.30.15
constexpr float kGardenCurbH = 0.20f, kGardenCurbW = 0.08f; // BR 100.20.8
constexpr float kStoneLen = 1.0f;
constexpr float kSlabBottom = 0.22f;                         // sidewalk / path slab depth below its top

// Snow sub-kinds (Vertex.extra.y) for shaders/street_mat.hlsli.
constexpr float kSnowPloughed = 0.0f, kSnowTrodden = 1.0f, kSnowWater = 2.0f, kSnowIce = 3.0f;

struct RGB { float r, g, b; };
constexpr RGB kPaintGreen{0.10f, 0.20f, 0.12f};    // canopy posts, rails (old green enamel)
constexpr RGB kPaintGrey{0.20f, 0.21f, 0.22f};     // intercom, lamp heads
constexpr RGB kPaintBlue{0.09f, 0.14f, 0.22f};     // drip edge

class Builder
{
public:
    Builder(const Config& cfg, const ScenerySite& site, const StreetPlan& plan, MeshBuilder& b, SceneGeometry& scene,
            const std::function<float(float, float)>& groundY)
        : cfg_(cfg), site_(site), P_(plan), b_(b), scene_(scene), groundY_(groundY),
          rng_(static_cast<uint64_t>(cfg.Int("street", "seed", 1986)) ^ 0xb1d5ull)
    {
    }

    void Run()
    {
        b_.xf = Xform{};
        b_.panel = nullptr;
        b_.facade = false;
        b_.flags = 0;
        b_.maxCell = 0.75f;
        const size_t v0 = scene_.mesh.vertices.size();
        Sidewalks();
        Curbs();
        Porch();
        Slabs();
        Inlets();
        Lamps();
        Patches();
        LawnBay();
        Snow();
        Puddles();
        DesireLines();
        b_.flags = 0;
        for (auto bx : P_.boxes)
        {
            // Outdoor furniture stands on the lawn (the plan has no ground heights): seat its box on the ground
            // grid so layoutcheck's support rays start at the real surface.
            if (bx.kind == "furniture") bx.center.y = groundY_(bx.center.x, bx.center.z) + bx.halfExtent.y;
            scene_.layoutBoxes.push_back(bx);
        }
        for (const auto& p : P_.paths) scene_.layoutPaths.push_back(p);
        std::printf("[street] %zu curb stones (%zu dropped, %zu settled), %zu sidewalk tris, %zu inlets, %zu lamps (%zu lit), "
                    "%zu snow stores, %zu puddles; %zu verts / %zu tris, %zu boxes, %zu paths\n",
                    stones_, dropped_, settled_, sidewalkTris_, P_.inlets.size(), P_.lamps.size(), litLamps_, P_.snow.size(),
                    puddles_, scene_.mesh.vertices.size() - v0, tris_, P_.boxes.size(), P_.paths.size());
    }

private:
    const Config& cfg_;
    const ScenerySite& site_;
    const StreetPlan& P_;
    MeshBuilder& b_;
    SceneGeometry& scene_;
    const std::function<float(float, float)>& groundY_;
    Rng rng_;
    size_t stones_ = 0, dropped_ = 0, settled_ = 0, sidewalkTris_ = 0, tris_ = 0, litLamps_ = 0, puddles_ = 0;
    size_t mounds_ = 0, snowTris_ = 0;

    // ------------------------------------------------------------------ low-level emission
    uint32_t Vtx(V3 p, V3 n)
    {
        V3 T = std::fabs(n.y) > 0.7f ? V3{1, 0, 0} : Normalize(Cross(kUp, n) * -1.0f);
        T = Normalize(T - n * Dot(n, T));
        const V3 B = Cross(T, n);
        // uv in metres: horizontal faces use world xz, walls run along T and up.
        const float u = std::fabs(n.y) > 0.7f ? p.x : Dot(p, T);
        const float v = std::fabs(n.y) > 0.7f ? p.z : p.y;
        return b_.EmitUV(p, n, T, B, u, v);
    }
    // Flat triangle with its own normal, flipped toward `hint`; degenerate slivers are dropped.
    void FlatTri(V3 a, V3 c, V3 d, V3 hint)
    {
        V3 n = Cross(c - a, d - a);
        const float l = Length(n);
        if (l < 2e-6f) return;
        n = n * (1.0f / l);
        if (Dot(n, hint) < 0) n = -n;
        b_.Tri(Vtx(a, n), Vtx(c, n), Vtx(d, n), a, c, d, n);
        ++tris_;
    }
    void FlatQuad(V3 a, V3 c, V3 d, V3 e, V3 hint)
    {
        FlatTri(a, c, d, hint);
        FlatTri(a, d, e, hint);
    }
    // Oriented box whose bottom face never takes snow.
    void Box(V3 c, V3 ax, V3 ay, V3 az, V3 half)
    {
        const uint32_t f0 = b_.flags;
        b_.OBox(c, ax, ay, az, half, F_NY);
        b_.flags = f0 | VF_NO_SNOW;
        b_.OBox(c, ax, ay, az, half, 63u & ~static_cast<uint32_t>(F_NY));
        b_.flags = f0;
        tris_ += 12;
    }
    void AxisBox(V3 mn, V3 mx) { Box((mn + mx) * 0.5f, {1, 0, 0}, kUp, {0, 0, 1}, (mx - mn) * 0.5f); }
    // Colour override on every vertex emitted since v0.
    void Paint(size_t v0, RGB c, float rough)
    {
        for (size_t i = v0; i < scene_.mesh.vertices.size(); ++i)
        {
            Vertex& v = scene_.mesh.vertices[i];
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.windowRect = {c.r, c.g, c.b, rough};
        }
    }
    // Factory finish (shader_shared.h FINISH_*): rust exposure `rust` over the piece, rising to `low` at its lowest edge.
    void Finish(size_t v0, float finish, RGB c, float rough, float rust = 0.0f, float low = 0.0f, float age = 0.0f)
    {
        Paint(v0, c, rough);
        auto& vs = scene_.mesh.vertices;
        float yMin = 1e30f;
        for (size_t i = v0; i < vs.size(); ++i) yMin = std::min(yMin, vs[i].pos.y);
        for (size_t i = v0; i < vs.size(); ++i)
        {
            vs[i].panelSize = {0.0f, finish};
            vs[i].panelPos = {vs[i].pos.y < yMin + 0.002f ? low : rust, age};
        }
    }
    void SnowKind(size_t v0, float kind)
    {
        for (size_t i = v0; i < scene_.mesh.vertices.size(); ++i) scene_.mesh.vertices[i].extra.y = kind;
    }
    size_t V0() const { return scene_.mesh.vertices.size(); }

    // ------------------------------------------------------------------ height patches
    // Top surface over `rect` (optionally clipped to the disc clipC/clipR), heights from top(x, z), on a grid of
    // `cell`, plus side walls down to top - depth on the flagged rect sides.
    template <class Fn>
    void HeightPatch(const Area& rect, bool clip, V3 clipC, float clipR, float cell, uint32_t walls, float depth, Fn top)
    {
        const int nx = std::max(1, static_cast<int>(std::ceil((rect.x1 - rect.x0) / cell)));
        const int nz = std::max(1, static_cast<int>(std::ceil((rect.z1 - rect.z0) / cell)));
        auto inside = [&](float x, float z) {
            return !clip || (x - clipC.x) * (x - clipC.x) + (z - clipC.z) * (z - clipC.z) <= clipR * clipR;
        };
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i)
            {
                const float x0 = rect.x0 + (rect.x1 - rect.x0) * static_cast<float>(i) / static_cast<float>(nx);
                const float x1 = rect.x0 + (rect.x1 - rect.x0) * static_cast<float>(i + 1) / static_cast<float>(nx);
                const float z0 = rect.z0 + (rect.z1 - rect.z0) * static_cast<float>(j) / static_cast<float>(nz);
                const float z1 = rect.z0 + (rect.z1 - rect.z0) * static_cast<float>(j + 1) / static_cast<float>(nz);
                std::vector<V3> poly{{x0, 0, z0}, {x1, 0, z0}, {x1, 0, z1}, {x0, 0, z1}};
                if (clip)
                {
                    const bool all = inside(x0, z0) && inside(x1, z0) && inside(x1, z1) && inside(x0, z1);
                    if (!all) poly = ClipDisc(poly, clipC, clipR);
                    if (poly.size() < 3) continue;
                }
                for (V3& p : poly) p.y = top(p.x, p.z);
                for (size_t k = 1; k + 1 < poly.size(); ++k)
                {
                    FlatTri(poly[0], poly[k], poly[k + 1], kUp);
                    ++sidewalkTris_;
                }
            }
        // Side walls.
        auto wall = [&](V3 a, V3 c, V3 out) {
            const float len = Length(c - a);
            const int n = std::max(1, static_cast<int>(std::ceil(len / cell)));
            for (int k = 0; k < n; ++k)
            {
                V3 p = Lerp(a, c, static_cast<float>(k) / static_cast<float>(n)), q = Lerp(a, c, static_cast<float>(k + 1) / static_cast<float>(n));
                if (!inside(p.x, p.z) || !inside(q.x, q.z)) continue;
                const float tp = top(p.x, p.z), tq = top(q.x, q.z);
                FlatQuad({p.x, tp, p.z}, {q.x, tq, q.z}, {q.x, tq - depth, q.z}, {p.x, tp - depth, p.z}, out);
            }
        };
        if (walls & 1) wall({rect.x0, 0, rect.z0}, {rect.x0, 0, rect.z1}, {-1, 0, 0});
        if (walls & 2) wall({rect.x1, 0, rect.z0}, {rect.x1, 0, rect.z1}, {1, 0, 0});
        if (walls & 4) wall({rect.x0, 0, rect.z0}, {rect.x1, 0, rect.z0}, {0, 0, -1});
        if (walls & 8) wall({rect.x0, 0, rect.z1}, {rect.x1, 0, rect.z1}, {0, 0, 1});
    }

    // Sutherland-Hodgman clip of a convex polygon (xz) against a disc approximated by a 72-gon.
    static std::vector<V3> ClipDisc(std::vector<V3> poly, V3 c, float r)
    {
        const int n = 72;
        for (int k = 0; k < n && poly.size() >= 3; ++k)
        {
            const float a0 = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(n);
            const float a1 = 2.0f * kPi * static_cast<float>(k + 1) / static_cast<float>(n);
            const V3 e0{c.x + r * std::cos(a0), 0, c.z + r * std::sin(a0)}, e1{c.x + r * std::cos(a1), 0, c.z + r * std::sin(a1)};
            const V3 d = e1 - e0;
            auto side = [&](V3 p) { return d.x * (p.z - e0.z) - d.z * (p.x - e0.x); };   // > 0 inside (ccw)
            std::vector<V3> out;
            for (size_t i = 0; i < poly.size(); ++i)
            {
                const V3 a = poly[i], bq = poly[(i + 1) % poly.size()];
                const float sa = side(a), sb = side(bq);
                if (sa >= 0) out.push_back(a);
                if ((sa >= 0) != (sb >= 0))
                {
                    const float t = sa / (sa - sb);
                    out.push_back(Lerp(a, bq, t));
                }
            }
            poly.swap(out);
        }
        return poly;
    }

    // ------------------------------------------------------------------ sidewalks
    void Sidewalks()
    {
        b_.material = MAT_ASPHALT;
        for (const StreetPlan::Sidewalk& s : P_.sidewalks)
        {
            b_.seed = rng_.Uniform();
            const float cell = (s.rect.x1 - s.rect.x0) > 40.0f || (s.rect.z1 - s.rect.z0) > 40.0f ? 1.0f : 0.5f;
            HeightPatch(s.rect, s.clip, s.clipC, s.clipR, cell, s.walls, kSlabBottom,
                        [&](float x, float z) { return P_.SidewalkY(x, z); });
        }
    }

    // ------------------------------------------------------------------ curbs
    void Stone(V3 p0, V3 p1, V3 lawn, int type, bool allowDamage)
    {
        const float w = type == 0 ? kRoadCurbW : kGardenCurbW, H = type == 0 ? kRoadCurbH : kGardenCurbH;
        // A garden curb stands 3 mm proud of the plan line: the verge's soil face lies exactly on it, and the two flickered.
        const V3 off = lawn * (0.5f * w - (type == 0 ? 0.0f : 0.003f));
        V3 a = p0 + off, c = p1 + off;
        a.y = P_.CurbTopY(a.x, a.z, type);
        c.y = P_.CurbTopY(c.x, c.z, type);
        const bool isDropped = type == 0 && P_.Drop(0.5f * (a.x + c.x), 0.5f * (a.z + c.z)) > 0.02f;
        V3 ax = c - a;
        const float len = Length(ax);
        if (len < 0.05f) return;
        ax = ax * (1.0f / len);
        V3 az = Normalize(lawn - ax * Dot(lawn, ax));
        V3 ay = Normalize(Cross(az, ax));
        if (ay.y < 0) { ay = -ay; az = -az; }
        V3 ctr = (a + c) * 0.5f - ay * (0.5f * H);
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        ++stones_;
        if (isDropped) ++dropped_;
        if (allowDamage && !isDropped && rng_.Chance(type == 0 ? 0.05f : 0.08f))
        {
            // Settled: sunk a few cm and tipped back toward the lawn by frost heave.
            const float tip = rng_.Range(0.05f, 0.14f);
            ay = Rotate(ay, ax, -tip);
            az = Rotate(az, ax, -tip);
            ctr = ctr - kUp * rng_.Range(0.015f, 0.04f);
            ++settled_;
        }
        const size_t v0 = V0();
        Box(ctr, ax, ay, az, {0.5f * len - 0.004f, 0.5f * H, 0.5f * w});
        for (size_t i = v0; i < V0(); ++i)
            if (scene_.mesh.vertices[i].normal.y > 0.7f) scene_.mesh.vertices[i].panelSize = {kKerbTop, 0.0f};
    }

    // A garden curb stops where a cast path crosses it (the path slab meets the sidewalk instead).
    bool GardenGap(V3 p) const
    {
        for (const StreetPlan::Slab& sl : P_.slabs)
            if (p.x > sl.rect.x0 - 0.05f && p.x < sl.rect.x1 + 0.05f && p.z > sl.rect.z0 - 0.3f && p.z < sl.rect.z1 + 0.3f) return true;
        return false;
    }

    void Curbs()
    {
        constexpr float kProbe = 0.05f;   // gap search step along a garden curb
        for (const StreetPlan::Curb& cb : P_.curbs)
            for (size_t i = 1; i < cb.pts.size(); ++i)
            {
                const V3 a = cb.pts[i - 1], c = cb.pts[i];
                const V3 d = c - a;
                const float len = Length(d);
                if (len < 1e-3f) continue;
                const V3 dir = d * (1.0f / len);
                const V3 lawn{-dir.z, 0, dir.x};
                // Runs of the segment that get stones (garden curbs skip the path crossings).
                std::vector<std::pair<float, float>> runs;
                if (cb.type == 1)
                {
                    float r0 = -1.0f;
                    for (float s = 0; s <= len + 1e-4f; s += kProbe)
                    {
                        const bool gap = GardenGap(a + dir * s + lawn * 0.04f);
                        if (!gap && r0 < 0) r0 = s;
                        if (gap && r0 >= 0)
                        {
                            runs.push_back({r0, s - kProbe});
                            r0 = -1.0f;
                        }
                    }
                    if (r0 >= 0) runs.push_back({r0, len});
                }
                else
                    runs.push_back({0.0f, len});
                for (const auto& [s0, s1] : runs)
                {
                    const float rl = s1 - s0;
                    if (rl < 0.1f) continue;
                    const int n = std::max(1, static_cast<int>(std::round(rl / kStoneLen)));
                    for (int k = 0; k < n; ++k)
                        Stone(a + dir * (s0 + rl * static_cast<float>(k) / static_cast<float>(n)),
                              a + dir * (s0 + rl * static_cast<float>(k + 1) / static_cast<float>(n)), lawn, cb.type, true);
                }
            }
    }

    // ------------------------------------------------------------------ the hero porch
    void Porch()
    {
        const StreetPlan::Porch& p = P_.porch;
        if (!p.valid) return;
        const V3 out = p.out, al = p.along;
        auto W = [&](float u, float y, float o) { return V3{p.door.x + al.x * u + out.x * o, y, p.door.z - 0.05f + out.z * o}; };
        const float hw = 0.5f * p.width;
        // Landing and steps: the block generator's precast steps (geometry/block_roof.cpp), worn from the same Footfall
        // field as every other porch: dished treads, chipped or angle-edged nosings. No cheek walls here: the pram
        // rails and the canopy posts stand beside the flight.
        b_.flags = 0;
        const float landOut = p.towerFront + p.landingDepth;
        {
            PorchSteps ps;
            ps.base = W(0.0f, p.pathTop, p.towerFront);
            ps.right = al;
            ps.out = out;
            ps.halfWidth = hw;
            ps.rise = p.riser;
            ps.going = p.tread;
            ps.landing = p.landingDepth;
            ps.risers = p.risers;
            ps.sink = 0.05f + p.pathTop;   // down to 5 cm below local ground, as the cast blocks were
            ps.cheek = 0.0f;
            ps.seed = rng_.Uniform();
            BuildPorchSteps(b_, ps);
        }

        // Canopy: cast slab against the tower, roofing felt, steel drip edge, two steel posts, icicles.
        const float cu = p.canopyUnder, ct = p.canopyThick, cHalf = 0.5f * p.canopyWidth;
        // Steel drip edge around the open sides: sheet thickness, how far it hangs below the soffit, rise over the slab.
        constexpr float kDripT = 0.02f, kDripDrop = 0.05f, kDripRise = 0.03f;
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        AxisBoxW(W(-cHalf, cu, p.towerFront), W(cHalf, cu + ct, p.canopyOut));
        b_.material = MAT_ROOF;
        AxisBoxW(W(-cHalf + 0.02f, cu + ct, p.towerFront), W(cHalf - 0.02f, cu + ct + 0.012f, p.canopyOut - 0.02f));
        {   // the snow lying on it, inside the drip edge
            SnowLedge cap;
            cap.back = W(-cHalf + 0.02f, cu + ct + 0.012f, p.towerFront);
            cap.right = Normalize(W(1, 0, 0) - W(0, 0, 0));
            cap.out = Normalize(W(0, 0, 1) - W(0, 0, 0));
            cap.width = 2.0f * cHalf - 0.04f;
            cap.depth = p.canopyOut - 0.02f - p.towerFront;
            cap.settled = LedgeSnowDepth(-(cap.out.x * SCENE_WIND_TO_X + cap.out.z * SCENE_WIND_TO_Z), 0.0f, 0.0f, 0.0f,
                                         cfg_.Num("weather", "snow", 0.0f));
            cap.seed = 0.37f;
            cap.wander = 0.05f;
            BuildLedgeCap(b_, cap);
        }
        {
            const size_t v0 = V0();
            b_.material = MAT_PAINTED_METAL;
            AxisBoxW(W(-cHalf - kDripT, cu - kDripDrop, p.canopyOut), W(cHalf + kDripT, cu + ct + kDripRise, p.canopyOut + kDripT));
            AxisBoxW(W(-cHalf - kDripT, cu - kDripDrop, p.towerFront), W(-cHalf, cu + ct + kDripRise, p.canopyOut));
            AxisBoxW(W(cHalf, cu - kDripDrop, p.towerFront), W(cHalf + kDripT, cu + ct + kDripRise, p.canopyOut));
            Paint(v0, kPaintBlue, 0.5f);
        }
        {
            const size_t v0 = V0();
            b_.material = MAT_PAINTED_METAL;
            // The posts stand on their own footings just outside the steps, under the canopy's side edges, so the
            // pram rails on the steps keep >= 50 mm clear of them (street.md S14).
            const float postOut = landOut - 0.08f;
            const float pu = std::min(cHalf - 0.07f, hw + 0.08f);
            for (float s : {-1.0f, 1.0f})
            {
                const V3 foot = W(s * pu, 0, postOut);
                const float g = groundY_(foot.x, foot.z);
                const V3 base{foot.x, g - 0.02f, foot.z};
                b_.Pole(base, base + V3{0, cu - base.y, 0}, 0.045f, 0.045f, 10, false, false);
                AxisBoxW(W(s * pu - 0.08f, g - 0.03f, postOut - 0.08f), W(s * pu + 0.08f, g + 0.02f, postOut + 0.08f));   // footing cap
                AxisBoxW(W(s * pu - 0.07f, cu - 0.012f, postOut - 0.07f), W(s * pu + 0.07f, cu, postOut + 0.07f));
                tris_ += 40;
            }
            Paint(v0, kPaintGreen, 0.55f);
        }
        {
            // Icicles along the drip edge (melt water from the felt refreezing at dusk).
            const size_t v0 = V0();
            b_.material = MAT_SNOW;
            b_.flags = VF_NO_SNOW;
            const int n = cfg_.Int("street", "icicles", 9);
            for (int i = 0; i < n; ++i)
            {
                const float u = -cHalf + 0.15f + (p.canopyWidth - 0.3f) * (static_cast<float>(i) + rng_.Range(0.2f, 0.8f)) / static_cast<float>(n);
                // Over the walking line they are knocked off as they grow (stubs only).
                const float len = std::fabs(u) < hw * 0.6f ? rng_.Range(0.02f, 0.05f) : rng_.Range(0.06f, 0.32f);
                const V3 top = W(u, cu - 0.05f, p.canopyOut + 0.01f);
                b_.Tube({top, top - V3{0, 0.6f * len, 0}, top - V3{0, len, 0}}, {0.016f, 0.009f, 0.0015f}, 6, false, true);
                tris_ += 30;
            }
            SnowKind(v0, kSnowIce);
            b_.flags = 0;
        }
        // Wall lamp on the tower face beside the door, clear of the door swing and the walking line: a steel
        // bracket plate and a glass box (emissive). Its PointLight hangs just in front of it.
        {
            const float lu = cfg_.Num("street", "porch_lamp_u", -0.98f), ly = cfg_.Num("street", "porch_lamp_y", 2.3f);
            const size_t v0 = V0();
            b_.material = MAT_PAINTED_METAL;
            AxisBoxW(W(lu - 0.1f, ly - 0.12f, p.towerFront), W(lu + 0.1f, ly + 0.12f, p.towerFront + 0.04f));
            Finish(v0, FINISH_COATED_STEEL, kPaintGrey, 0.6f, 0.15f, 0.65f, 0.8f);
            b_.material = MAT_LAMP;
            AxisBoxW(W(lu - 0.07f, ly - 0.09f, p.towerFront + 0.04f), W(lu + 0.07f, ly + 0.09f, p.towerFront + 0.15f));
            PointLight L{};
            const V3 lp = W(lu * 0.6f, ly - 0.1f, p.towerFront + 0.45f);
            L.pos = {lp.x, lp.y, lp.z};
            L.range = cfg_.Num("street", "porch_light_range", 7.0f);
            L.color = {1.0f, 0.62f, 0.30f};
            L.intensity = cfg_.Num("block.main", "entrance_light_intensity", 2.5f);
            L.routing = LightRouting(LIGHT_CHANNEL_STAIRWELL, -1, false);
            L.indoor = 0.0f;
            // The canopy hides it from everything above the soffit (slab_shade.h). The outline a ray must clear is
            // the drip edge's outer lower edge, open at the front and both sides; the lamp sits off-centre, so the
            // fitted cone tilts toward the near side.
            const float de = cHalf + kDripT, dOut = p.canopyOut + kDripT, dLow = cu - kDripDrop;
            const V3 outline[4] = {W(-de, dLow, p.towerFront), W(-de, dLow, dOut), W(de, dLow, dOut), W(de, dLow, p.towerFront)};
            ShadeUnderSlab(L, outline, cu + ct + kDripRise - dLow, cu);
            scene_.lights.push_back(L);
        }
        // Intercom on the tower face right of the door (added with the steel door in the 2000s), its cable.
        {
            const size_t v0 = V0();
            b_.material = MAT_PAINTED_METAL;
            AxisBoxW(W(0.86f, 1.32f, p.towerFront), W(1.0f, 1.58f, p.towerFront + 0.045f));
            Finish(v0, FINISH_COATED_STEEL, kPaintGrey, 0.4f, 0.05f, 0.30f, 0.6f);
            const size_t vc = V0();
            AxisBoxW(W(0.925f, 1.58f, p.towerFront), W(0.94f, cu - 0.01f, p.towerFront + 0.018f));
            Finish(vc, FINISH_PLASTIC, {0.42f, 0.42f, 0.40f}, 0.5f);   // PVC cable trunking
            const size_t v1 = V0();
            // Call panel: twelve steel keys in 4 rows, a dark display above them and the speaker's slots on top.
            const float f = p.towerFront + 0.045f;
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 3; ++col)
                {
                    const float ku = 0.905f + 0.025f * static_cast<float>(col), kv = 1.345f + 0.026f * static_cast<float>(row);
                    AxisBoxW(W(ku - 0.0085f, kv - 0.0085f, f), W(ku + 0.0085f, kv + 0.0085f, f + 0.004f));
                }
            Finish(v1, FINISH_COATED_STEEL, {0.40f, 0.40f, 0.38f}, 0.35f, 0.0f, 0.0f, 0.3f);
            const size_t v2 = V0();
            AxisBoxW(W(0.892f, 1.462f, f), W(0.968f, 1.492f, f + 0.002f));
            for (int k = 0; k < 4; ++k)
                AxisBoxW(W(0.905f, 1.515f + 0.012f * static_cast<float>(k), f), W(0.955f, 1.519f + 0.012f * static_cast<float>(k), f + 0.001f));
            Finish(v2, FINISH_PLASTIC, {0.02f, 0.02f, 0.02f}, 0.2f);
        }
        // Pram rails: two rusty steel channels laid on the steps (a later addition).
        {
            b_.material = MAT_RUST_METAL;
            b_.seed = rng_.Uniform();
            // Retrofit pram rails (street.md S13/S14): two steel channels about 200 mm wide, laid flanges up as
            // wheel troughs, 300 mm apart (700 mm overall), tied by 40 x 5 mm strips. Outside the walking line,
            // resting on the step nosings: from the path one tread in front of the lowest riser to the landing edge.
            const float ru = cfg_.Num("street", "pram_rail_u", 0.68f);
            const float cw = 0.10f, gap = cfg_.Num("street", "pram_rail_gap", 0.30f), web = 0.003f, fl = 0.035f;
            const V3 lo = W(ru, p.pathTop + web, p.footOut + p.tread), hi = W(ru, p.sill + web, landOut);
            const V3 ax = Normalize(hi - lo), az = al;
            V3 ay = Normalize(Cross(az, ax));
            if (ay.y < 0) ay = -ay;
            const float hl = 0.5f * Length(hi - lo);
            for (float s : {0.0f, 2.0f * cw + gap})
            {
                const V3 m = (lo + hi) * 0.5f + al * s;
                Box(m, ax, ay, az, {hl, web, cw});                                          // web
                for (float e : {-1.0f, 1.0f})                                              // flanges
                    Box(m + az * (e * (cw - 0.003f)) + ay * (0.5f * fl), ax, ay, az, {hl, 0.5f * fl, 0.003f});
            }
            for (float t : {-0.75f, 0.75f})                                                // tie strips
                Box((lo + hi) * 0.5f + ax * (t * hl) + al * (cw + 0.5f * gap) - ay * 0.0005f, ax, ay, az,
                    {0.02f, 0.0025f, 0.5f * gap + 0.02f});
        }
        Bench(W(-2.75f, 0, 2.35f), al, out);
        Urn(W(1.75f, 0, 2.55f));
    }

    void AxisBoxW(V3 a, V3 c) { AxisBox(Min(a, c), Max(a, c)); }
    static Area RectW(V3 a, V3 c) { return {std::min(a.x, c.x), std::min(a.z, c.z), std::max(a.x, c.x), std::max(a.z, c.z)}; }

    // Entrance bench: two cast concrete legs, three seat slats and two back slats of painted wood.
    void Bench(V3 c, V3 along, V3 out)
    {
        const float g = groundY_(c.x, c.z);
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        for (float s : {-0.72f, 0.72f})
        {
            const V3 lc = c + along * s;
            Box({lc.x, g + 0.19f, lc.z}, along, kUp, out, {0.06f, 0.24f, 0.24f});
        }
        b_.material = MAT_FRAME;
        b_.seed = 0.3f;   // ShadeFrame: brown paint
        for (int k = 0; k < 3; ++k)
        {
            const V3 sc = c + out * (0.13f - 0.12f * static_cast<float>(k));
            Box({sc.x, g + 0.445f, sc.z}, along, kUp, out, {0.95f, 0.018f, 0.045f});
        }
        const V3 back = c - out * 0.27f;
        b_.material = MAT_CONCRETE;
        for (float s : {-0.72f, 0.72f})
        {
            const V3 bc = back + along * s;
            const V3 ay = Normalize(kUp - out * 0.18f);
            Box({bc.x, g + 0.68f, bc.z}, along, ay, Normalize(Cross(along, ay)) * -1.0f, {0.04f, 0.26f, 0.03f});
        }
        b_.material = MAT_FRAME;
        for (int k = 0; k < 2; ++k)
        {
            const V3 ay = Normalize(kUp - out * 0.18f);
            const V3 sc = back + out * 0.035f + ay * (0.6f + 0.14f * static_cast<float>(k));
            Box({sc.x, g + sc.y, sc.z}, along, ay, Normalize(Cross(along, ay)) * -1.0f, {0.95f, 0.045f, 0.016f});
        }
    }

    // One smooth band of a round casting: `profile` is (radius, height) from bottom to top on the outside and on down the
    // inside, `shape` moves each point (dents, chips). Normals come from the moved surface, so a chip catches the light.
    template <class Shape>
    void Turned(V3 c, const std::vector<std::pair<float, float>>& profile, int n, const Shape& shape)
    {
        const size_t rows = profile.size(), cols = static_cast<size_t>(n) + 1;
        std::vector<V3> pos(rows * cols);
        std::vector<float> along(rows, 0.0f);
        float rMean = 0.0f;
        for (size_t k = 0; k < rows; ++k)
        {
            rMean += profile[k].first / static_cast<float>(rows);
            if (k) along[k] = along[k - 1] + std::hypot(profile[k].first - profile[k - 1].first, profile[k].second - profile[k - 1].second);
            for (size_t i = 0; i < cols; ++i)
            {
                const float a = 2.0f * kPi * static_cast<float>(i % static_cast<size_t>(n)) / static_cast<float>(n);
                pos[k * cols + i] = c + shape(V3{std::cos(a) * profile[k].first, profile[k].second, std::sin(a) * profile[k].first}, a);
            }
        }
        std::vector<uint32_t> id(rows * cols);
        std::vector<V3> nrm(rows * cols);
        for (size_t k = 0; k < rows; ++k)
            for (size_t i = 0; i < cols; ++i)
            {
                const size_t w = i % static_cast<size_t>(n), next = (w + 1) % static_cast<size_t>(n), prev = (w + static_cast<size_t>(n) - 1) % static_cast<size_t>(n);
                const V3 round = pos[k * cols + next] - pos[k * cols + prev];
                const V3 up = pos[std::min(k + 1, rows - 1) * cols + w] - pos[(k ? k - 1 : 0) * cols + w];
                const V3 N = Normalize(Cross(up, round)), T = Normalize(N * Dot(round, N) - round);
                nrm[k * cols + i] = N;
                id[k * cols + i] = b_.EmitUV(pos[k * cols + i], N, T, Cross(N, T),
                                             -2.0f * kPi * rMean * static_cast<float>(i) / static_cast<float>(n), along[k]);
            }
        for (size_t k = 0; k + 1 < rows; ++k)
            for (size_t i = 0; i + 1 < cols; ++i)
            {
                const size_t a = k * cols + i, d = a + cols;
                b_.Tri(id[a], id[a + 1], id[d + 1], pos[a], pos[a + 1], pos[d + 1], nrm[a] + nrm[d + 1]);
                b_.Tri(id[a], id[d + 1], id[d], pos[a], pos[d + 1], pos[d], nrm[a] + nrm[d + 1]);
            }
    }

    // Cast concrete litter urn, 0.52 m across and 0.59 m above the ground (catalogue urns: 0.4 x 0.4 x 0.6 m): a stepped foot,
    // a tapered body, a thick rounded lip knocked about by the caretaker's cart, and rubbish inside.
    void Urn(V3 c)
    {
        const float g = groundY_(c.x, c.z) - 0.03f;
        const V3 base{c.x, g, c.z};
        const uint64_t key = static_cast<uint64_t>(rng_.Uniform() * 16777216.0f);
        b_.material = MAT_CONCRETE;
        b_.seed = Hash01(key, 1);
        struct Chip { float a, y, r, d; };
        std::vector<Chip> chips;
        for (uint64_t k = 0; k < 7; ++k)   // five from the lip, two from the foot
        {
            // At most 0.28 of its reach deep: a steeper chip folds the lip over itself (geomtest winding).
            const float reach = 0.026f + 0.034f * Hash01(key, 20 + k);
            chips.push_back({2.0f * kPi * Hash01(key, 10 + k), k < 5 ? 0.605f : 0.05f, reach, reach * (0.16f + 0.12f * Hash01(key, 30 + k))});
        }
        auto cast = [&](V3 q, float a) {
            const float r = std::hypot(q.x, q.z);
            float out = 0.0015f * std::sin(3.0f * a + 1.0f + 6.0f * q.y) + 0.001f * std::sin(7.0f * a - 11.0f * q.y);
            float down = 0.0f;
            for (const Chip& h : chips)
            {
                const float da = std::remainder(a - h.a, 2.0f * kPi) * r, dy = q.y - h.y;
                const float t = std::max(0.0f, 1.0f - (da * da + dy * dy) / (h.r * h.r));
                const float depth = h.d * std::min(1.0f, 1.4f * t) * (h.y > 0.5f ? Clamp((r - 0.205f) / 0.045f, 0.0f, 1.0f) : 1.0f);   // the lip's inside is out of the cart's way
                out -= depth;
                if (h.y > 0.5f) down += 0.7f * depth * Clamp((q.y - 0.56f) / 0.05f, 0.0f, 1.0f);
            }
            const float m = (r + out) / std::max(r, 1e-4f);
            return V3{q.x * m, q.y - down, q.z * m};
        };
        constexpr int n = 56;
        Turned(base, {{0.215f, 0.0f}, {0.215f, 0.055f}, {0.211f, 0.066f}, {0.2f, 0.07f}}, n, cast);   // foot
        Turned(base, {{0.2f, 0.07f}, {0.196f, 0.078f}, {0.197f, 0.09f}, {0.206f, 0.2f}, {0.216f, 0.32f}, {0.226f, 0.44f}, {0.232f, 0.515f},
                      {0.238f, 0.527f}, {0.25f, 0.534f}, {0.257f, 0.542f}, {0.26f, 0.555f}, {0.26f, 0.59f}, {0.258f, 0.602f}, {0.252f, 0.613f},
                      {0.242f, 0.619f}, {0.23f, 0.62f}, {0.218f, 0.618f}, {0.209f, 0.611f}, {0.205f, 0.6f}, {0.2f, 0.5f}, {0.192f, 0.38f}}, n, cast);
        // The refuse: a tied-off bag's bulge, packets and paper pressed down round it.
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_REFUSE, 0.77f);
        std::vector<std::pair<float, float>> heap;
        for (int k = 0; k <= 9; ++k) heap.push_back({0.199f * (1.0f - static_cast<float>(k) / 9.0f) + 0.0008f, 0.44f});
        Turned(base, heap, 40, [&](V3 q, float) {
            const float r = std::hypot(q.x, q.z) / 0.2f;
            float y = 0.055f * (1.0f - r * r) + 0.018f * std::sin(23.0f * q.x + 5.0f) * std::cos(19.0f * q.z - 2.0f) +
                      0.012f * std::sin(51.0f * q.x + 37.0f * q.z);
            const V3 bag{0.06f, 0.0f, -0.04f};
            const float d = std::hypot(q.x - bag.x, q.z - bag.z) / 0.1f;
            y = std::max(y, 0.085f * std::sqrt(std::max(0.0f, 1.0f - d * d)) * (1.0f + 0.1f * std::sin(9.0f * std::atan2(q.z - bag.z, q.x - bag.x))));
            return V3{q.x, q.y + y, q.z};
        });
        // A bottle and a carton stuck in it.
        b_.material = MAT_PAINTED_METAL;
        const size_t v0 = V0();
        const V3 neck = base + V3{-0.09f, 0.46f, 0.05f}, lean = Normalize(V3{-0.35f, 1.0f, 0.2f});
        b_.Pole(neck, neck + lean * 0.13f, 0.034f, 0.034f, 16, false, false);
        b_.Pole(neck + lean * 0.13f, neck + lean * 0.17f, 0.034f, 0.014f, 16, false, false);
        b_.Pole(neck + lean * 0.17f, neck + lean * 0.22f, 0.014f, 0.014f, 12, false, true);
        Finish(v0, FINISH_PLASTIC, {0.035f, 0.07f, 0.03f}, 0.18f);
        const size_t v1 = V0();
        const V3 ay = Normalize(V3{0.5f, 0.8f, 0.45f}), ax = Normalize(Cross(ay, V3{0.2f, 0.1f, 1.0f})), az = Cross(ax, ay);
        Box(base + V3{0.02f, 0.53f, 0.11f}, ax, ay, az, {0.035f, 0.07f, 0.022f});
        Finish(v1, FINISH_PLASTIC, {0.42f, 0.4f, 0.36f}, 0.75f);
    }

    // ------------------------------------------------------------------ cast slabs on the lawn
    // The porch path, the other entrances' paths and the refuse container pad (StreetPlan::slabs).
    void Slabs()
    {
        b_.material = MAT_CONCRETE;
        for (const StreetPlan::Slab& sl : P_.slabs)
        {
            b_.seed = rng_.Uniform();
            HeightPatch(sl.rect, false, {}, 0, 0.5f, 15, kSlabBottom, [&](float, float z) { return P_.SlabTop(sl, z); });
        }
    }

    // ------------------------------------------------------------------ storm inlets
    void Inlets()
    {
        for (const StreetPlan::Inlet& in : P_.inlets)
        {
            const V3 ax = Normalize(in.alongCurb), az{-ax.z, 0, ax.x};
            const float y = P_.DriveY(in.c.x, in.c.z);
            const float hx = 0.45f, hz = 0.28f, rim = 0.05f, top = y + 0.022f;
            b_.material = MAT_RUST_METAL;
            b_.seed = rng_.Uniform();
            const V3 c{in.c.x, top - 0.05f, in.c.z};
            Box(c + az * (hz - 0.5f * rim), ax, kUp, az, {hx, 0.05f, 0.5f * rim});
            Box(c - az * (hz - 0.5f * rim), ax, kUp, az, {hx, 0.05f, 0.5f * rim});
            Box(c + ax * (hx - 0.5f * rim), ax, kUp, az, {0.5f * rim, 0.05f, hz - rim});
            Box(c - ax * (hx - 0.5f * rim), ax, kUp, az, {0.5f * rim, 0.05f, hz - rim});
            const int bars = 8;
            for (int k = 0; k < bars; ++k)
            {
                const float u = -hx + rim + 2.0f * (hx - rim) * (static_cast<float>(k) + 0.5f) / static_cast<float>(bars);
                Box(c + ax * u - V3{0, 0.004f, 0}, ax, kUp, az, {0.014f, 0.046f, hz - rim});
            }
            // The dark shaft under the bars.
            const size_t v0 = V0();
            b_.material = MAT_ASPHALT;
            const V3 d0 = c + V3{0, 0.03f, 0};
            FlatQuad(d0 - ax * (hx - rim) - az * (hz - rim), d0 + ax * (hx - rim) - az * (hz - rim), d0 + ax * (hx - rim) + az * (hz - rim),
                     d0 - ax * (hx - rim) + az * (hz - rim), kUp);
            Paint(v0, {0.015f, 0.015f, 0.016f}, 0.9f);
        }
    }

    // ------------------------------------------------------------------ street lamps
    void Lamps()
    {
        const float H = cfg_.Num("street", "lamp_height", 9.0f);
        const float reach = cfg_.Num("street", "lamp_reach", 1.7f);
        const float3 col = cfg_.Vec3("street", "lamp_color", {0.70f, 0.86f, 0.92f});   // mercury DRL
        for (const StreetPlan::Lamp& l : P_.lamps)
        {
            const float g = groundY_(l.base.x, l.base.z) - 0.1f;
            const V3 base{l.base.x, g, l.base.z};
            // Tapered vibrated-concrete pole (octagonal), a steel band and junction box at 1.8 m.
            b_.material = MAT_CONCRETE;
            b_.seed = rng_.Uniform();
            b_.Tube({base, base + V3{0, H * 0.5f, 0}, base + V3{0, H, 0}}, {0.14f, 0.115f, 0.085f}, 8, false, true);
            tris_ += 40;
            b_.material = MAT_RUST_METAL;
            b_.Tube({base + V3{0, 1.7f, 0}, base + V3{0, 1.76f, 0}}, {0.15f, 0.15f}, 8, false, false);
            AxisBox(base + V3{-0.08f, 1.8f, -0.06f} - l.armDir * 0.18f, base + V3{0.08f, 2.15f, 0.06f} - l.armDir * 0.12f);
            // Bracket arm: rises and reaches out over the carriageway.
            const V3 a0 = base + V3{0, H - 0.5f, 0}, a1 = base + V3{0, H + 0.1f, 0} + l.armDir * (0.5f * reach),
                     a2 = base + V3{0, H + 0.3f, 0} + l.armDir * reach;
            b_.Tube({a0 + l.armDir * 0.08f, a1, a2}, {0.03f, 0.03f, 0.028f}, 6, false, true);
            tris_ += 30;
            // Cobra head, tilted 5 degrees up toward the street.
            const size_t v0 = V0();
            b_.material = MAT_PAINTED_METAL;
            const V3 hx = Normalize(Rotate(l.armDir, Normalize(Cross(l.armDir, kUp)), 0.09f));
            const V3 hz = Normalize(Cross(l.armDir, kUp));
            const V3 hy = Normalize(Cross(hz, hx)) * -1.0f;
            const V3 hc = a2 + hx * 0.25f;
            Box(hc, hx, hy.y < 0 ? -hy : hy, hz, {0.32f, 0.06f, 0.14f});
            Paint(v0, kPaintGrey, 0.5f);
            const V3 up = hy.y < 0 ? -hy : hy;
            b_.material = l.lit ? MAT_LAMP : MAT_RUST_METAL;
            b_.flags = VF_NO_SNOW;
            Box(hc + hx * 0.06f - up * 0.07f, hx, up, hz, {0.2f, 0.012f, 0.1f});
            b_.flags = 0;
            if (l.lit)
            {
                PointLight L{};
                // The lens (0.4 x 0.2 m, equal-area radius 0.16 m) is the emitter; see src/shared/light_desc.h.
                const V3 lp = hc + hx * 0.06f - up * 0.16f;
                L.pos = {lp.x, lp.y, lp.z};
                L.range = cfg_.Num("street", "lamp_range", 24.0f);
                L.color = {col.x, col.y, col.z};
                L.intensity = cfg_.Num("street", "lamp_intensity", 45.0f);
                L.radius = 0.16f;
                L.axis = {-up.x, -up.y, -up.z};
                L.coneCos = 0.34f;
                L.coneSoft = 0.15f;
                L.outside = 0.05f;
                L.routing = LightRouting(LIGHT_CHANNEL_STREET, -1, true);
                L.indoor = 0.0f;
                scene_.lights.push_back(L);
                ++litLamps_;
            }
        }
    }

    // ------------------------------------------------------------------ asphalt repairs
    void Patches()
    {
        for (const StreetPlan::Patch& pt : P_.patches)
        {
            const size_t v0 = V0();
            b_.material = MAT_ASPHALT;
            b_.seed = rng_.Uniform();
            HeightPatch({pt.c.x - pt.hx, pt.c.z - pt.hz, pt.c.x + pt.hx, pt.c.z + pt.hz}, false, {}, 0, 0.5f, 15, 0.04f,
                        [&](float x, float z) { return P_.DriveY(x, z) + 0.009f; });
            const float k = rng_.Range(0.58f, 0.68f);
            Paint(v0, {k, k, k * 1.02f}, 0.0f);
        }
    }

    // Muddy ruts where the informal lawn car is always left.
    void LawnBay()
    {
        for (const StreetPlan::Bay& bay : P_.bays)
        {
            if (!bay.lawn) continue;
            const size_t v0 = V0();
            b_.material = MAT_DIRT;
            b_.seed = 0.4f;
            const float a = (bay.yawDeg) * kPi / 180.0f;
            const V3 fwd{std::cos(a), 0, -std::sin(a)}, side{-fwd.z, 0, fwd.x};
            for (float s : {-0.68f, 0.68f})
                for (int k = 0; k < 8; ++k)
                {
                    const float u0 = -3.0f + 0.75f * static_cast<float>(k), u1 = u0 + 0.75f;
                    V3 p[4] = {bay.c + fwd * u0 + side * (s - 0.22f), bay.c + fwd * u1 + side * (s - 0.22f), bay.c + fwd * u1 + side * (s + 0.22f),
                               bay.c + fwd * u0 + side * (s + 0.22f)};
                    for (V3& q : p) q.y = groundY_(q.x, q.z) + 0.006f;
                    FlatQuad(p[0], p[1], p[2], p[3], kUp);
                }
            Paint(v0, {0.13f, 0.10f, 0.08f}, 0.35f);
        }
    }

    // ------------------------------------------------------------------ snow
    // Plough banks and corner piles (docs/agent-reports/street.md ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¾ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¾ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¾Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€šÃ‚Â¦ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬ÃƒÂ¢Ã¢â‚¬Å¾Ã‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã‚Â¦ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã¢â‚¬Â ÃƒÂ¢Ã¢â€šÂ¬Ã¢â€žÂ¢ÃƒÆ’Ã†â€™Ãƒâ€šÃ‚Â¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡Ãƒâ€šÃ‚Â¬ÃƒÆ’Ã¢â‚¬Â¦Ãƒâ€šÃ‚Â¡ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§11, the photos S-W1..S-W8). Each store is one smooth
    // heightfield in its own frame, s along the bank and t across it, shaped by how it was built and how it aged:
    //   - the cross-section: a rounded back where the cast snow landed and a straight plough-cut face on the
    //     carriageway side, meeting at a lip rounded over a few centimetres; the cut line wanders as the blade rode
    //     the curb, and the side facing the low sun is lower;
    //   - loads: the crest rises and falls with each load the plough or the shovels added (0.7-1.6 m apart);
    //   - slumps: stretches that settled in a thaw, lower and rounder, their face leaning back;
    //   - lip collapses: where the lip broke off, the face stands back at the top and the fallen snow lies as a fan
    //     at its foot;
    //   - ends: a plough tail tapers; an end cut through by a shovel (a path, a pocket) is steep.
    // Nothing smaller is modelled: grains, crust, clumps and dirt come from the snow scans in the shader
    // (shaders/snow.hlsli), which the street's MAT_SNOW kind 0 hands to. Grid lines are placed by a chord-error
    // bound (kSnowChord) on the function itself, so curvature alone sets the density; normals are the function's own
    // (central differences), so the shading shows no mesh. Per vertex: uv = (metres along + a per-store offset, arc
    // length across), seed = the store's (the shader's ScanUv crop), panelPos = (road spray 0..1, height above the
    // ground in metres). Rims sink 4 cm into the ground so no edge floats.
    static constexpr float kSnowChord = 0.009f;    // largest gap between the mesh and the function (m)
    static constexpr float kSnowChordAlong = 0.014f;   // the same along the bank, where the crest is a gentle line
    static constexpr float kSlabCell = 0.145f;      // grid step (m) that carries the broken slabs
    static constexpr float kSnowCellMax = 0.45f;   // longest grid step across (m); along 0.6 m
    static constexpr float kSnowCellMin = 0.01f;   // shortest grid step (m)
    struct Mound
    {
        V3 a, u, v;                      // origin, along, across (+v = road side when cut = +1)
        float len = 0, hw = 0, H = 0;    // length, half width, height (m)
        float cut = 1;                   // +1: the plough-cut face looks along +v
        float sun = 0;                   // cos of the angle between +v and the sun's azimuth
        bool low = false;                // a low ridge: no lip, no cut face, ends running out
        float run0 = 1, run1 = 1;        // how far each end takes to run out (m)
        uint64_t key = 0;
        float rc = 1, rs = 0;            // the relief noise's domain rotation (no lattice direction along the bank)
        struct Bump { float s, w, a; };  // centre, half length (m), strength
        std::vector<Bump> loads, slumps, breaks;
        std::vector<float> lipX;         // x of the lip every kLipStep along (LipSolve), for the grid's mapping
        std::vector<float> alongT;       // the loads' crest factor every kLipStep along (AlongSolve)
    };
    static constexpr float kLipStep = 0.02f;
    static constexpr float kLipC = 0.8f;   // the grid coordinate of the lip: c in [0, kLipC] is the back, the rest the face

    static float Smooth(float e0, float e1, float x)
    {
        const float t = Clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    static uint64_t Cell(float f) { return static_cast<uint64_t>(static_cast<int64_t>(f) + (int64_t{1} << 40)); }
    static float Noise1(uint64_t key, float x)
    {
        const float f = std::floor(x), w = Smooth(0.0f, 1.0f, x - f);
        return Hash01(key, Cell(f)) * (1.0f - w) + Hash01(key, Cell(f) + 1) * w;
    }
    // Value noise on a domain turned by an angle from the key, so no lattice direction lines up with the bank.
    static float Noise2(uint64_t key, float x, float y, float c, float sn)
    {
        const float rx = c * x - sn * y, ry = sn * x + c * y;
        const float fx = std::floor(rx), fy = std::floor(ry);
        const uint64_t i = Cell(fx), j = Cell(fy);
        const float wx = Smooth(0.0f, 1.0f, rx - fx), wy = Smooth(0.0f, 1.0f, ry - fy);
        const float a = Hash01(key, i, j) * (1 - wx) + Hash01(key, i + 1, j) * wx;
        const float b = Hash01(key, i, j + 1) * (1 - wx) + Hash01(key, i + 1, j + 1) * wx;
        return a * (1 - wy) + b * wy;
    }
    static float SMin(float a, float b, float k)   // polynomial smooth minimum, blend width k
    {
        const float h = Clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
        return b + (a - b) * h - k * h * (1.0f - h);
    }
    static float Bumps(const std::vector<Mound::Bump>& bs, float s)   // largest of the smooth bumps at s, 0..1
    {
        float r = 0;
        for (const Mound::Bump& b : bs)
        {
            const float d = std::fabs(s - b.s) / b.w;
            if (d < 1.0f) r = std::max(r, b.a * (1.0f - d * d) * (1.0f - d * d));
        }
        return r;
    }

    Mound MakeMound(const StreetPlan::Pile& pl) const
    {
        Mound m;
        m.low = pl.low;
        const float R = 0.5f * pl.width;
        const V3 run = pl.b - pl.a;
        m.len = Length(run);
        m.u = m.len > 1e-4f ? run * (1.0f / m.len) : V3{1, 0, 0};
        m.a = pl.a;
        m.v = {-m.u.z, 0, m.u.x};
        m.hw = R;
        m.H = pl.height;
        const V3 mid = m.a + m.u * (0.5f * m.len);
        // The cut face is on the side nearer the carriageway (the plough came from there).
        m.cut = P_.HardDist(mid.x + m.v.x * m.hw * 2.0f, mid.z + m.v.z * m.hw * 2.0f) <
                        P_.HardDist(mid.x - m.v.x * m.hw * 2.0f, mid.z - m.v.z * m.hw * 2.0f)
                    ? 1.0f
                    : -1.0f;
        // The side facing the low sun ([sun] azimuth, as frame_setup.cpp builds sunDir) melts back.
        const float az = cfg_.Num("sun", "azimuth_degrees", 0.0f) * kPi / 180.0f;
        m.sun = std::sin(az) * m.v.x + std::cos(az) * m.v.z;
        m.key = HashU(static_cast<uint64_t>(mid.x * 10 + 5000), static_cast<uint64_t>(mid.z * 10 + 5000), 0u);
        m.rc = std::cos(6.2831853f * Hash01(m.key, 99));
        m.rs = std::sin(6.2831853f * Hash01(m.key, 99));
        m.run0 = std::min(2.0f + Hash01(m.key, 60), 0.45f * m.len);
        m.run1 = std::min(2.0f + Hash01(m.key, 61), 0.45f * m.len);
        if (m.low) return m;
        int n = 0;
        for (float s = -0.3f * Hash01(m.key, 30); s < m.len + 0.8f; ++n)   // loads
        {
            const float w = 0.5f + 0.4f * Hash01(m.key, 31, static_cast<uint64_t>(n));
            m.loads.push_back({s, w, 0.86f + 0.22f * Hash01(m.key, 32, static_cast<uint64_t>(n))});
            s += 0.7f + 0.9f * Hash01(m.key, 33, static_cast<uint64_t>(n));
        }
        const int slumps = static_cast<int>(m.len / 4.5f + Hash01(m.key, 40));
        for (int k = 0; k < slumps; ++k)
            m.slumps.push_back({0.4f + (m.len - 0.8f) * Hash01(m.key, 41, static_cast<uint64_t>(k)),
                                0.6f + 0.8f * Hash01(m.key, 42, static_cast<uint64_t>(k)), 0.5f + 0.5f * Hash01(m.key, 43, static_cast<uint64_t>(k))});
        n = 0;
        for (float s = 0.6f + 1.2f * Hash01(m.key, 50); s < m.len - 0.6f; ++n)   // lip collapses
        {
            if (Hash01(m.key, 51, static_cast<uint64_t>(n)) < 0.65f)
                m.breaks.push_back({s, 0.18f + 0.3f * Hash01(m.key, 52, static_cast<uint64_t>(n)), 0.6f + 0.4f * Hash01(m.key, 53, static_cast<uint64_t>(n))});
            s += 1.1f + 1.8f * Hash01(m.key, 54, static_cast<uint64_t>(n));
        }
        for (float s = 0; s <= m.len + kLipStep; s += kLipStep)
        {
            m.lipX.push_back(LipSolve(m, s));
            float wsum = 1e-4f, lsum = 1e-4f;   // the loads' heights, weighted by distance (a smooth interpolation)
            for (const Mound::Bump& b : m.loads)
            {
                const float d = (s - b.s) / b.w, w = std::exp(-d * d);
                wsum += w;
                lsum += w * b.a;
            }
            m.alongT.push_back(lsum / wsum);
        }
        return m;
    }

    // How far a bank's cut line sits inside the footprint at s (0-12 cm, wandering over ~0.9 m as the blade rode the
    // curb). Inward only, so the face's foot never leaves the footprint. A low ridge has no cut.
    static float Wander(const Mound& m, float s)
    {
        if (m.low) return 0.0f;
        return 0.08f * Noise1(m.key ^ 0x2fu, s / 0.9f) + 0.04f * Noise1(m.key ^ 0x30u, s / 0.4f);
    }
    // A bank's ends: 1 along it, running out to 0 over 2 to 3 m. Whether the blade lifted there or a path was dug through,
    // three weeks of slumping and feet leave no cut face.
    static float EndF(const Mound& m, float s) { return Smooth(0.0f, m.run0, s) * Smooth(0.0f, m.run1, m.len - s); }
    // The share of its footprint a bank fills at s, narrower where little was pushed and toward its ends, and where that
    // narrower section lies (m). Inside the footprint always.
    static float Wide(const Mound& m, float s)
    {
        return (0.2f + 0.8f * EndF(m, s)) * (0.86f + 0.14f * Noise1(m.key ^ 0x71u, s / 3.1f));
    }
    static float Aside(const Mound& m, float s, float wide)
    {
        return m.hw * (1.0f - wide) * 0.8f * (Noise1(m.key ^ 0x72u, s / 2.3f) - 0.5f);
    }
    // The cross-section's two parts at (s, x): x 0 at the back foot, 1 at the road-side foot (from the cut line).
    static void Profile(const Mound& m, float s, float x, float& shoulder, float& face)
    {
        const float slump = Bumps(m.slumps, s), brk = Bumps(m.breaks, s);
        const float xc = 0.7f + 0.06f * (Noise1(m.key ^ 0x31u, s / 1.3f) - 0.5f) + 0.06f * slump;   // the crest
        // The lawn side is a long flat slope: what fell over the crest and slid. The road side falls a little to the lip.
        const float rise = Clamp(x / xc, 0.0f, 1.0f);
        shoulder = x < xc ? 0.35f * rise + 0.65f * rise * rise * (3.0f - 2.0f * rise)
                          : std::max(0.0f, 1.0f - (0.9f + 1.2f * slump) * (x - xc) * (x - xc) / (0.3f * 0.3f) * 0.3f);
        // The face: straight from the foot, leaning back where the bank slumped; a collapse pushes its top back.
        const float faceW = 0.12f * (1.0f + 1.4f * slump);
        face = (1.0f - x - 0.07f * brk * Smooth(0.75f, 0.95f, x)) / faceW;
    }
    // x of the lip (shoulder = face) at s, by bisection.
    static float LipSolve(const Mound& m, float s)
    {
        float lo = 0.5f, hi = 1.0f;
        for (int it = 0; it < 24; ++it)
        {
            const float mid = 0.5f * (lo + hi);
            float sh, fa;
            Profile(m, s, mid, sh, fa);
            (sh < fa ? lo : hi) = mid;
        }
        return 0.5f * (lo + hi);
    }
    static float Table(const std::vector<float>& tab, float s)
    {
        const float f = Clamp(s / kLipStep, 0.0f, static_cast<float>(tab.size() - 1) - 1e-3f);
        const size_t i = static_cast<size_t>(f);
        return tab[i] + (tab[std::min(i + 1, tab.size() - 1)] - tab[i]) * (f - static_cast<float>(i));
    }
    static float LipX(const Mound& m, float s) { return Table(m.lipX, s); }
    // Across position t (m) of grid coordinate c (0 back foot, kLipC the lip, 1 the face's foot) at s. A low ridge
    // has no lip: c runs straight across it.
    static float TOf(const Mound& m, float s, float c)
    {
        if (m.low) return m.hw * (2.0f * c - 1.0f);
        const float xl = LipX(m, s);
        const float x = c <= kLipC ? c / kLipC * xl : xl + (c - kLipC) / (1.0f - kLipC) * (1.0f - xl);
        const float wide = Wide(m, s);
        return wide * m.hw * m.cut * (2.0f * x * (1.0f - Wander(m, s) / (2.0f * m.hw)) - 1.0f) + Aside(m, s, wide);
    }

    // Height above the ground (m) of a mound at (s, t).
    // Loose snow slumps to a foot that runs out flat: `fillet` (m) is how much of the height over the ground (h - 0.04)
    // bends into it. The sun stands 9 degrees high ([sun]), so a foot that is steeper at once loses it along a drawn outline.
    static float Foot(float h, float H, float fillet)
    {
        const float y = h - 0.04f, top = std::max(H - 0.04f, 0.05f);
        return y > 0.0f ? 0.04f + y * y / (y + fillet) * (top + fillet) / top : h;
    }
    // slabs false: without the broken slabs, whose steep little sides must not set the grid's spacing.
    float MoundH(const Mound& m, float s, float t, bool slabs = true) const
    {
        const float wide = m.low ? 1.0f : Wide(m, s);
        const float tn = Clamp((m.low ? t : (t - Aside(m, s, wide)) / wide) / m.hw, -1.0f, 1.0f);
        if (m.low)
        {   // spilled off the blade's end: a bell across, both ends running out in a point, the crest wandering and lumpy
            const float e = Clamp(std::min(s, m.len - s) / (0.4f * m.len), 0.0f, 1.0f), run = e * (2.0f - e);
            const float broad = (0.35f + 0.65f * run) * (0.82f + 0.18f * Noise1(m.key ^ 0x41u, s / 0.6f));
            const float off = 0.16f * (1.0f - run) * (2.0f * Hash01(m.key, 62) - 1.0f) + 0.1f * (Noise1(m.key ^ 0x42u, s / 0.9f) - 0.5f);
            const float q = (tn - off) / broad;
            const float bell = std::pow(std::max(0.0f, 1.0f - q * q), 3.0f);   // a long foot, see Foot
            const float lumps = 0.7f + 0.6f * Noise2(m.key ^ 0x43u, s / 0.55f, t / 0.45f, m.rc, m.rs);
            return Foot(m.H * bell * run * lumps, m.H, 0.1f);
        }
        const float slump = Bumps(m.slumps, s), brk = Bumps(m.breaks, s);
        // 0 at the back foot, 1 at the road-side foot: the section is squeezed toward the back by the wandering cut
        // line, so the back foot stays put and the face's foot moves inward only.
        const float x = 0.5f * (tn * m.cut + 1.0f) / (1.0f - Wander(m, s) / (2.0f * m.hw));
        float shoulder, face;
        Profile(m, s, x, shoulder, face);
        // The lip: rounded over ~3 cm of height (more where it slumped).
        const float kLip = (0.03f + 0.05f * slump) / std::max(m.H, 0.1f);
        float across = std::max(0.0f, SMin(shoulder, face, kLip));
        // Fallen lip: a fan of loose snow at the face's foot, inside the footprint, merging smoothly with the face.
        const float fx = (x - 0.9f) / 0.11f;
        const float fan = brk * 0.2f * std::max(0.0f, 1.0f - fx * fx) * std::max(0.0f, 1.0f - fx * fx);
        across = -SMin(-across, -fan, 0.04f);
        across *= 1.0f - 0.15f * Clamp(m.sun * tn, 0.0f, 1.0f);
        // Ends run out unevenly, in lumps the size of a shovelful.
        const float end = EndF(m, s), loose = 4.0f * end * (1.0f - end);
        const float clod = loose > 0.0f ? Noise2(m.key ^ 0x73u, s / 0.32f, t / 0.32f, m.rc, m.rs) : 0.5f;
        const float ends = end * std::sqrt(end) * (1.0f + 0.9f * loose * (clod - 0.5f));
        // Along: the loads' crest heights and the slumps, and over several metres how much the blade carried.
        const float along = Table(m.alongT, s) * (1.0f - 0.12f * slump) * (0.76f + 0.24f * Noise1(m.key ^ 0x74u, s / 2.6f));
        // Relief the grid can carry (~0.7 and ~1.4 m): settled, uneven snow. Finer than that is the scans' job.
        const float relief = 0.03f * (Noise2(m.key ^ 0x9au, s / 0.7f, t / 0.7f, m.rc, m.rs) - 0.5f) +
                             0.05f * (Noise2(m.key ^ 0x9bu, s / 1.4f, t / 1.4f, m.rs, m.rc) - 0.5f);
        const float top = Smooth(0.15f, 0.5f, across) * (1.0f - Smooth(0.82f, 0.9f, x));   // not on the face
        // Broken slabs and lumps the blade turned over, on the crest and the road side: flat tops, steep sides.
        const float ts = t - std::max(x - 0.8f, 0.0f) * 2.0f * m.hw * m.cut * wide;   // one lump from the lip down the cut face
        const float slab = Smooth(0.52f, 0.62f, Noise2(m.key ^ 0x75u, s / 0.36f, ts / 0.24f, m.rc, m.rs)) +
                           0.5f * Smooth(0.5f, 0.65f, Noise2(m.key ^ 0x76u, s / 0.27f, ts / 0.2f, m.rs, m.rc));
        const float broken = !slabs ? 0.0f : 0.055f * slab * Smooth(0.42f, 0.62f, x) * Smooth(0.05f, 0.35f, across) * end;
        const float h = std::max(0.0f, m.H * across * ends * along * (1.0f + relief * top) + broken);
        return Foot(h, m.H, 0.05f * (1.0f - Smooth(0.7f, 0.85f, x) * end));   // the cut face keeps its sharp foot
    }

    V3 MoundPos(const Mound& m, float s, float t, float h) const
    {
        const V3 q = m.a + m.u * s + m.v * t;
        return {q.x, groundY_(q.x, q.z) - 0.04f + h, q.z};
    }
    V3 MoundP(const Mound& m, float s, float t) const { return MoundPos(m, s, t, MoundH(m, s, t)); }

    // Grid lines from lo to hi along a profile family: each step is the longest whose chord stays within kSnowChord of
    // every profile (|f''| step^2 / 8 <= chord, f'' the largest second difference over the step), within
    // [kSnowCellMin, kSnowCellMax]. f(i, x) is profile i at x.
    template <class F>
    static std::vector<float> ChordLines(float lo, float hi, int profiles, F f, float metresPerUnit, float minStep, float maxStep, float chord)
    {
        const float cellMax = maxStep / metresPerUnit, cellMin = minStep / metresPerUnit;
        // |f''| (largest over the profiles) sampled every cellMin; the buried part (rims sink 4 cm) does not count.
        const int n = std::max(2, static_cast<int>(std::ceil((hi - lo) / cellMin)));
        const float dx = (hi - lo) / static_cast<float>(n);
        std::vector<float> prev(static_cast<size_t>(profiles)), cur(static_cast<size_t>(profiles)), next(static_cast<size_t>(profiles));
        std::vector<float> curv(static_cast<size_t>(n + 1), 0.0f);
        for (int i = 0; i < profiles; ++i) { prev[static_cast<size_t>(i)] = f(i, lo - dx); cur[static_cast<size_t>(i)] = f(i, lo); }
        for (int k = 0; k <= n; ++k)
        {
            const float x = lo + dx * static_cast<float>(k);
            float c = 0;
            for (int i = 0; i < profiles; ++i)
            {
                const size_t q = static_cast<size_t>(i);
                next[q] = f(i, x + dx);
                if (std::max({prev[q], cur[q], next[q]}) >= 0.05f)
                    c = std::max(c, std::fabs(prev[q] - 2.0f * cur[q] + next[q]) / (dx * dx));
            }
            curv[static_cast<size_t>(k)] = c;
            std::swap(prev, cur);
            std::swap(cur, next);
        }
        // Walk: the longest step whose own largest curvature allows it (chord = |f''| step^2 / 8).
        std::vector<float> ls{lo};
        int k = 0;
        while (k < n)
        {
            float c = curv[static_cast<size_t>(k)];
            int best = k + 1;
            for (int j = k + 1; j <= n; ++j)
            {
                c = std::max(c, curv[static_cast<size_t>(j)]);
                const float step = dx * static_cast<float>(j - k);
                if (step > cellMax + 1e-6f) break;
                if (c > 1e-6f && 8.0f * chord / c < step * step) break;
                best = j;
            }
            k = best;
            ls.push_back(k >= n ? hi : lo + dx * static_cast<float>(k));
        }
        return ls;
    }

    // One mound's grid, computed apart from the mesh (read-only work, so Snow() runs the mounds on worker threads)
    // and emitted in plan order afterwards: the scene is identical whatever the thread count.
    struct SnowGrid
    {
        size_t ns = 0, nt = 0;
        uint64_t key = 0;
        float u0 = 0;
        std::vector<V3> pos, nrm, tan;
        std::vector<float> hs, s, arc, spray;
        std::vector<uint8_t> used;
    };
    SnowGrid SnowCompute(const StreetPlan::Pile& pl) const
    {
        SnowGrid G;
        const Mound m = MakeMound(pl);
        if (m.len < 0.5f) return G;
        // Profiles that set the spacing: across at 15 stations (plus every load, slump and break), along at 13 lines.
        std::vector<float> st;
        for (int k = 0; k <= 14; ++k) st.push_back(m.len * static_cast<float>(k) / 14.0f);
        for (const auto* bs : {&m.loads, &m.slumps, &m.breaks})
            for (const Mound::Bump& b : *bs)
                if (b.s > 0 && b.s < m.len) st.push_back(b.s);
        std::vector<float> ts = ChordLines(0.0f, 1.0f, static_cast<int>(st.size()), [&](int i, float c) {
            const float s = st[static_cast<size_t>(i)];
            return MoundH(m, s, TOf(m, s, Clamp(c, 0.0f, 1.0f)), false);
        }, 2.0f * m.hw, kSnowCellMin, kSnowCellMax, kSnowChord);
        if (!m.low)
        {   // the lip on a grid line
            auto it = std::lower_bound(ts.begin(), ts.end(), kLipC);
            if (it != ts.end() && *it - kLipC < 0.004f) *it = kLipC;
            else if (it != ts.begin() && kLipC - *(it - 1) < 0.004f) *(it - 1) = kLipC;
            else ts.insert(it, kLipC);
            // Lines close enough for the slabs on the crest and the road side.
            std::vector<float> fine{ts.front()};
            for (size_t j = 1; j < ts.size(); ++j)
            {
                const float gap = ts[j] - ts[j - 1];
                const int parts = ts[j] > 0.45f ? std::max(1, static_cast<int>(std::ceil(gap * 2.0f * m.hw / kSlabCell))) : 1;
                for (int p = 1; p <= parts; ++p) fine.push_back(p == parts ? ts[j] : ts[j - 1] + gap * static_cast<float>(p) / static_cast<float>(parts));
            }
            ts = fine;
        }
        const std::vector<float> ss = ChordLines(0.0f, m.len, 13, [&](int i, float s) {
            return MoundH(m, s, TOf(m, Clamp(s, 0.0f, m.len), static_cast<float>(i) / 12.0f), false);
        }, 1.0f, 0.04f, m.low ? 0.6f : 1.5f * kSlabCell, kSnowChordAlong);
        const size_t ns = ss.size(), nt = ts.size();
        G.ns = ns, G.nt = nt, G.key = m.key;
        G.u0 = 17.0f * Hash01(m.key, 81);   // per-store offset along (the scans' crop comes from the seed)
        G.pos.resize(ns * nt), G.nrm.resize(ns * nt), G.tan.resize(ns * nt);
        G.hs.resize(ns * nt), G.s.resize(ns * nt), G.arc.resize(ns * nt), G.spray.resize(ns * nt);
        std::vector<V3>& pos = G.pos;
        std::vector<float>& hs = G.hs;
        std::vector<float> gs(ns * nt), tv(ns * nt);
        for (size_t i = 0; i < ns; ++i)
            for (size_t j = 0; j < nt; ++j)
            {
                const size_t k = i * nt + j;
                tv[k] = TOf(m, ss[i], ts[j]);
                hs[k] = MoundH(m, ss[i], tv[k]);
                const V3 q = m.a + m.u * ss[i] + m.v * tv[k];
                gs[k] = groundY_(q.x, q.z);
                pos[k] = {q.x, gs[k] - 0.04f + hs[k], q.z};
            }
        // Only the vertices a triangle uses are emitted (a cell under the ground has none): the AO bake pays per vertex.
        auto buried = [&](size_t a) { return std::max({hs[a], hs[a + 1], hs[a + nt], hs[a + nt + 1]}) < 0.02f; };
        std::vector<uint8_t>& used = G.used;
        used.assign(ns * nt, 0);
        for (size_t i = 0; i + 1 < ns; ++i)
            for (size_t j = 0; j + 1 < nt; ++j)
            {
                const size_t a = i * nt + j;
                if (!buried(a)) used[a] = used[a + 1] = used[a + nt] = used[a + nt + 1] = 1;
            }
        // Ground slope from the grid's own ground samples (central where possible); the mound's slope from the function.
        auto grad = [&](size_t i, size_t j, bool alongS) {
            const size_t i0 = alongS ? (i > 0 ? i - 1 : i) : i, i1 = alongS ? std::min(i + 1, ns - 1) : i;
            const size_t j0 = alongS ? j : (j > 0 ? j - 1 : j), j1 = alongS ? j : std::min(j + 1, nt - 1);
            const size_t a0 = i0 * nt + j0, a1 = i1 * nt + j1;
            const V3 d = pos[a1] - pos[a0];
            const float run = alongS ? Dot(d, m.u) : Dot(d, m.v);
            return std::fabs(run) > 1e-5f ? (gs[a1] - gs[a0]) / run : 0.0f;
        };
        for (size_t i = 0; i < ns; ++i)
        {
            // Road spray: exp(-distance to the carriageway / 0.6 m), linear across the row between its ends.
            const V3 e0 = m.a + m.u * ss[i] + m.v * tv[i * nt], e1 = m.a + m.u * ss[i] + m.v * tv[i * nt + nt - 1];
            const float d0 = P_.HardDist(e0.x, e0.z), d1 = P_.HardDist(e1.x, e1.z);
            float arc = m.hw + (m.low ? 1.0f : m.cut) * tv[i * nt];   // from the footprint's edge: the foot moves along the bank
            for (size_t j = 0; j < nt; ++j)
            {
                const size_t k = i * nt + j;
                const float s = ss[i], t = tv[k];
                if (j > 0) arc += Length(pos[k] - pos[k - 1]);
                if (!used[k]) continue;
                const float roadSide = m.low ? 1.0f : Smooth(0.35f, 0.8f, ts[j]);   // spray does not cross the crest
                const float e = 0.01f;
                float dhs = (MoundH(m, s + e, t, false) - MoundH(m, s - e, t, false)) / (2.0f * e);
                float dht = (MoundH(m, s, t + e, false) - MoundH(m, s, t - e, false)) / (2.0f * e);
                if (!m.low)
                {   // the slabs' slope over the grid's own step, or the normals show sides the mesh does not have
                    auto slab = [&](float a, float c) { return MoundH(m, a, c) - MoundH(m, a, c, false); };
                    const float r = 0.5f * kSlabCell;
                    dhs += (slab(s + r, t) - slab(s - r, t)) / (2.0f * r);
                    dht += (slab(s, t + r) - slab(s, t - r)) / (2.0f * r);
                }
                const V3 ds = m.u + kUp * (grad(i, j, true) + dhs), dt = m.v + kUp * (grad(i, j, false) + dht);
                V3 nrm = Normalize(Cross(dt, ds));
                if (nrm.y < 0) nrm = -nrm;
                V3 T = m.u - nrm * Dot(nrm, m.u);
                T = Dot(T, T) > 1e-8f ? Normalize(T) : Normalize(Cross(m.v, nrm));
                const float w = nt > 1 ? static_cast<float>(j) / static_cast<float>(nt - 1) : 0.0f;
                G.nrm[k] = nrm, G.tan[k] = T, G.s[k] = s, G.arc[k] = arc;
                G.spray[k] = roadSide * std::exp(-(d0 + (d1 - d0) * w) / 0.6f);   // road spray
            }
        }
        // Where a slab's side falls between two grid lines the function's normal can point past a face of the mesh:
        // there the vertex takes the mean normal of its faces.
        std::vector<V3> mean(ns * nt, V3{0, 0, 0});
        std::vector<uint8_t> past(ns * nt, 0);
        for (int pass = 0; pass < 2; ++pass)   // the faces' mean first, then the vertices that disagree with a face
            for (size_t i = 0; i + 1 < ns; ++i)
                for (size_t j = 0; j + 1 < nt; ++j)
                {
                    const size_t a = i * nt + j, c = a + 1, d = a + nt, f = d + 1;
                    if (buried(a)) continue;
                    const bool diagAF = std::fabs(hs[a] - hs[f]) <= std::fabs(hs[c] - hs[d]);
                    const size_t tris[2][3] = {{a, d, diagAF ? f : c}, {diagAF ? a : c, diagAF ? f : d, diagAF ? c : f}};
                    for (const auto& tri : tris)
                    {
                        V3 face = Cross(pos[tri[1]] - pos[tri[0]], pos[tri[2]] - pos[tri[0]]);
                        const float area = Length(face);
                        if (area < 1e-9f) continue;
                        face = face * ((face.y < 0 ? -1.0f : 1.0f) / area);
                        for (size_t v : tri)
                        {
                            if (pass == 0) mean[v] = mean[v] + face;
                            else if (Dot(face, G.nrm[v]) < 0.15f) past[v] = 1;
                        }
                    }
                }
        for (size_t k = 0; k < ns * nt; ++k)
        {
            if (!past[k] || Dot(mean[k], mean[k]) < 1e-16f) continue;
            G.nrm[k] = Normalize(mean[k]);
            const V3 T = m.u - G.nrm[k] * Dot(G.nrm[k], m.u);
            G.tan[k] = Dot(T, T) > 1e-8f ? Normalize(T) : Normalize(Cross(m.v, G.nrm[k]));
        }
        return G;
    }

    void SnowEmit(const SnowGrid& G)
    {
        if (G.ns == 0) return;
        const size_t ns = G.ns, nt = G.nt;
        const std::vector<V3>& pos = G.pos;
        const std::vector<float>& hs = G.hs;
        auto buried = [&](size_t a) { return std::max({hs[a], hs[a + 1], hs[a + nt], hs[a + nt + 1]}) < 0.02f; };
        const size_t v0 = V0();
        b_.material = MAT_SNOW;
        b_.flags = 0;
        b_.seed = Hash01(G.key, 7);
        std::vector<uint32_t> ids(ns * nt, 0);
        for (size_t k = 0; k < ns * nt; ++k)
        {
            if (!G.used[k]) continue;
            ids[k] = b_.EmitUV(pos[k], G.nrm[k], G.tan[k], Cross(G.nrm[k], G.tan[k]), G.u0 + G.s[k], G.arc[k]);
            scene_.mesh.vertices[ids[k]].panelPos = {G.spray[k], hs[k]};   // road spray, height
        }
        for (size_t i = 0; i + 1 < ns; ++i)
            for (size_t j = 0; j + 1 < nt; ++j)
            {
                const size_t a = i * nt + j, c = a + 1, e = a + nt, f = e + 1;
                if (buried(a)) continue;   // all under the ground
                // The diagonal across the smaller height difference keeps folds on grid lines.
                const bool diagAF = std::fabs(hs[a] - hs[f]) <= std::fabs(hs[c] - hs[e]);
                auto tri = [&](size_t p, size_t q, size_t r) {
                    V3 nn = Cross(pos[q] - pos[p], pos[r] - pos[p]);
                    if (nn.y < 0) std::swap(q, r), nn = -nn;
                    b_.Tri(ids[p], ids[q], ids[r], pos[p], pos[q], pos[r], nn);
                    ++tris_;
                    ++snowTris_;
                };
                if (diagAF) { tri(a, e, f); tri(a, f, c); }
                else { tri(a, e, c); tri(c, e, f); }
            }
        SnowKind(v0, kSnowPloughed);
        b_.flags = 0;
        ++mounds_;
    }

    void Snow()
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<SnowGrid> grids(P_.snow.size());
        std::atomic<size_t> next{0};
        auto work = [&] {
            for (size_t i; (i = next.fetch_add(1)) < grids.size();) grids[i] = SnowCompute(P_.snow[i]);
        };
        std::vector<std::thread> pool;
        const unsigned n = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
        for (unsigned k = 1; k < n; ++k) pool.emplace_back(work);
        work();
        for (std::thread& th : pool) th.join();
        for (const SnowGrid& G : grids) SnowEmit(G);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("[street] snow: %zu mounds, %zu triangles, %.0f ms\n", mounds_, snowTris_, ms);
    }

    // ------------------------------------------------------------------ standing water in settled asphalt
    void Puddles()
    {
        for (const StreetPlan::Dip& d : P_.dips)
        {
            if (!d.water) continue;
            const V3 c{d.c.x, d.level, d.c.z};
            // The water is a flat fan out to the bowl's hidden rim (FinishStreetPlan: where the bowl has risen
            // kPuddleRimRise above the water), so the edge you see is the ground meeting the water on the fine
            // ground grid (scenery.cpp): the bowl's lobes, not a polygon. The fan keeps every chord within 0.5 mm of
            // the rim curve anyway, so no straight edge shows if the rim is ever in view.
            const std::function<float(float)> rimR = [&d](float t) { return d.RimR(t); };
            const int n = PolarSegments(rimR, kPuddleChordError);
            std::vector<V3> rim(static_cast<size_t>(n));
            float radius = 0;
            for (int i = 0; i < n; ++i)
            {
                const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(n), r = d.RimR(a);
                rim[static_cast<size_t>(i)] = c + V3{std::cos(a) * r, 0, std::sin(a) * r};
                const V3 e = rim[static_cast<size_t>(i)] - c;
                radius = std::max(radius, std::hypot(e.x, e.z));   // of the stored floats: the bound is exact
            }
            // One record feeds both the water mesh and SceneGeometry::PuddlePlane, so the mirror plane the PPR
            // passes use is the surface that is drawn (centre.y = water level), and its radius is the fan's
            // farthest vertex, so the receiver test (PprOnDisc) covers every water pixel.
            const SceneGeometry::PuddlePlane plane{d.id, {c.x, c.y, c.z}, radius};
            scene_.puddles.push_back(plane);
            const size_t v0 = V0();
            b_.material = MAT_SNOW;
            b_.flags = VF_NO_SNOW;
            b_.seed = rng_.Uniform();
            for (int i = 0; i < n; ++i) FlatTri(c, rim[static_cast<size_t>(i)], rim[static_cast<size_t>((i + 1) % n)], kUp);
            SnowKind(v0, kSnowWater);
            b_.flags = 0;
            ++puddles_;
        }
    }

    // ------------------------------------------------------------------ trodden desire line
    void DesireLines()
    {
        const float w = cfg_.Num("street", "desire_width", 0.75f);
        for (const auto& line : P_.desireLines)
        {
            const size_t v0 = V0();
            b_.material = MAT_SNOW;
            b_.flags = VF_NO_SNOW;
            b_.seed = 0.5f;
            for (size_t i = 1; i < line.size(); ++i)
            {
                const V3 a = line[i - 1], c = line[i];
                const V3 dir = Normalize(c - a), side{-dir.z, 0, dir.x};
                const float wa = 0.5f * w * (0.8f + 0.4f * Hash01(91, i)), wc = 0.5f * w * (0.8f + 0.4f * Hash01(91, i + 1));
                auto Y = [&](V3 q, float t) { return groundY_(q.x, q.z) + 0.012f * (1.0f - t * t) - 0.006f; };
                const V3 pts[2][3] = {{a - side * wa, a, a + side * wa}, {c - side * wc, c, c + side * wc}};
                V3 q[2][3];
                for (int r = 0; r < 2; ++r)
                    for (int k = 0; k < 3; ++k)
                    {
                        q[r][k] = pts[r][k];
                        q[r][k].y = Y(pts[r][k], static_cast<float>(k - 1));
                    }
                for (int k = 0; k < 2; ++k) FlatQuad(q[0][k], q[1][k], q[1][k + 1], q[0][k + 1], kUp);
            }
            SnowKind(v0, kSnowTrodden);
            b_.flags = 0;
        }
    }
};

} // namespace

void BuildStreet(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene,
                 const std::function<float(float, float)>& groundY)
{
    if (!site.street || !site.street->enabled) return;
    Builder bl(cfg, site, *site.street, b, scene, groundY);
    bl.Run();
}

} // namespace sw::geo

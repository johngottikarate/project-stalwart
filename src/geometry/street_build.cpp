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
#include "geometry/slab_shade.h"
#include "shared/light_desc.h"
#include "geometry/street.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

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
        const V3 off = lawn * (0.5f * w);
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
        Box(ctr, ax, ay, az, {0.5f * len - 0.004f, 0.5f * H, 0.5f * w});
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
        // Landing and steps: one cast block per tread, each running back to the tower face.
        b_.material = MAT_CONCRETE;
        b_.flags = 0;
        b_.seed = rng_.Uniform();
        const float landOut = p.towerFront + p.landingDepth;
        AxisBoxW(W(-hw, -0.05f, p.towerFront), W(hw, p.sill, landOut));
        for (int r = 0; r + 1 < p.risers; ++r)
        {
            const float front = p.footOut - p.tread * static_cast<float>(r);
            AxisBoxW(W(-hw, -0.05f, p.towerFront + 0.01f), W(hw, p.pathTop + p.riser * static_cast<float>(r + 1), front));
        }
        // A chipped nosing on the top step (a missing wedge of concrete shows as a darker sunk block).
        AxisBoxW(W(0.35f, p.sill - 0.035f, landOut - 0.12f), W(0.62f, p.sill - 0.005f, landOut + 0.004f));

        // Canopy: cast slab against the tower, roofing felt, steel drip edge, two steel posts, icicles.
        const float cu = p.canopyUnder, ct = p.canopyThick, cHalf = 0.5f * p.canopyWidth;
        // Steel drip edge around the open sides: sheet thickness, how far it hangs below the soffit, rise over the slab.
        constexpr float kDripT = 0.02f, kDripDrop = 0.05f, kDripRise = 0.03f;
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        AxisBoxW(W(-cHalf, cu, p.towerFront), W(cHalf, cu + ct, p.canopyOut));
        b_.material = MAT_ROOF;
        AxisBoxW(W(-cHalf + 0.02f, cu + ct, p.towerFront), W(cHalf - 0.02f, cu + ct + 0.012f, p.canopyOut - 0.02f));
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
            Paint(v0, kPaintGrey, 0.6f);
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
            AxisBoxW(W(0.925f, 1.58f, p.towerFront), W(0.94f, cu - 0.01f, p.towerFront + 0.018f));
            Paint(v0, kPaintGrey, 0.4f);
            const size_t v1 = V0();
            AxisBoxW(W(0.88f, 1.36f, p.towerFront + 0.045f), W(0.98f, 1.44f, p.towerFront + 0.052f));
            Paint(v1, {0.55f, 0.56f, 0.52f}, 0.35f);   // aluminium key pad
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

    // Lathe ring helper: walls between two horizontal rings (outward or inward facing).
    void Ring(V3 c, float r0, float y0, float r1, float y1, int n, bool inward)
    {
        for (int i = 0; i < n; ++i)
        {
            const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(n), a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(n);
            const V3 d0{std::cos(a0), 0, std::sin(a0)}, d1{std::cos(a1), 0, std::sin(a1)};
            const V3 p00 = c + d0 * r0 + V3{0, y0, 0}, p10 = c + d1 * r0 + V3{0, y0, 0};
            const V3 p01 = c + d0 * r1 + V3{0, y1, 0}, p11 = c + d1 * r1 + V3{0, y1, 0};
            const V3 mid = (d0 + d1) * 0.5f;
            FlatQuad(p00, p10, p11, p01, inward ? -mid : mid);
        }
    }
    void Disc(V3 c, float r, int n, V3 hint)
    {
        for (int i = 0; i < n; ++i)
        {
            const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(n), a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(n);
            FlatTri(c, c + V3{std::cos(a0) * r, 0, std::sin(a0) * r}, c + V3{std::cos(a1) * r, 0, std::sin(a1) * r}, hint);
        }
    }

    // Cast concrete litter urn: tapered, open, with rubbish inside.
    void Urn(V3 c)
    {
        const float g = groundY_(c.x, c.z) - 0.03f;
        const V3 base{c.x, g, c.z};
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        const int n = 16;
        Ring(base, 0.2f, 0.0f, 0.26f, 0.62f, n, false);           // outer wall
        Ring(base, 0.26f, 0.62f, 0.2f, 0.62f, n, false);          // rim (flat ring, faces up via hint below)
        Ring(base, 0.2f, 0.62f, 0.16f, 0.2f, n, true);            // inner wall
        b_.material = MAT_CLOTH;
        b_.seed = 0.77f;
        Disc({c.x, g + 0.47f, c.z}, 0.185f, n, kUp);              // rubbish level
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
    // Bank: heightfield over the ground along a -> b. The plough-cut face (toward the carriageway side `cut`)
    // is steeper; rims sink 4 cm into the ground so no edge floats.
    void Bank(const StreetPlan::Pile& pl)
    {
        const V3 d = pl.b - pl.a;
        const float len = Length(d);
        if (len < 0.5f) return;
        const V3 u = d * (1.0f / len), v{-u.z, 0, u.x};
        const float hw = 0.5f * pl.width;
        // The cut face is on the side nearer the carriageway.
        const V3 mid = (pl.a + pl.b) * 0.5f;
        const float cutSign = P_.HardDist(mid.x + v.x * hw * 2.0f, mid.z + v.z * hw * 2.0f) < P_.HardDist(mid.x - v.x * hw * 2.0f, mid.z - v.z * hw * 2.0f) ? 1.0f : -1.0f;
        const uint64_t key = HashU(static_cast<uint64_t>(mid.x * 10 + 5000), static_cast<uint64_t>(mid.z * 10 + 5000));
        auto height = [&](float s, float t) {
            const float tn = t / hw;                                    // -1..1 across
            const float across = tn * cutSign > 0 ? 1.0f - std::pow(std::fabs(tn), 3.0f) : 1.0f - tn * tn;
            const float ends = Clamp(s / 0.9f, 0.0f, 1.0f) * Clamp((len - s) / 0.9f, 0.0f, 1.0f);
            const float lump = 0.85f + 0.3f * Hash01(key, static_cast<uint64_t>(s * 1.3f + 100.0f)) * Clamp(1.0f - std::fabs(tn), 0.0f, 1.0f);
            return pl.height * std::max(0.0f, across) * (ends * (2.0f - ends)) * lump;
        };
        auto P3 = [&](float s, float t) {
            const V3 q = pl.a + u * s + v * t;
            return V3{q.x, groundY_(q.x, q.z) - 0.04f + height(s, t), q.z};
        };
        const int ns = std::max(2, static_cast<int>(std::ceil(len / 0.4f))), nt = 8;
        const size_t v0 = V0();
        b_.material = MAT_SNOW;
        b_.flags = VF_NO_SNOW;
        b_.seed = Hash01(key, 7);
        std::vector<uint32_t> ids(static_cast<size_t>((ns + 1) * (nt + 1)));
        std::vector<V3> pos(ids.size());
        for (int i = 0; i <= ns; ++i)
            for (int j = 0; j <= nt; ++j)
            {
                const float s = len * static_cast<float>(i) / static_cast<float>(ns), t = -hw + 2.0f * hw * static_cast<float>(j) / static_cast<float>(nt);
                const V3 p = P3(s, t);
                const float e = 0.05f;
                const V3 ds = P3(s + e, t) - P3(s - e, t), dt = P3(s, t + e) - P3(s, t - e);
                V3 n = Normalize(Cross(dt, ds));
                if (n.y < 0) n = -n;
                const size_t k = static_cast<size_t>(i * (nt + 1) + j);
                ids[k] = Vtx(p, n);
                pos[k] = p;
            }
        for (int i = 0; i < ns; ++i)
            for (int j = 0; j < nt; ++j)
            {
                const size_t a = static_cast<size_t>(i * (nt + 1) + j), c = a + 1, e = a + static_cast<size_t>(nt + 1), f = e + 1;
                const V3 n1 = Cross(pos[e] - pos[a], pos[c] - pos[a]);
                b_.Tri(ids[a], ids[e], ids[f], pos[a], pos[e], pos[f], n1.y >= 0 ? n1 : -n1);
                b_.Tri(ids[a], ids[f], ids[c], pos[a], pos[f], pos[c], n1.y >= 0 ? n1 : -n1);
                tris_ += 2;
            }
        SnowKind(v0, kSnowPloughed);
        b_.flags = 0;
    }

    void Pile(const StreetPlan::Pile& pl)
    {
        const float R = 0.5f * pl.width;
        const uint64_t key = HashU(static_cast<uint64_t>(pl.a.x * 10 + 5000), static_cast<uint64_t>(pl.a.z * 10 + 5000), 3);
        const int na = 18, nr = 6;
        constexpr uint64_t kSectors = 18, kLobes = 6;   // lump per sector, radius per lobe (wrap around)
        auto P3 = [&](float r, float a) {
            const uint64_t sector = static_cast<uint64_t>(std::floor(a / (2.0f * kPi) * static_cast<float>(kSectors) + 0.5f)) % kSectors;
            const uint64_t lobe = static_cast<uint64_t>(std::floor(a / (2.0f * kPi) * static_cast<float>(kLobes) + 0.5f)) % kLobes;
            const float lump = 0.8f + 0.4f * Hash01(key, sector);
            const float rr = r * (0.85f + 0.25f * Hash01(key, 11, lobe));
            const float h = pl.height * std::pow(std::max(0.0f, 1.0f - (r / R) * (r / R)), 0.75f) * lump;
            const V3 q{pl.a.x + std::cos(a) * rr, 0, pl.a.z + std::sin(a) * rr};
            return V3{q.x, groundY_(q.x, q.z) - 0.04f + h, q.z};
        };
        const size_t v0 = V0();
        b_.material = MAT_SNOW;
        b_.flags = VF_NO_SNOW;
        b_.seed = Hash01(key, 5);
        const V3 top = P3(0, 0);
        for (int i = 0; i < na; ++i)
            for (int k = 0; k < nr; ++k)
            {
                const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(na), a1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(na);
                const float r0 = R * static_cast<float>(k) / static_cast<float>(nr), r1 = R * static_cast<float>(k + 1) / static_cast<float>(nr);
                if (k == 0)
                    FlatTri(top, P3(r1, a0), P3(r1, a1), kUp);
                else
                    FlatQuad(P3(r0, a0), P3(r1, a0), P3(r1, a1), P3(r0, a1), kUp);
            }
        SnowKind(v0, kSnowPloughed);
        b_.flags = 0;
    }

    void Snow()
    {
        for (const StreetPlan::Pile& p : P_.snow)
        {
            if (p.corner) Pile(p);
            else Bank(p);
        }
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

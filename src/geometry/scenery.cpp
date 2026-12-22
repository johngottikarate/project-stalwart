// scenery.cpp - BuildScenery: the site layout (ComputeSite / SiteBlocked), the courtyard ground and the
// block_center marker; trees and props come from scenery_trees.cpp and scenery_props.cpp.
//
// Ground: one height-field grid over the courtyard plus a packed-earth margin. Grid lines are dense (1 m)
// within ~15 m of every facade and around the playground, coarse (6 m) elsewhere, and always pass through
// footprint, verge, path and asphalt edges so material borders are exact. Cells inside a footprint are
// skipped (blocks stand at y = 0). Vertices are shared per material class, so a cell border between two
// classes with the same height function (asphalt / flat dirt) is watertight. Where two classes meet at
// different heights (the raised verges' 7 cm step, lawn kept under a slab) a vertical skirt built from the same
// grid vertices closes the step (Skirts); the curbs standing over it dress the edge.
// Height: +-2 cm value noise, sunken patches 2.5-4.5 cm deep, and a dip under each drain grate, all faded
// to zero within 1.5 m of a facade.
//
// Street track ([street] enabled = 1, street.h): the main block's frontage, its drive, the public street and
// their sidewalks come from the StreetPlan. The ground is then lawn (MAT_DIRT, snow in the shader) except on
// the engineered carriageways (MAT_ASPHALT at the plan's design heights) and the other blocks' old lanes.
// The lawn meets a carriageway at exactly its height within 0.4 m (the curb stones stand on that seam), rises
// by [street] lawn_lift behind the curbs, and blends back to the old height field 0.8 - 2.5 m away. Under
// sidewalks and cast slabs the lawn is kept 3 cm below their tops. The main block's old curbs, slab paths and
// drains are replaced by the street geometry (street_build.cpp).
#include <algorithm>
#include "geometry/scenery.h"
#include "geometry/scenery_parts.h"
#include "geometry/street.h"
#include "geometry/street_snow.h"
#include "geometry/car_model.h"
#include <cstdio>
#include <functional>
#include <unordered_map>

namespace sw::geo {

namespace {

float Smooth(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float ValueNoise(float x, float z, uint64_t s)
{
    float fx = std::floor(x), fz = std::floor(z);
    float tx = Smooth(x - fx), tz = Smooth(z - fz);
    int64_t ix = static_cast<int64_t>(fx), iz = static_cast<int64_t>(fz);
    auto h = [&](int64_t a, int64_t c) {
        return Hash01(s, static_cast<uint64_t>(a), static_cast<uint64_t>(c)) * 2.0f - 1.0f;
    };
    float a = LerpF(h(ix, iz), h(ix + 1, iz), tx), c = LerpF(h(ix, iz + 1), h(ix + 1, iz + 1), tx);
    return LerpF(a, c, tz);
}

bool InArea(const Area& a, float x, float z, float m = 0.0f)
{
    return x > a.x0 - m && x < a.x1 + m && z > a.z0 - m && z < a.z1 + m;
}

// World AABB of a block-local rectangle [lx0, lx1] x [lz0, lz1] (exact for 0/90/180/270 degree blocks).
Area LocalArea(const Xform& xf, float lx0, float lx1, float lz0, float lz1)
{
    Area a{1e30f, 1e30f, -1e30f, -1e30f};
    const float xs[2] = {lx0, lx1}, zs[2] = {lz0, lz1};
    for (float lx : xs)
        for (float lz : zs)
        {
            V3 p = xf.Point({lx, 0, lz});
            a.x0 = std::min(a.x0, p.x);
            a.x1 = std::max(a.x1, p.x);
            a.z0 = std::min(a.z0, p.z);
            a.z1 = std::max(a.z1, p.z);
        }
    return a;
}

// Distance in the ground plane from (x, z) to an area (0 inside).
float AreaDist(const Area& a, float x, float z)
{
    float dx = std::max({a.x0 - x, 0.0f, x - a.x1});
    float dz = std::max({a.z0 - z, 0.0f, z - a.z1});
    return std::sqrt(dx * dx + dz * dz);
}

struct SiteParams
{
    float vergeWidth = 3.0f;
    float vergeRaise = 0.07f;
    float curbHeight = 0.14f;
    float pathWidth = 1.6f;
    float pathReach = 1.6f;   // how far the footpath runs onto the asphalt past the curb
    float stepsFront = 2.0f;  // entrance steps reach this far in front of the facade (block_gen)
    float groundMargin = 30.0f;
    float fineCell = 1.0f, coarseCell = 6.0f, fineReach = 15.0f;
};

SiteParams ReadParams(const Config& cfg)
{
    SiteParams p;
    p.vergeWidth = cfg.Num("scenery", "verge_width", p.vergeWidth);
    p.curbHeight = cfg.Num("scenery", "curb_height", p.curbHeight);
    p.pathWidth = cfg.Num("scenery", "path_width", p.pathWidth);
    p.groundMargin = cfg.Num("scenery", "ground_margin", p.groundMargin);
    p.fineCell = std::max(0.25f, cfg.Num("scenery", "ground_fine_cell", p.fineCell));
    p.coarseCell = std::max(p.fineCell, cfg.Num("scenery", "ground_coarse_cell", p.coarseCell));
    return p;
}

enum GroundClass { G_ASPHALT = 0, G_VERGE = 1, G_DIRT = 2 };

struct Dip { float x, z, r, depth; };

// A footpath slab run in block-local terms (rendered by the ground builder).
struct LocalPath { size_t block; float x; };

class Ground
{
public:
    Ground(const Config& cfg, const std::vector<BlockInfo>& blocks, const ScenerySite& site, MeshBuilder& b)
        : cfg_(cfg), blocks_(blocks), site_(site), b_(b), p_(ReadParams(cfg)),
          seed_(static_cast<uint64_t>(cfg.Int("scenery", "ground_seed", 1961)))
    {
        const float m = p_.groundMargin;
        ext_ = {site.courtyard.x0 - m, site.courtyard.z0 - m, site.courtyard.x1 + m, site.courtyard.z1 + m};
        float2 ps = cfg.Vec2("scenery", "playground_size", {14, 10});
        play_ = {site.playground.x - ps.x * 0.5f, site.playground.z - ps.y * 0.5f, site.playground.x + ps.x * 0.5f,
                 site.playground.z + ps.y * 0.5f};
        if (site.street && site.street->enabled)
        {
            st_ = site.street.get();
            lawnLift_ = cfg.Num("street", "lawn_lift", st_->lawnLift);
            // The other blocks keep their old asphalt drive lanes (the same rectangle ComputeSite uses).
            for (size_t i = 1; i < blocks.size(); ++i)
            {
                const BlockInfo& bl = blocks[i];
                const float hl = bl.length * 0.5f, vw = p_.vergeWidth;
                otherLanes_.push_back(LocalArea(bl.xf, -hl - 6.0f, hl + 6.0f, -(vw + 6.5f), -(vw + 0.6f)));
            }
        }
    }

    // Ground surface height at (x, z) (the class there decides lawn, verge or asphalt).
    float SurfaceY(float x, float z) const { return Height(x, z, Classify(x, z)); }

    void Run()
    {
        Layout();
        Grid();
        Curbs();
        Paths();
        Drains();
    }

    size_t groundTris = 0, skirtTris = 0, curbStones = 0, brokenCurbs = 0, pathSlabs = 0, crackedSlabs = 0, drains = 0;
    float skirtLength = 0.0f, skirtArea = 0.0f;   // ground height steps closed by a vertical skirt (m, m^2)

private:
    const Config& cfg_;
    const std::vector<BlockInfo>& blocks_;
    const ScenerySite& site_;
    MeshBuilder& b_;
    SiteParams p_;
    uint64_t seed_;
    Area ext_, play_;
    std::vector<Dip> dips_;
    std::vector<V3> drainPos_; // world centre; y holds the yaw (radians)
    const StreetPlan* st_ = nullptr;   // street track plan (null: the old open asphalt courtyard)
    float lawnLift_ = 0.05f;
    std::vector<Area> otherLanes_;     // street mode: the other blocks' asphalt lanes

    // ------------------------------------------------------------------ layout
    void Layout()
    {
        Rng rng(seed_ ^ 0x5eedull);
        // Sunken patches (old frost heave / puddles) on the asphalt.
        const int nDips = cfg_.Int("scenery", "sunken_patches", 40);
        for (int i = 0; i < nDips * 4 && static_cast<int>(dips_.size()) < nDips; ++i)
        {
            float x = rng.Range(site_.courtyard.x0, site_.courtyard.x1), z = rng.Range(site_.courtyard.z0, site_.courtyard.z1);
            if (SiteBlocked(site_, x, z, 1.0f)) continue;
            dips_.push_back({x, z, rng.Range(1.2f, 4.0f), rng.Range(0.025f, 0.045f)});
        }
        // Drains: on the asphalt just past the courtyard curb of each block, between entrances, plus one in the open.
        const int nDrains = cfg_.Int("scenery", "drains", 3);
        for (int i = 0; i < nDrains; ++i)
        {
            const size_t bi = static_cast<size_t>(i) % blocks_.size();
            const BlockInfo& bl = blocks_[bi];
            float lx = -bl.length * 0.25f + bl.length * 0.5f * rng.Uniform();
            for (int tries = 0; tries < 20; ++tries)
            {
                bool nearEntrance = false;
                for (float ex : bl.entranceX) nearEntrance |= std::fabs(lx - ex) < 2.5f;
                if (!nearEntrance) break;
                lx = -bl.length * 0.45f + bl.length * 0.9f * rng.Uniform();
            }
            if (st_ && bi == 0) continue;   // the street plan puts inlets at the drive's low points
            V3 c = bl.xf.Point({lx, 0, -(p_.vergeWidth + 0.45f)});
            float yaw = std::atan2(bl.xf.Dir({1, 0, 0}).z, bl.xf.Dir({1, 0, 0}).x);
            drainPos_.push_back({c.x, yaw, c.z});
            dips_.push_back({c.x, c.z, 1.1f, 0.06f});
        }
    }

    // ------------------------------------------------------------------ height field
    float FootDist(float x, float z) const
    {
        float d = 1e9f;
        for (const Footprint& f : site_.footprints) d = std::min(d, AreaDist(f.area, x, z));
        return d;
    }

    float BaseHeight(float x, float z) const
    {
        float h = 0.016f * ValueNoise(x / 4.5f, z / 4.5f, seed_ ^ 11u) + 0.007f * ValueNoise(x / 1.4f, z / 1.4f, seed_ ^ 12u);
        for (const Dip& d : dips_)
        {
            float dx = x - d.x, dz = z - d.z;
            float q = (dx * dx + dz * dz) / (d.r * d.r);
            if (q < 1.0f) h -= d.depth * (1.0f - q) * (1.0f - q);
        }
        return h * Smooth(FootDist(x, z) / 1.5f);
    }

    float Height(float x, float z, int cls) const
    {
        if (st_) return StreetHeight(x, z, cls);
        float h = BaseHeight(x, z);
        if (cls == G_VERGE) h += p_.vergeRaise + 0.012f * ValueNoise(x / 1.7f, z / 1.7f, seed_ ^ 13u);
        return h;
    }

    int Classify(float x, float z) const
    {
        for (const Area& v : site_.verges)
            if (InArea(v, x, z)) return G_VERGE;
        if (st_)
        {
            if (st_->IsHard(x, z)) return G_ASPHALT;
            for (const Area& l : otherLanes_)
                if (InArea(l, x, z)) return G_ASPHALT;
            return G_DIRT;
        }
        if (InArea(play_, x, z)) return G_DIRT;
        if (!InArea(site_.courtyard, x, z)) return G_DIRT;
        return G_ASPHALT;
    }

    // ---- street mode heights
    // Engineered carriageway: the design surface (with its settled dips) plus 3 mm of unevenness.
    float HardY(float x, float z) const
    {
        constexpr float kAsphaltNoise = 0.003f;
        return st_->DriveY(x, z) + kAsphaltNoise * ValueNoise(x / 0.9f, z / 0.9f, seed_ ^ 21u);
    }
    // Lawn and verge under a sidewalk or cast slab stay this far below its top (the slab walls hide the step).
    float UnderSlabs(float x, float z, float h) const
    {
        constexpr float kBelow = 0.03f, kGrow = 0.06f;
        for (const StreetPlan::Sidewalk& sw : st_->sidewalks)
        {
            if (!InArea(sw.rect, x, z, kGrow)) continue;
            if (sw.clip)
            {
                const float dx = x - sw.clipC.x, dz = z - sw.clipC.z, r = sw.clipR + kGrow;
                if (dx * dx + dz * dz > r * r) continue;
            }
            h = std::min(h, st_->SidewalkY(x, z) - kBelow);
        }
        for (const StreetPlan::Slab& sl : st_->slabs)
            if (InArea(sl.rect, x, z, kGrow)) h = std::min(h, st_->SlabTop(sl, z) - kBelow);
        return h;
    }
    float StreetHeight(float x, float z, int cls) const
    {
        if (cls == G_ASPHALT) return st_->HardDist(x, z) < 1.0f ? HardY(x, z) : BaseHeight(x, z);
        float old = BaseHeight(x, z);
        if (cls == G_VERGE) old += p_.vergeRaise + 0.012f * ValueNoise(x / 1.7f, z / 1.7f, seed_ ^ 13u);
        const float d = st_->HardDist(x, z);
        float h = old;
        if (d < 2.5f)
        {
            constexpr float kSeam = 0.4f, kLift = 0.8f, kBlend0 = 0.8f, kBlend1 = 2.5f;
            const float nearY = HardY(x, z) + lawnLift_ * Smooth((d - kSeam) / (kLift - kSeam));
            const float w = 1.0f - Smooth((d - kBlend0) / (kBlend1 - kBlend0));
            h = d <= kSeam ? HardY(x, z) : LerpF(old, nearY, w);
        }
        return UnderSlabs(x, z, h);
    }

    // ------------------------------------------------------------------ grid
    static void AddArea(const Area& a, std::vector<float>& rx, std::vector<float>& rz)
    {
        rx.push_back(a.x0);
        rx.push_back(a.x1);
        rz.push_back(a.z0);
        rz.push_back(a.z1);
    }

    // Lines from lo to hi through every required value; gaps <= fine cell where any fine span covers them.
    static std::vector<float> Lines(float lo, float hi, std::vector<float> req, const std::vector<std::pair<float, float>>& fine,
                                    float fineCell, float coarseCell)
    {
        for (const auto& f : fine)
        {
            req.push_back(f.first);
            req.push_back(f.second);
        }
        req.push_back(lo);
        req.push_back(hi);
        for (float& r : req) r = Clamp(r, lo, hi);
        std::sort(req.begin(), req.end());
        std::vector<float> u;
        for (float r : req)
            if (u.empty() || r - u.back() > 0.05f) u.push_back(r);
        if (hi - u.back() > 1e-4f) u.back() = hi;
        std::vector<float> out;
        for (size_t i = 0; i + 1 < u.size(); ++i)
        {
            float a = u[i], c = u[i + 1], mid = 0.5f * (a + c);
            bool isFine = false;
            for (const auto& f : fine) isFine |= mid > f.first && mid < f.second;
            float cell = isFine ? fineCell : coarseCell;
            int n = std::max(1, static_cast<int>(std::ceil((c - a) / cell - 1e-3f)));
            for (int k = 0; k < n; ++k) out.push_back(a + (c - a) * static_cast<float>(k) / static_cast<float>(n));
        }
        out.push_back(u.back());
        return out;
    }

    // Cut grid cell (i, j) where a curb fillet's arc crosses it: road outside, lawn inside. The cut runs under the curb stone, so
    // neither its short chords nor the change of material shows. Both sides lie on the road's design height there (kSeam in
    // StreetHeight), so the cut needs no step. False when no arc separates the cell's corners.
    template <class Vert>
    bool CutCell(const std::vector<float>& lx, const std::vector<float>& lz, size_t i, size_t j, Vert& vert)
    {
        if (!st_) return false;
        constexpr float kUnderStone = 0.07f;   // the stone covers 0 to 0.15 m behind the arc
        const float mx = 0.5f * (lx[i] + lx[i + 1]), mz = 0.5f * (lz[j] + lz[j + 1]);
        for (const StreetPlan::Fillet& f : st_->fillets)
        {
            if (!InArea(f.box, mx, mz)) continue;
            const float R = f.r - kUnderStone;
            const size_t ci[4] = {i, i + 1, i + 1, i}, cj[4] = {j, j, j + 1, j + 1};
            bool road[4];
            int roads = 0;
            for (int k = 0; k < 4; ++k)
            {
                road[k] = std::hypot(lx[ci[k]] - f.c.x, lz[cj[k]] - f.c.z) > R;
                roads += road[k];
            }
            if (roads == 0 || roads == 4) return false;
            const V3 up{0, 1, 0};
            auto P = [&](uint32_t id) {
                const float3& q = b_.mesh().vertices[id].pos;
                return V3{q.x, q.y, q.z};
            };
            for (const bool side : {true, false})
            {
                const int cls = side ? G_ASPHALT : G_DIRT;
                std::vector<uint32_t> poly;
                for (int k = 0; k < 4; ++k)
                {
                    const int n = (k + 1) & 3;
                    if (road[k] == side) poly.push_back(vert(ci[k], cj[k], cls));
                    if (road[k] == road[n]) continue;
                    // Where the fillet ends the next cell is whole: end the cut at the grid corner, which lies on the arc itself.
                    const size_t hard = road[k] ? static_cast<size_t>(k) : static_cast<size_t>(n);
                    if ((ci[k] == ci[n] && std::fabs(lx[ci[k]] - f.c.x) < 1e-3f) || (cj[k] == cj[n] && std::fabs(lz[cj[k]] - f.c.z) < 1e-3f))
                    {
                        if (!side) poly.push_back(vert(ci[hard], cj[hard], cls));
                        continue;
                    }
                    // The grid line's crossing with the circle; one coordinate is shared by both corners.
                    const float x0 = lx[ci[k]] - f.c.x, z0 = lz[cj[k]] - f.c.z, dx = lx[ci[n]] - f.c.x - x0, dz = lz[cj[n]] - f.c.z - z0;
                    const float a = dx * dx + dz * dz, b = x0 * dx + z0 * dz, c = x0 * x0 + z0 * z0 - R * R;
                    const float root = std::sqrt(std::max(b * b - a * c, 0.0f));
                    const float t = Clamp((road[k] ? -b - root : -b + root) / a, 0.0f, 1.0f);
                    const float x = f.c.x + x0 + dx * t, z = f.c.z + z0 + dz * t;
                    b_.material = cls == G_ASPHALT ? MAT_ASPHALT : MAT_DIRT;
                    b_.seed = Hash01(seed_, static_cast<uint64_t>(std::floor(x / 6.0f) + 1000), static_cast<uint64_t>(std::floor(z / 6.0f) + 1000));
                    poly.push_back(b_.EmitUV({x, HardY(x, z), z}, up, {1, 0, 0}, {0, 0, 1}, x, z));
                    b_.mesh().vertices[poly.back()].extra.y = st_->SnowSkirt(x, z);
                }
                for (size_t k = 2; k < poly.size(); ++k)
                {
                    const V3 a = P(poly[0]), b = P(poly[k - 1]), c = P(poly[k]);
                    if (Length(Cross(b - a, c - a)) < 2e-7f) continue;   // the arc through a corner: nothing to fill
                    b_.Tri(poly[0], poly[k - 1], poly[k], a, b, c, up);
                    ++groundTris;
                }
            }
            return true;
        }
        return false;
    }

    void Grid()
    {
        std::vector<float> rx, rz;
        std::vector<std::pair<float, float>> fx, fz;
        AddArea(site_.courtyard, rx, rz);
        AddArea(play_, rx, rz);
        for (const Footprint& f : site_.footprints)
        {
            AddArea(f.area, rx, rz);
            fx.push_back({f.area.x0 - p_.fineReach, f.area.x1 + p_.fineReach});
            fz.push_back({f.area.z0 - p_.fineReach, f.area.z1 + p_.fineReach});
        }
        for (const Area& v : site_.verges) AddArea(v, rx, rz);
        fx.push_back({play_.x0 - 6, play_.x1 + 6});
        fz.push_back({play_.z0 - 6, play_.z1 + 6});
        if (st_)
        {
            // Every carriageway, sidewalk and slab edge is a grid line (material borders and curb lines exact);
            // 1 m cells over the street, the drive band and the turning area; 0.5 m over the mouth fillets.
            for (const Area& a : st_->hardAreas) AddArea(a, rx, rz);
            for (const Area& l : otherLanes_) AddArea(l, rx, rz);
            for (const StreetPlan::Surface& sf : st_->surfaces)
                (sf.axis == 1 ? rx : rz).push_back(sf.highLat);   // the crown / the high edge
            const StreetPlan::Surface& drive = st_->surfaces[0];
            const StreetPlan::Surface& ta = st_->surfaces[1];
            fx.push_back({st_->streetX - 14.0f, st_->streetX + 8.0f});
            fx.push_back({ta.area.x0 - 6.0f, ta.area.x1 + 6.0f});
            fz.push_back({ta.area.z0 - 4.0f, std::max(ta.area.z1, drive.area.z1) + 6.0f});
            constexpr float kFilletCell = 0.5f;
            for (const StreetPlan::Fillet& f : st_->fillets)
            {
                for (float x = f.box.x0; x <= f.box.x1 + 1e-3f; x += kFilletCell) rx.push_back(x);
                for (float z = f.box.z0; z <= f.box.z1 + 1e-3f; z += kFilletCell) rz.push_back(z);
            }
        }
        const std::vector<float> lx = Lines(ext_.x0, ext_.x1, rx, fx, p_.fineCell, p_.coarseCell);
        const std::vector<float> lz = Lines(ext_.z0, ext_.z1, rz, fz, p_.fineCell, p_.coarseCell);
        const size_t nx = lx.size(), nz = lz.size();

        std::unordered_map<uint64_t, uint32_t> cache;
        cache.reserve(nx * nz * 2);
        auto vert = [&](size_t i, size_t j, int cls) {
            uint64_t key = (static_cast<uint64_t>(j) * nx + i) * 3u + static_cast<uint64_t>(cls);
            auto it = cache.find(key);
            if (it != cache.end()) return it->second;
            const float x = lx[i], z = lz[j], e = 0.05f;
            V3 p{x, Height(x, z, cls), z};
            float dhx = (Height(x + e, z, cls) - Height(x - e, z, cls)) / (2 * e);
            float dhz = (Height(x, z + e, cls) - Height(x, z - e, cls)) / (2 * e);
            V3 n = Normalize({-dhx, 1.0f, -dhz});
            V3 T = Normalize(V3{1, 0, 0} - n * n.x);
            V3 B = Cross(T, n);
            b_.material = cls == G_ASPHALT ? MAT_ASPHALT : MAT_DIRT;
            b_.seed = Hash01(seed_, static_cast<uint64_t>(std::floor(x / 6.0f) + 1000), static_cast<uint64_t>(std::floor(z / 6.0f) + 1000));
            uint32_t id = b_.EmitUV(p, n, T, B, x, z);
            b_.mesh().vertices[id].extra.y = st_ ? st_->SnowSkirt(x, z) : 0.0f;   // slush around a snow store
            cache.emplace(key, id);
            return id;
        };
        auto inFoot = [&](float x, float z) {
            for (const Footprint& f : site_.footprints)
                if (InArea(f.area, x, z, 0.01f)) return true;
            return false;
        };
        const V3 up{0, 1, 0};
        std::vector<int8_t> cellCls((nx - 1) * (nz - 1), -1);   // -1: no ground (inside a footprint)
        // FineBowls: 1 = an asphalt cell over a water bowl (kPuddleFineCell), 2 = a cell the slush around a snow store
        // reaches (split to kSnowFineCell, so the skirt's ramp in extra.y is never spread over a 6 m cell).
        std::vector<uint8_t> refined((nx - 1) * (nz - 1), 0);
        for (size_t j = 0; j + 1 < nz; ++j)
            for (size_t i = 0; i + 1 < nx; ++i)
            {
                const float x0 = lx[i], x1 = lx[i + 1], z0 = lz[j], z1 = lz[j + 1];
                if (inFoot(x0, z0) && inFoot(x1, z0) && inFoot(x0, z1) && inFoot(x1, z1)) continue;
                const int cls = Classify(0.5f * (x0 + x1), 0.5f * (z0 + z1));
                cellCls[j * (nx - 1) + i] = static_cast<int8_t>(cls);
                if (st_ && cls == G_ASPHALT && st_->NeedsFineGround({x0, z0, x1, z1})) refined[j * (nx - 1) + i] = 1;
                else if (st_ && (x1 - x0 > 1.05f * kSnowFineCell || z1 - z0 > 1.05f * kSnowFineCell) &&
                         st_->NeedsSnowGround({x0, z0, x1, z1}))
                    refined[j * (nx - 1) + i] = 2;   // a coarse cell the slush reaches; fine cells interpolate the ramp as is
            }
        {
            // A slush cell in a column or row a water bowl refines would take the bowl's 5 cm split: leave it coarse
            // (the ramp is linear, so the coarse cell still carries it, only less exactly at a bank's end).
            std::vector<uint8_t> bowlCol(nx - 1, 0), bowlRow(nz - 1, 0);
            for (size_t j = 0; j + 1 < nz; ++j)
                for (size_t i = 0; i + 1 < nx; ++i)
                    if (refined[j * (nx - 1) + i] == 1) bowlCol[i] = bowlRow[j] = 1;
            for (size_t j = 0; j + 1 < nz; ++j)
                for (size_t i = 0; i + 1 < nx; ++i)
                    if (refined[j * (nx - 1) + i] == 2 && (bowlCol[i] || bowlRow[j])) refined[j * (nx - 1) + i] = 0;
        }
        // Cells on a curb fillet are cut along its arc: the whole cell went to lawn or road before, and the lawn's corners stuck
        // out past the curb as white teeth on the asphalt. A cut cell leaves the list (-1), so no skirt or fan is made for it.
        for (size_t j = 0; j + 1 < nz; ++j)
            for (size_t i = 0; i + 1 < nx; ++i)
            {
                auto open = [&](size_t a, size_t b) { return a + 1 >= nx || b + 1 >= nz || refined[b * (nx - 1) + a] == 0; };
                if (cellCls[j * (nx - 1) + i] < 0 || !open(i, j) || !open(i + 1, j) || !open(i, j + 1) ||
                    (i > 0 && !open(i - 1, j)) || (j > 0 && !open(i, j - 1)))
                    continue;
                if (CutCell(lx, lz, i, j, vert)) cellCls[j * (nx - 1) + i] = -1;
            }
        FineBowls fine(*this, lx, lz, cellCls, refined, vert);
        for (size_t j = 0; j + 1 < nz; ++j)
            for (size_t i = 0; i + 1 < nx; ++i)
            {
                const int cls = cellCls[j * (nx - 1) + i];
                if (cls < 0) continue;
                if (fine.Refined(i, j))
                {
                    fine.Cell(i, j, cls);
                    continue;
                }
                if (fine.Borders(i, j))
                {
                    fine.Fan(i, j, cls);
                    continue;
                }
                uint32_t a = vert(i, j, cls), c = vert(i + 1, j, cls), d = vert(i + 1, j + 1, cls), e = vert(i, j + 1, cls);
                auto P = [&](uint32_t id) {
                    const float3& q = b_.mesh().vertices[id].pos;
                    return V3{q.x, q.y, q.z};
                };
                // Alternate the diagonal so the coarse cells do not streak in one direction.
                if (((i + j) & 1u) == 0)
                {
                    b_.Tri(a, c, d, P(a), P(c), P(d), up);
                    b_.Tri(a, d, e, P(a), P(d), P(e), up);
                }
                else
                {
                    b_.Tri(a, c, e, P(a), P(c), P(e), up);
                    b_.Tri(c, d, e, P(c), P(d), P(e), up);
                }
                groundTris += 2;
            }
        Skirts(lx, lz, cellCls, vert, fine);
    }

    // ------------------------------------------------------------------ fine ground over water bowls
    // A water bowl (street.h) is a few centimetres deep and a metre or two across; on the 1 m grid the ground would
    // meet its water along the cells' straight edges. Asphalt cells over a bowl are cut into kPuddleFineCell cells
    // instead. Their height is the coarse cell's own surface (its two triangles through the four corner heights)
    // plus the bowl's departure from it, faded by StreetPlan::FineGroundBlend: inside q < kPuddleSmoothQIn the
    // ground is exactly StreetPlan::DriveY (the surface the water level and the water mesh were built from), so the
    // shoreline is the bowl's own contour; from q > kPuddleSmoothQOut it is the coarse surface.
    // The mesh stays watertight without T-junctions: a coarse cell beside a refined one is fanned from its centre
    // through the refined side's vertices. The centre lies on the cell's diagonal, so every fan triangle lies in the
    // plane of one of the cell's two triangles: the same surface, cut differently. Skirts split at the same points.
    // Vertices are keyed by global fine-line index and class, so neighbours share them.
    struct FineBowls
    {
        Ground& s;
        const std::vector<float>& lx;
        const std::vector<float>& lz;
        const std::vector<int8_t>& cellCls;
        const std::vector<uint8_t>& refined;
        std::function<uint32_t(size_t, size_t, int)> gridVert;
        std::vector<int> kx, kz, ox, oz;   // subdivisions and first fine line per coarse column / row
        std::unordered_map<uint64_t, uint32_t> cache;
        FineBowls(Ground& sc, const std::vector<float>& x, const std::vector<float>& z, const std::vector<int8_t>& cls,
                  const std::vector<uint8_t>& ref, std::function<uint32_t(size_t, size_t, int)> gv)
            : s(sc), lx(x), lz(z), cellCls(cls), refined(ref), gridVert(std::move(gv))
        {
            // The fine cell of a column (row): the finest any refined cell in it asks for (a bowl's or the slush's).
            const size_t cols = lx.size() - 1, rows = lz.size() - 1;
            std::vector<float> cx(cols, kSnowFineCell), cz(rows, kSnowFineCell);
            for (size_t j = 0; j < rows; ++j)
                for (size_t i = 0; i < cols; ++i)
                    if (refined[j * cols + i] == 1) cx[i] = cz[j] = kPuddleFineCell;
            auto split = [](const std::vector<float>& l, const std::vector<float>& cell, std::vector<int>& k, std::vector<int>& o) {
                k.resize(l.size() - 1);
                o.resize(l.size());
                o[0] = 0;
                for (size_t i = 0; i + 1 < l.size(); ++i)
                {
                    k[i] = std::max(1, static_cast<int>(std::ceil((l[i + 1] - l[i]) / cell[i] - 1e-3f)));
                    o[i + 1] = o[i] + k[i];
                }
            };
            split(lx, cx, kx, ox);
            split(lz, cz, kz, oz);
        }
        size_t Cols() const { return lx.size() - 1; }
        size_t Rows() const { return lz.size() - 1; }
        bool Refined(size_t i, size_t j) const { return i < Cols() && j < Rows() && refined[j * Cols() + i] != 0; }
        bool Any() const
        {
            for (uint8_t r : refined)
                if (r) return true;
            return false;
        }
        // Whether a (not refined) cell shares an edge with a refined one.
        bool Borders(size_t i, size_t j) const
        {
            return Refined(i + 1, j) || Refined(i, j + 1) || (i > 0 && Refined(i - 1, j)) || (j > 0 && Refined(i, j - 1));
        }
        static float At(const std::vector<float>& l, const std::vector<int>& k, size_t i, int sub)
        {
            return sub >= k[i] ? l[i + 1] : l[i] + (l[i + 1] - l[i]) * static_cast<float>(sub) / static_cast<float>(k[i]);
        }
        // The coarse cell (i, j)'s surface for class cls at (x, z): the triangle pair Grid() draws.
        float Coarse(size_t i, size_t j, int cls, float x, float z) const
        {
            const float x0 = lx[i], x1 = lx[i + 1], z0 = lz[j], z1 = lz[j + 1];
            const float ha = s.Height(x0, z0, cls), hc = s.Height(x1, z0, cls);
            const float hd = s.Height(x1, z1, cls), he = s.Height(x0, z1, cls);
            const float u = std::clamp((x - x0) / (x1 - x0), 0.0f, 1.0f), v = std::clamp((z - z0) / (z1 - z0), 0.0f, 1.0f);
            if (((i + j) & 1u) == 0)   // diagonal a-d
                return u >= v ? ha + (hc - ha) * u + (hd - hc) * v : ha + (hd - he) * u + (he - ha) * v;
            // diagonal c-e
            return u + v <= 1.0f ? ha + (hc - ha) * u + (he - ha) * v : hd + (he - hd) * (1.0f - u) + (hc - hd) * (1.0f - v);
        }
        float Fine(size_t i, size_t j, int cls, float x, float z) const
        {
            if (cls != G_ASPHALT || refined[j * Cols() + i] != 1) return Coarse(i, j, cls, x, z);   // slush cells keep the surface
            const float b = s.st_->FineGroundBlend(x, z);
            const float coarse = Coarse(i, j, G_ASPHALT, x, z);
            if (b >= 1.0f) return coarse;
            const float exact = s.st_->DriveY(x, z);
            return exact + (coarse - exact) * b;
        }
        // Vertex at fine line (gx, gz) of class cls, on cell (i, j)'s surface (fine if refined, else coarse).
        uint32_t Vert(size_t i, size_t j, int cls, int gx, int gz, float x, float z)
        {
            // Grid corners keep Grid()'s own vertex where the surface is the coarse one (shared with coarse cells).
            const bool fine = Refined(i, j);
            const bool corner = std::binary_search(ox.begin(), ox.end(), gx) && std::binary_search(oz.begin(), oz.end(), gz);
            if (corner && (!fine || refined[j * Cols() + i] != 1 || s.st_->FineGroundBlend(x, z) >= 1.0f))
            {
                const size_t ci = static_cast<size_t>(std::lower_bound(ox.begin(), ox.end(), gx) - ox.begin());
                const size_t cj = static_cast<size_t>(std::lower_bound(oz.begin(), oz.end(), gz) - oz.begin());
                return gridVert(ci, cj, cls);
            }
            const uint64_t key = ((static_cast<uint64_t>(gz) << 24) | static_cast<uint64_t>(gx)) * 3u + static_cast<uint64_t>(cls);
            auto it = cache.find(key);
            if (it != cache.end()) return it->second;
            auto h = [&](float px, float pz) {
                return fine ? Fine(i, j, cls, px, pz) : Coarse(i, j, cls, px, pz);
            };
            const float e = 0.25f * kPuddleFineCell;
            const V3 p{x, h(x, z), z};
            V3 n{0, 1, 0};
            if (fine)
            {
                const float dhx = (h(x + e, z) - h(x - e, z)) / (2 * e), dhz = (h(x, z + e) - h(x, z - e)) / (2 * e);
                n = Normalize({-dhx, 1.0f, -dhz});
            }
            else
            {   // as Grid() shades its own vertices: the class's analytic surface
                const float ee = 0.05f;
                const float dhx = (s.Height(x + ee, z, cls) - s.Height(x - ee, z, cls)) / (2 * ee);
                const float dhz = (s.Height(x, z + ee, cls) - s.Height(x, z - ee, cls)) / (2 * ee);
                n = Normalize({-dhx, 1.0f, -dhz});
            }
            const V3 T = Normalize(V3{1, 0, 0} - n * n.x);
            const V3 B = Cross(T, n);
            s.b_.material = cls == G_ASPHALT ? MAT_ASPHALT : MAT_DIRT;
            s.b_.seed = Hash01(s.seed_, static_cast<uint64_t>(std::floor(x / 6.0f) + 1000), static_cast<uint64_t>(std::floor(z / 6.0f) + 1000));
            const uint32_t id = s.b_.EmitUV(p, n, T, B, x, z);
            s.b_.mesh().vertices[id].extra.y = s.st_->SnowSkirt(x, z);
            cache.emplace(key, id);
            return id;
        }
        uint32_t Sub(size_t i, size_t j, int cls, int a, int b)   // cell (i, j)'s sub-vertex (a, b), 0..k
        {
            return Vert(i, j, cls, ox[i] + a, oz[j] + b, At(lx, kx, i, a), At(lz, kz, j, b));
        }
        V3 Pos(uint32_t id) const
        {
            const float3& q = s.b_.mesh().vertices[id].pos;
            return V3{q.x, q.y, q.z};
        }
        void Cell(size_t i, size_t j, int cls)
        {
            const V3 up{0, 1, 0};
            for (int b = 0; b < kz[j]; ++b)
                for (int a = 0; a < kx[i]; ++a)
                {
                    const uint32_t v00 = Sub(i, j, cls, a, b), v10 = Sub(i, j, cls, a + 1, b);
                    const uint32_t v11 = Sub(i, j, cls, a + 1, b + 1), v01 = Sub(i, j, cls, a, b + 1);
                    if (((a + b) & 1) == 0)
                    {
                        s.b_.Tri(v00, v10, v11, Pos(v00), Pos(v10), Pos(v11), up);
                        s.b_.Tri(v00, v11, v01, Pos(v00), Pos(v11), Pos(v01), up);
                    }
                    else
                    {
                        s.b_.Tri(v00, v10, v01, Pos(v00), Pos(v10), Pos(v01), up);
                        s.b_.Tri(v10, v11, v01, Pos(v10), Pos(v11), Pos(v01), up);
                    }
                    s.groundTris += 2;
                }
        }
        // A coarse cell beside refined ones: a fan from its centre around its boundary, which takes the fine
        // points of every edge shared with a refined cell.
        void Fan(size_t i, size_t j, int cls)
        {
            std::vector<uint32_t> ring;
            const int nxs = kx[i], nzs = kz[j];
            ring.push_back(Sub(i, j, cls, 0, 0));
            if (j > 0 && Refined(i, j - 1))
                for (int a = 1; a < nxs; ++a) ring.push_back(Sub(i, j, cls, a, 0));
            ring.push_back(Sub(i, j, cls, nxs, 0));
            if (Refined(i + 1, j))
                for (int b = 1; b < nzs; ++b) ring.push_back(Sub(i, j, cls, nxs, b));
            ring.push_back(Sub(i, j, cls, nxs, nzs));
            if (Refined(i, j + 1))
                for (int a = nxs - 1; a > 0; --a) ring.push_back(Sub(i, j, cls, a, nzs));
            ring.push_back(Sub(i, j, cls, 0, nzs));
            if (i > 0 && Refined(i - 1, j))
                for (int b = nzs - 1; b > 0; --b) ring.push_back(Sub(i, j, cls, 0, b));
            // The centre: on both diagonals, so on the cell's surface whichever diagonal it uses.
            const float xc = 0.5f * (lx[i] + lx[i + 1]), zc = 0.5f * (lz[j] + lz[j + 1]);
            const V3 pc{xc, Coarse(i, j, cls, xc, zc), zc};
            const float ee = 0.05f;
            const V3 n = Normalize({-(s.Height(xc + ee, zc, cls) - s.Height(xc - ee, zc, cls)) / (2 * ee), 1.0f,
                                    -(s.Height(xc, zc + ee, cls) - s.Height(xc, zc - ee, cls)) / (2 * ee)});
            const V3 T = Normalize(V3{1, 0, 0} - n * n.x);
            s.b_.material = cls == G_ASPHALT ? MAT_ASPHALT : MAT_DIRT;
            s.b_.seed = Hash01(s.seed_, static_cast<uint64_t>(std::floor(xc / 6.0f) + 1000), static_cast<uint64_t>(std::floor(zc / 6.0f) + 1000));
            const uint32_t c = s.b_.EmitUV(pc, n, T, Cross(T, n), xc, zc);
            const V3 up{0, 1, 0};
            for (size_t m = 0; m < ring.size(); ++m)
            {
                const uint32_t p0 = ring[m], p1 = ring[(m + 1) % ring.size()];
                s.b_.Tri(c, p0, p1, pc, Pos(p0), Pos(p1), up);
                ++s.groundTris;
            }
        }
        // The boundary points of edge (i0, j0)-(i1, j1) (one grid step) for a cell of class cls on side (ci, cj):
        // its two ends, plus the fine points if a refined cell lies on either side.
        void EdgePoints(size_t i0, size_t j0, size_t i1, size_t j1, size_t ci, size_t cj, int cls, bool split,
                        std::vector<uint32_t>& out)
        {
            out.clear();
            const bool alongX = j0 == j1;
            const int k = alongX ? kx[i0] : kz[j0];
            const int steps = split ? k : 1;
            for (int m = 0; m <= steps; ++m)
            {
                const int sub = split ? m : m * k;
                const int gx = alongX ? ox[i0] + sub : ox[i0], gz = alongX ? oz[j0] : oz[j0] + sub;
                const float x = alongX ? At(lx, kx, i0, sub) : lx[i0], z = alongX ? lz[j0] : At(lz, kz, j0, sub);
                out.push_back(Vert(ci, cj, cls, gx, gz, x, z));
            }
            (void)i1;
            (void)j1;
        }
    };

    // ------------------------------------------------------------------ skirts
    // Vertices are shared per class, so wherever two classes meet at different heights (the 7 cm raised verge,
    // lawn kept under a slab) the grid has a vertical crack along the border edge. Every such edge gets a
    // vertical face from the higher side's ground edge down to the lower side's, built from the very same cached
    // grid vertices, so the crack is closed exactly (no T-junctions, no overlap) whatever stands over it. Curb
    // stones dress the edge; where one is tipped, cracked or missing you see the bedding behind it, not a slot
    // under the verge. The face is soil (MAT_DIRT, sand/soil bedding behind a curb) or, under a higher asphalt
    // edge, the asphalt course. Vertical: snow does not settle on it, but snow deeper than the step buries it. Where the two sides swap which is
    // higher along one edge, the edge splits at the crossing into two triangles facing opposite ways.
    template <class Vert>
    void Skirts(const std::vector<float>& lx, const std::vector<float>& lz, const std::vector<int8_t>& cellCls, Vert& vert,
                FineBowls& fine)
    {
        constexpr float kSkirtMin = 0.0005f;   // smaller steps are float noise, not cracks
        const size_t nx = lx.size(), nz = lz.size();
        const V3 up{0, 1, 0};
        std::unordered_map<uint64_t, uint32_t> cache;   // (grid vertex, class, facing) -> skirt vertex
        auto P = [&](uint32_t id) {
            const float3& q = b_.mesh().vertices[id].pos;
            return V3{q.x, q.y, q.z};
        };
        // One skirt vertex at p with the face's frame; `key` shares it between neighbouring edges of a run.
        auto emit = [&](V3 p, V3 n, int cls, uint64_t key, float above) {
            if (key != ~0ull)
            {
                auto it = cache.find(key);
                if (it != cache.end()) return it->second;
            }
            const V3 T = Cross(up, n * -1.0f);   // AxesFor: right as seen from outside, B = +Y
            b_.material = cls == G_ASPHALT ? MAT_ASPHALT : MAT_DIRT;
            b_.seed = Hash01(seed_, static_cast<uint64_t>(std::floor(p.x / 6.0f) + 1000), static_cast<uint64_t>(std::floor(p.z / 6.0f) + 1000));
            const uint32_t id = b_.EmitUV(p, n, T, up, Dot(p, T), p.y);
            // For the snow: a ground step's face, and how high this point is above the lower side (ApplySnow buries it).
            b_.mesh().vertices[id].panelSize = {kGroundStepFace, 0.0f};
            b_.mesh().vertices[id].panelPos = {0.0f, above};
            if (key != ~0ull) cache.emplace(key, id);
            return id;
        };
        auto tri = [&](uint32_t a, uint32_t c, uint32_t d, V3 n) {
            const V3 pa = P(a), pc = P(c), pd = P(d);
            if (0.5f * Length(Cross(pc - pa, pd - pa)) < 1e-7f) return;   // a sliver at a crossing: nothing to see
            b_.Tri(a, c, d, pa, pc, pd, n);
            ++skirtTris;
        };
        // Edge from grid vertex (i0, j0) to (i1, j1), between cells of class ca (on the -dir side) and cb (+dir).
        // `dir` is the horizontal unit vector across the edge from ca's cell to cb's cell; face index 0..3.
        // One piece of such an edge between vertices a0-a1 (ca's side) and b0-b1 (cb's side); its ends share skirt
        // vertices with the neighbouring edges of a run where share0 / share1 (at grid vertices (i0, j0) / (i1, j1)).
        auto segment = [&](uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1, size_t i0, size_t j0, size_t i1, size_t j1,
                           bool share0Grid, bool share1Grid, int ca, int cb, V3 dir, int face) {
            const V3 pa0 = P(a0), pa1 = P(a1), pb0 = P(b0), pb1 = P(b1);
            const float d0 = pa0.y - pb0.y, d1 = pa1.y - pb1.y;   // > 0: ca's side is higher
            if (std::max(std::fabs(d0), std::fabs(d1)) < kSkirtMin) return;
            // Shared skirt vertices: top of the high side / bottom of the low side at a grid vertex, per facing.
            auto key = [&](size_t i, size_t j, int cls, bool faceB) {
                const uint64_t f = static_cast<uint64_t>(face * 2 + (faceB ? 1 : 0));
                return ((static_cast<uint64_t>(j) * nx + i) * 3u + static_cast<uint64_t>(cls)) * 8u + f;
            };
            // Face toward the lower side: toward cb (+dir) when ca is higher.
            auto quad = [&](bool aHigh, V3 hi0, V3 hi1, V3 lo0, V3 lo1, size_t ia, size_t ja, size_t ib, size_t jb,
                            bool share0, bool share1) {
                const V3 n = aHigh ? dir : dir * -1.0f;
                const int hc = aHigh ? ca : cb, lc = aHigh ? cb : ca;
                const uint32_t h0 = emit(hi0, n, hc, share0 ? key(ia, ja, hc, !aHigh) : ~0ull, hi0.y - lo0.y);
                const uint32_t l0 = emit(lo0, n, hc, share0 ? key(ia, ja, lc, !aHigh) : ~0ull, 0.0f);
                const uint32_t h1 = emit(hi1, n, hc, share1 ? key(ib, jb, hc, !aHigh) : ~0ull, hi1.y - lo1.y);
                const uint32_t l1 = emit(lo1, n, hc, share1 ? key(ib, jb, lc, !aHigh) : ~0ull, 0.0f);
                tri(h0, l0, l1, n);
                tri(h0, l1, h1, n);
                skirtArea += 0.5f * (std::fabs(hi0.y - lo0.y) + std::fabs(hi1.y - lo1.y)) * Length(hi1 - hi0);
            };
            if (d0 * d1 >= 0.0f || std::fabs(d0) < kSkirtMin || std::fabs(d1) < kSkirtMin)
            {
                const bool aHigh = d0 + d1 > 0.0f;
                quad(aHigh, aHigh ? pa0 : pb0, aHigh ? pa1 : pb1, aHigh ? pb0 : pa0, aHigh ? pb1 : pa1, i0, j0, i1, j1,
                     share0Grid, share1Grid);
            }
            else
            {
                // The sides cross: split at the point where they meet (both triangles share it, unshared).
                const float t = d0 / (d0 - d1);
                const V3 x = Lerp(pa0, pa1, t) + (Lerp(pb0, pb1, t) - Lerp(pa0, pa1, t)) * 0.5f;
                quad(d0 > 0.0f, d0 > 0.0f ? pa0 : pb0, x, d0 > 0.0f ? pb0 : pa0, x, i0, j0, i1, j1, share0Grid, false);
                quad(d1 > 0.0f, x, d1 > 0.0f ? pa1 : pb1, x, d1 > 0.0f ? pb1 : pa1, i0, j0, i1, j1, false, share1Grid);
            }
            skirtLength += Length(pa1 - pa0);
        };
        // Edge from grid vertex (i0, j0) to (i1, j1) between cell (ai, aj) of class ca and cell (bi, bj) of class cb.
        // Beside a refined cell the edge is split at its fine points, so the skirt meets every ground vertex.
        std::vector<uint32_t> ea, eb;
        auto edge = [&](size_t i0, size_t j0, size_t i1, size_t j1, size_t ai, size_t aj, size_t bi, size_t bj, int ca,
                        int cb, V3 dir, int face) {
            if (!fine.Refined(ai, aj) && !fine.Refined(bi, bj))
            {
                segment(vert(i0, j0, ca), vert(i1, j1, ca), vert(i0, j0, cb), vert(i1, j1, cb), i0, j0, i1, j1, true, true,
                        ca, cb, dir, face);
                return;
            }
            fine.EdgePoints(i0, j0, i1, j1, ai, aj, ca, true, ea);
            fine.EdgePoints(i0, j0, i1, j1, bi, bj, cb, true, eb);
            for (size_t m = 0; m + 1 < ea.size(); ++m)
                segment(ea[m], ea[m + 1], eb[m], eb[m + 1], i0, j0, i1, j1, m == 0, m + 2 == ea.size(), ca, cb, dir, face);
        };
        auto cls = [&](size_t i, size_t j) { return static_cast<int>(cellCls[j * (nx - 1) + i]); };
        // Edges along x at z = lz[j] (cells j-1 below, j above), then along z at x = lx[i].
        for (size_t j = 1; j + 1 < nz; ++j)
            for (size_t i = 0; i + 1 < nx; ++i)
            {
                const int ca = cls(i, j - 1), cb = cls(i, j);
                if (ca >= 0 && cb >= 0 && ca != cb) edge(i, j, i + 1, j, i, j - 1, i, j, ca, cb, {0, 0, 1}, 0);
            }
        for (size_t i = 1; i + 1 < nx; ++i)
            for (size_t j = 0; j + 1 < nz; ++j)
            {
                const int ca = cls(i - 1, j), cb = cls(i, j);
                if (ca >= 0 && cb >= 0 && ca != cb) edge(i, j, i, j + 1, i - 1, j, i, j, ca, cb, {1, 0, 0}, 1);
            }
    }

    // ------------------------------------------------------------------ boxes
    // Oriented box; the bottom face carries VF_NO_SNOW.
    void Stone(V3 c, V3 ax, V3 az, V3 half, float yaw, float roll, float pitch)
    {
        V3 ay{0, 1, 0};
        ax = Rotate(ax, ay, yaw);
        az = Rotate(az, ay, yaw);
        ay = Rotate(ay, ax, roll);
        az = Rotate(az, ax, roll);
        ax = Rotate(ax, az, pitch);
        ay = Rotate(ay, az, pitch);
        const uint32_t f0 = b_.flags;
        b_.OBox(c, ax, ay, az, half, F_NY);
        b_.flags = f0 | VF_NO_SNOW;
        b_.OBox(c, ax, ay, az, half, 63u & ~static_cast<uint32_t>(F_NY));
        b_.flags = f0;
    }

    // ------------------------------------------------------------------ curbs
    // A curb run along block-local x (z fixed) or z (x fixed), from a to b, centred on the verge edge line.
    // `gaps` are local x intervals left for footpaths (a dropped, low curb fills them).
    void CurbRun(const BlockInfo& bl, Rng& rng, V3 la, V3 lb, V3 asphaltSide, const std::vector<std::pair<float, float>>& gaps)
    {
        const size_t v0 = b_.mesh().vertices.size();
        const V3 along = Normalize(lb - la);
        const float len = Length(lb - la);
        const V3 wAlong = bl.xf.Dir(along), wPerp = bl.xf.Dir(asphaltSide);
        // Split into intervals around the gaps.
        std::vector<std::pair<float, float>> runs{{0.0f, len}};
        std::vector<std::pair<float, float>> drops;
        for (const auto& g : gaps)
        {
            float g0 = Dot(V3{g.first, 0, 0} - la, along), g1 = Dot(V3{g.second, 0, 0} - la, along);
            if (g1 < g0) std::swap(g0, g1);
            std::vector<std::pair<float, float>> next;
            for (const auto& r : runs)
            {
                if (g1 <= r.first || g0 >= r.second)
                {
                    next.push_back(r);
                    continue;
                }
                if (g0 > r.first) next.push_back({r.first, g0});
                if (g1 < r.second) next.push_back({g1, r.second});
                drops.push_back({std::max(g0, r.first), std::min(g1, r.second)});
            }
            runs.swap(next);
        }
        const float bottom = -0.07f;
        for (const auto& r : runs)
        {
            const float rl = r.second - r.first;
            if (rl < 0.05f) continue;
            const int n = std::max(1, static_cast<int>(std::round(rl / 1.0f)));
            const float sl = rl / static_cast<float>(n);
            for (int k = 0; k < n; ++k)
            {
                const float s = r.first + sl * (static_cast<float>(k) + 0.5f);
                V3 c = bl.xf.Point(la + along * s);
                float top = p_.curbHeight + rng.Range(-0.008f, 0.008f);
                b_.material = MAT_CONCRETE;
                b_.seed = rng.Uniform();
                ++curbStones;
                const float u = rng.Uniform();
                if (u < 0.05f)
                {
                    // Tipped toward the asphalt and sunk.
                    float sink = rng.Range(0.03f, 0.06f);
                    c.y = 0.5f * (top + bottom) - sink;
                    Stone(c - wPerp * 0.03f, wAlong, wPerp, {sl * 0.5f - 0.01f, 0.5f * (top - bottom), 0.075f},
                          rng.Range(-0.08f, 0.08f), rng.Range(0.12f, 0.25f), rng.Range(-0.04f, 0.04f));
                    ++brokenCurbs;
                }
                else if (u < 0.11f)
                {
                    // Cracked in two: halves twisted and tilted apart, still covering the verge step.
                    const float h = sl * 0.25f;
                    for (int side = -1; side <= 1; side += 2)
                    {
                        V3 cc = c + wAlong * (static_cast<float>(side) * (h + 0.012f));
                        cc.y = 0.5f * (top + bottom) - rng.Range(0.0f, 0.035f);
                        Stone(cc, wAlong, wPerp, {h - 0.012f, 0.5f * (top - bottom), 0.075f}, rng.Range(-0.12f, 0.12f),
                              rng.Range(-0.1f, 0.15f), static_cast<float>(side) * rng.Range(0.02f, 0.08f));
                    }
                    ++brokenCurbs;
                }
                else
                {
                    c.y = 0.5f * (top + bottom);
                    Stone(c, wAlong, wPerp, {sl * 0.5f - 0.006f, 0.5f * (top - bottom), 0.075f}, rng.Range(-0.01f, 0.01f),
                          rng.Range(-0.015f, 0.015f), rng.Range(-0.006f, 0.006f));
                }
            }
        }
        // Dropped curbs at the footpaths: low stones the path slabs meet.
        for (const auto& d : drops)
        {
            V3 c = bl.xf.Point(la + along * (0.5f * (d.first + d.second)));
            const float top = p_.vergeRaise + 0.012f;
            c.y = 0.5f * (top + bottom);
            b_.material = MAT_CONCRETE;
            b_.seed = rng.Uniform();
            Stone(c, wAlong, wPerp, {0.5f * (d.second - d.first) - 0.006f, 0.5f * (top - bottom), 0.075f}, 0, 0, 0);
            ++curbStones;
        }
        for (size_t i = v0; i < b_.mesh().vertices.size(); ++i)
            if (b_.mesh().vertices[i].normal.y > 0.7f) b_.mesh().vertices[i].panelSize = {kKerbTop, 0.0f};
    }

    float HalfPath() const { return 0.5f * p_.pathWidth; }

    void Curbs()
    {
        Rng rng(seed_ ^ 0xc0bull);
        const float vw = p_.vergeWidth;
        for (size_t bi = 0; bi < blocks_.size(); ++bi)
        {
            const BlockInfo& bl = blocks_[bi];
            const float hl = bl.length * 0.5f, D = bl.depth;
            std::vector<std::pair<float, float>> gaps;
            for (float ex : bl.entranceX) gaps.push_back({ex - HalfPath() - 0.1f, ex + HalfPath() + 0.1f});
            // Courtyard side: long run plus two returns to the wall; back side the same, no gaps.
            // (Street mode: the main block's courtyard side is the street plan's frontage.)
            if (!(st_ && bi == 0))
            {
                CurbRun(bl, rng, {-hl - 0.075f, 0, -vw}, {hl + 0.075f, 0, -vw}, {0, 0, -1}, gaps);
                CurbRun(bl, rng, {-hl - 0.075f, 0, -vw + 0.075f}, {-hl - 0.075f, 0, 0.0f}, {-1, 0, 0}, {});
                CurbRun(bl, rng, {hl + 0.075f, 0, -vw + 0.075f}, {hl + 0.075f, 0, 0.0f}, {1, 0, 0}, {});
            }
            CurbRun(bl, rng, {-hl - 0.075f, 0, D + vw}, {hl + 0.075f, 0, D + vw}, {0, 0, 1}, {});
            CurbRun(bl, rng, {-hl - 0.075f, 0, D}, {-hl - 0.075f, 0, D + vw - 0.075f}, {-1, 0, 0}, {});
            CurbRun(bl, rng, {hl + 0.075f, 0, D}, {hl + 0.075f, 0, D + vw - 0.075f}, {1, 0, 0}, {});
        }
    }

    // ------------------------------------------------------------------ footpaths
    // Cracked precast slabs from the entrance steps across the verge and onto the asphalt.
    void SlabRun(const BlockInfo& bl, Rng& rng, float ex, float z0, float z1, float top)
    {
        const float len = z0 - z1; // z0 > z1 (local z decreases away from the facade)
        if (len < 0.1f) return;
        const int n = std::max(1, static_cast<int>(std::round(len / 1.0f)));
        const float sl = len / static_cast<float>(n);
        const V3 ax = bl.xf.Dir({1, 0, 0}), az = bl.xf.Dir({0, 0, 1});
        const float thick = 0.16f;
        for (int k = 0; k < n; ++k)
        {
            const float zc = z0 - sl * (static_cast<float>(k) + 0.5f);
            const float t = top + rng.Range(-0.008f, 0.008f);
            b_.material = MAT_CONCRETE;
            b_.seed = rng.Uniform();
            ++pathSlabs;
            if (rng.Chance(0.35f))
            {
                // Cracked across: two pieces, one settled and tilted.
                const float split = rng.Range(0.3f, 0.7f);
                const float lenA = sl * split - 0.02f, lenB = sl * (1 - split) - 0.02f;
                const float zA = z0 - sl * static_cast<float>(k) - 0.0125f - 0.5f * lenA;
                const float zB = z0 - sl * static_cast<float>(k + 1) + 0.0125f + 0.5f * lenB;
                V3 cA = bl.xf.Point({ex + rng.Range(-0.02f, 0.02f), t - 0.5f * thick, zA});
                V3 cB = bl.xf.Point({ex + rng.Range(-0.03f, 0.03f), t - 0.5f * thick - rng.Range(0.01f, 0.03f), zB});
                Stone(cA, ax, az, {HalfPath() - 0.02f, 0.5f * thick, 0.5f * lenA - 0.0125f}, rng.Range(-0.02f, 0.02f),
                      rng.Range(-0.02f, 0.02f), rng.Range(-0.015f, 0.015f));
                Stone(cB, ax, az, {HalfPath() - 0.02f, 0.5f * thick, 0.5f * lenB - 0.0125f}, rng.Range(-0.05f, 0.05f),
                      rng.Range(-0.04f, 0.04f), rng.Range(-0.03f, 0.03f));
                ++crackedSlabs;
            }
            else
            {
                V3 c = bl.xf.Point({ex + rng.Range(-0.02f, 0.02f), t - 0.5f * thick, zc});
                Stone(c, ax, az, {HalfPath() - 0.01f, 0.5f * thick, 0.5f * sl - 0.0125f}, rng.Range(-0.015f, 0.015f),
                      rng.Range(-0.012f, 0.012f), rng.Range(-0.012f, 0.012f));
            }
        }
    }

    void Paths()
    {
        Rng rng(seed_ ^ 0x9a7full);
        const float vw = p_.vergeWidth;
        for (size_t bi = 0; bi < blocks_.size(); ++bi)
            for (float ex : blocks_[bi].entranceX)
            {
                if (st_ && bi == 0) continue;   // street mode: cast paths from the street plan
                const BlockInfo& bl = blocks_[bi];
                SlabRun(bl, rng, ex, -p_.stepsFront, -vw + 0.08f, p_.vergeRaise + 0.035f);
                SlabRun(bl, rng, ex, -vw - 0.08f, -vw - p_.pathReach, 0.035f);
            }
    }

    // ------------------------------------------------------------------ drains
    void Drains()
    {
        Rng rng(seed_ ^ 0xd4a1ull);
        for (const V3& d : drainPos_)
        {
            const float yaw = d.y;
            const V3 ax{std::cos(yaw), 0, std::sin(yaw)}, az{-ax.z, 0, ax.x};
            const float gy = BaseHeight(d.x, d.z); // bottom of the dip
            b_.material = MAT_RUST_METAL;
            b_.seed = rng.Uniform();
            const float hx = 0.36f, hz = 0.26f, rim = 0.04f, top = gy + 0.022f, h = 0.03f;
            const V3 c{d.x, top - 0.5f * h, d.z};
            // Frame (four bars) and the grating bars between them.
            Stone(c + az * (hz - rim * 0.5f), ax, az, {hx, 0.5f * h, rim * 0.5f}, 0, 0, 0);
            Stone(c - az * (hz - rim * 0.5f), ax, az, {hx, 0.5f * h, rim * 0.5f}, 0, 0, 0);
            Stone(c + ax * (hx - rim * 0.5f), ax, az, {rim * 0.5f, 0.5f * h, hz - rim}, 0, 0, 0);
            Stone(c - ax * (hx - rim * 0.5f), ax, az, {rim * 0.5f, 0.5f * h, hz - rim}, 0, 0, 0);
            const int bars = 6;
            for (int k = 0; k < bars; ++k)
            {
                float u = -hx + rim + (2 * (hx - rim)) * (static_cast<float>(k) + 0.5f) / static_cast<float>(bars);
                Stone(c + ax * u - V3{0, 0.004f, 0}, ax, az, {0.012f, 0.5f * h - 0.004f, hz - rim}, 0, 0, 0);
            }
            // Dark pit floor under the grating.
            b_.material = MAT_ASPHALT;
            b_.seed = 0.02f;
            Stone({d.x, gy - 0.16f, d.z}, ax, az, {hx - rim, 0.04f, hz - rim}, 0, 0, 0);
            ++drains;
        }
    }
};

} // namespace

bool SiteBlocked(const ScenerySite& site, float x, float z, float margin)
{
    for (const Footprint& f : site.footprints)
        if (InArea(f.area, x, z, margin)) return true;
    for (const Area& p : site.paths)
        if (InArea(p, x, z, margin)) return true;
    if (site.square.x1 > site.square.x0 && InArea(site.square, x, z, margin)) return true;
    for (const ScenerySite::Walkway& w : site.walkways)
        for (size_t i = 1; i < w.pts.size(); ++i)
        {
            const float ax = w.pts[i - 1].x, az = w.pts[i - 1].z, dx = w.pts[i].x - ax, dz = w.pts[i].z - az;
            const float l2 = dx * dx + dz * dz;
            const float t = l2 > 1e-6f ? std::clamp(((x - ax) * dx + (z - az) * dz) / l2, 0.0f, 1.0f) : 0.0f;
            const float ex = x - (ax + t * dx), ez = z - (az + t * dz);
            const float r = 0.5f * w.width + margin;
            if (ex * ex + ez * ez < r * r) return true;
        }
    return false;
}

ScenerySite ComputeSite(const Config& cfg, const std::vector<BlockInfo>& blocks)
{
    const SiteParams p = ReadParams(cfg);
    ScenerySite site;
    float3 pg = cfg.Vec3("scenery", "playground", {-14, 0, -26});
    site.playground = {pg.x, 0.0f, pg.z};
    site.groundY = 0;

    Area all{1e30f, 1e30f, -1e30f, -1e30f};
    // Street mode: the main block's front verge, entrance paths and drive lane come from the street plan.
    const bool street = cfg.Int("street", "enabled", 1) != 0 && !blocks.empty();
    size_t mainVerge = 0, mainPathsBegin = 0, mainPathsEnd = 0;
    for (const BlockInfo& bl : blocks)
    {
        const bool isMain = &bl == &blocks[0];
        const float hl = bl.length * 0.5f, D = bl.depth, vw = p.vergeWidth;
        Footprint f;
        f.area = LocalArea(bl.xf, -hl, hl, 0, D);
        f.courtyardDir = Normalize(bl.xf.Dir({0, 0, -1}));
        f.roofY = bl.roofY;
        site.footprints.push_back(f);
        all = {std::min(all.x0, f.area.x0), std::min(all.z0, f.area.z0), std::max(all.x1, f.area.x1), std::max(all.z1, f.area.z1)};

        if (isMain) mainVerge = site.verges.size();
        site.verges.push_back(LocalArea(bl.xf, -hl, hl, -vw, 0));
        site.verges.push_back(LocalArea(bl.xf, -hl, hl, D, D + vw));
        if (isMain) mainPathsBegin = site.paths.size();
        for (float ex : bl.entranceX)
        {
            site.entrances.push_back(bl.xf.Point({ex, 0, 0.08f}));
            site.paths.push_back(LocalArea(bl.xf, ex - 0.5f * p.pathWidth, ex + 0.5f * p.pathWidth, -(vw + p.pathReach), 0));
        }
        if (isMain) mainPathsEnd = site.paths.size();
        // The courtyard drive lane in front of each block (asphalt; keeps trees and props off it).
        if (!(street && isMain)) site.paths.push_back(LocalArea(bl.xf, -hl - 6.0f, hl + 6.0f, -(vw + 6.5f), -(vw + 0.6f)));
    }
    if (blocks.empty()) all = {-30, -30, 30, 30};

    // Asphalt: courtyard_size centred between the blocks (x, z); optional explicit centre.
    float2 size = cfg.Vec2("scenery", "courtyard_size", {140, 160});
    float2 centre{0.5f * (all.x0 + all.x1), 0.5f * (all.z0 + all.z1)};
    if (cfg.Has("scenery", "courtyard_center")) centre = cfg.Vec2("scenery", "courtyard_center", centre);
    site.courtyard = {centre.x - size.x * 0.5f, centre.y - size.y * 0.5f, centre.x + size.x * 0.5f, centre.y + size.y * 0.5f};

    // The street plan (street.h): needs the ground extent, adds its hard areas before the camera corridors.
    std::shared_ptr<StreetPlan> plan;
    if (street)
    {
        const Area ground{site.courtyard.x0 - p.groundMargin, site.courtyard.z0 - p.groundMargin, site.courtyard.x1 + p.groundMargin,
                          site.courtyard.z1 + p.groundMargin};
        plan = PlanStreet(cfg, blocks, ground);
        if (plan->enabled)
        {
            site.verges[mainVerge] = plan->frontLawn;
            const BlockInfo& bl = blocks[0];
            const float out = bl.xf.t.z - plan->frontLawn.z0;   // facade -> frontage sidewalk
            for (size_t i = mainPathsBegin; i < mainPathsEnd; ++i)
            {
                const float ex = bl.entranceX[i - mainPathsBegin];
                site.paths[i] = LocalArea(bl.xf, ex - 0.5f * p.pathWidth, ex + 0.5f * p.pathWidth, -out, 0);
            }
            for (const Area& a : plan->hardAreas) site.paths.push_back(a);
        }
        else
            plan.reset();
    }

    // Camera corridors from [scenery] keep_clear (x0, z0, x1, z1 per rectangle): treated like paths so trees
    // and props stay out of the Director's shots.
    std::vector<float> kc = cfg.List("scenery", "keep_clear");
    for (size_t i = 0; i + 3 < kc.size(); i += 4)
        site.paths.push_back({std::min(kc[i], kc[i + 2]), std::min(kc[i + 1], kc[i + 3]), std::max(kc[i], kc[i + 2]),
                              std::max(kc[i + 1], kc[i + 3])});
    PlanSquare(cfg, blocks, site);
    if (plan)
    {
        FinishStreetPlan(cfg, blocks, site, *plan);
        // Snow stores keep trees, props and life off too (inserted before the keep_clear corridors).
        const size_t corridors = kc.size() / 4;
        std::vector<Area> stores;
        for (const StreetPlan::Pile& pl : plan->snow)
        {
            const float r = 0.5f * pl.width;
            stores.push_back({std::min(pl.a.x, pl.b.x) - r, std::min(pl.a.z, pl.b.z) - r, std::max(pl.a.x, pl.b.x) + r,
                              std::max(pl.a.z, pl.b.z) + r});
        }
        site.paths.insert(site.paths.end() - static_cast<std::ptrdiff_t>(std::min(corridors, site.paths.size())), stores.begin(),
                          stores.end());
        // Courtyard life parks in the marked bays (the first bay is kept free: the car route ends there) and
        // builds the bin enclosure on the pad.
        for (size_t i = 1; i < plan->bays.size(); ++i)
        {
            const StreetPlan::Bay& bay = plan->bays[i];
            site.parking.push_back({bay.name, bay.c, bay.yawDeg, bay.halfLen, bay.halfWid});
        }
        site.binPad.valid = plan->binPad.valid;
        site.binPad.centre = plan->binPad.c;
        site.binPad.yawDeg = plan->binPad.yawDeg;
        site.street = plan;
    }
    return site;
}

void BuildScenery(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene,
                  std::vector<CarBuild>* cars)
{
    b.xf = Xform{};
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    b.uvOrigin = {};
    b.uOff = b.vOff = 0;
    b.maxCell = 0.75f;
    const size_t v0 = scene.mesh.vertices.size();

    ScenerySite site = ComputeSite(cfg, blocks);

    Ground g(cfg, blocks, site, b);
    g.Run();
    const size_t groundVerts = scene.mesh.vertices.size() - v0;
    site.groundAt = [&g](float x, float z) { return g.SurfaceY(x, z); };

    if (!blocks.empty())
    {
        const BlockInfo& m = blocks[0];
        SceneGeometry::Marker mk;
        mk.name = "block_center";
        V3 c = m.xf.Point({0, 0.5f * (m.roofY - m.xf.t.y), 0});
        V3 n = Normalize(m.xf.Dir({0, 0, -1}));
        mk.pos = {c.x, c.y, c.z};
        mk.normal = {n.x, n.y, n.z};
        scene.markers.push_back(mk);
    }

    auto resetBuilder = [&b] {
        b.xf = Xform{};
        b.flags = 0;
        b.panel = nullptr;
        b.facade = false;
        b.uOff = b.vOff = 0;
        b.maxCell = 0.75f;
    };
    resetBuilder();
    // The street before everything else on the ground, so props and life see its curbs, porch and snow.
    BuildStreet(cfg, site, b, scene, site.groundAt);
    resetBuilder();
    BuildSquare(cfg, site, b, scene);
    resetBuilder();
    BuildStatue(cfg, site, b, scene);
    resetBuilder();
    BuildTrees(cfg, site, b, scene);
    b.xf = Xform{};
    b.flags = 0;
    b.panel = nullptr;
    b.facade = false;
    b.uOff = b.vOff = 0;
    b.maxCell = 0.75f;
    BuildProps(cfg, site, b, scene);
    resetBuilder();
    std::vector<CarBuild> parked;   // the snow bake needs the parked cars even when the caller does not
    BuildCourtyardLife(cfg, site, b, scene, nullptr, cars ? cars : &parked);
    // The ground's snow from its causes, once everything on the ground exists (street_snow.h).
    BakeGroundSnow(site, blocks, cars ? *cars : parked, v0, scene);

    // extra.x = height above ground; the ground sits at y = 0.
    for (size_t i = v0; i < scene.mesh.vertices.size(); ++i)
        scene.mesh.vertices[i].extra.x = scene.mesh.vertices[i].pos.y - site.groundY;

    std::printf("[scenery] ground %zu verts / %zu tris (skirts %zu tris, %.1f m, %.2f m^2), %zu curb stones (%zu broken), "
                "%zu path slabs (%zu cracked), %zu drains; scenery total %zu verts\n",
                groundVerts, g.groundTris, g.skirtTris, g.skirtLength, g.skirtArea, g.curbStones, g.brokenCurbs, g.pathSlabs,
                g.crackedSlabs, g.drains, scene.mesh.vertices.size() - v0);
}

} // namespace sw::geo

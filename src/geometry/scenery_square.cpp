// scenery_square.cpp - the neighbourhood square and the footpath network (square agent).
//
// PlanSquare (layout only, runs at the end of ComputeSite) fills site.square / squareCentre / walkways.
// BuildSquare emits the geometry: a field of 1 x 1 m concrete slabs on a dirt bed (some missing, tilted or
// cracked), a concrete curb edging, a ring of trampled dead lawn around it, two low concrete steps and a
// cast apron around the statue zone (a clear circle is left for the plinth), four flower beds with concrete
// curbs and dead stalks, five benches facing the statue (two broken), slab walkways, and worn earth
// shortcuts. Everything sits on top of the ground (y = 0); nothing is cut into it.
//
// Layout logic (see docs/agent-reports/resumed-scenery.md):
//   - each entrance gets a short spur straight out from its door, across the drive lane;
//   - the courtyard-side spurs meet a straight "spine" walk that runs parallel to the block, from the west
//     edge of the courtyard to the square's north side (Soviet plans: a walk parallel to the facade, beyond
//     the drive lane);
//   - the entrance that faces the square runs straight to its north edge (the axial approach);
//   - the far block's entrances face away: their spurs meet a collector that swings round the block ends and
//     reaches the square from the east;
//   - the square links to the garages (south-west), the south edge, the east edge, the playground (via the
//     spine and a playground spur that runs on to the drive lane);
//   - worn desire lines cut the corners the planners left: playground -> square straight across, the
//     playground straight from the nearest door, and the corner of the east approach.
#include "geometry/scenery_parts.h"
#include "geometry/street_snow.h"
#include <algorithm>
#include <cmath>

namespace sw::geo {

namespace {

bool InRect(const Area& a, float x, float z, float m = 0.0f)
{
    return x > a.x0 - m && x < a.x1 + m && z > a.z0 - m && z < a.z1 + m;
}

// Squared distance from (x, z) to segment a-b (horizontal).
float SegDist2(V3 a, V3 b, float x, float z)
{
    const float dx = b.x - a.x, dz = b.z - a.z, l2 = dx * dx + dz * dz;
    const float t = l2 > 1e-6f ? Clamp(((x - a.x) * dx + (z - a.z) * dz) / l2, 0.0f, 1.0f) : 0.0f;
    const float ex = x - (a.x + t * dx), ez = z - (a.z + t * dz);
    return ex * ex + ez * ez;
}

float WalkDist(const ScenerySite::Walkway& w, float x, float z)
{
    float d2 = 1e30f;
    for (size_t i = 1; i < w.pts.size(); ++i) d2 = std::min(d2, SegDist2(w.pts[i - 1], w.pts[i], x, z));
    return std::sqrt(d2);
}

// The site.paths that are entrance footpaths / drive lanes (asphalt and slabs already built by the ground
// agent), i.e. not the [scenery] keep_clear camera corridors appended after them.
std::vector<Area> BuiltPaths(const Config& cfg, const ScenerySite& site)
{
    const size_t corridors = cfg.List("scenery", "keep_clear").size() / 4;
    std::vector<Area> out(site.paths.begin(), site.paths.end() - static_cast<std::ptrdiff_t>(std::min(corridors, site.paths.size())));
    return out;
}

const Footprint* FootprintOf(const ScenerySite& site, V3 e)
{
    const Footprint* best = nullptr;
    float bd = 1e30f;
    for (const Footprint& f : site.footprints)
    {
        const float dx = std::max({f.area.x0 - e.x, 0.0f, e.x - f.area.x1});
        const float dz = std::max({f.area.z0 - e.z, 0.0f, e.z - f.area.z1});
        const float d = dx * dx + dz * dz;
        if (d < bd) bd = d, best = &f;
    }
    return best;
}

Area PlaygroundPatch(const Config& cfg, const ScenerySite& site)
{
    const float2 ps = cfg.Vec2("scenery", "playground_size", {14, 10});
    return {site.playground.x - 0.5f * ps.x, site.playground.z - 0.5f * ps.y, site.playground.x + 0.5f * ps.x,
            site.playground.z + 0.5f * ps.y};
}

} // namespace

// ------------------------------------------------------------------------------------------- layout
void PlanSquare(const Config& cfg, const std::vector<BlockInfo>&, ScenerySite& site)
{
    const float3 c = cfg.Vec3("square", "centre", {26, 0, -30});
    const float2 s = cfg.Vec2("square", "size", {20, 20});
    site.squareCentre = {c.x, 0.0f, c.z};
    site.square = {c.x - 0.5f * s.x, c.z - 0.5f * s.y, c.x + 0.5f * s.x, c.z + 0.5f * s.y};
    site.walkways.clear();

    const Area sq = site.square;
    const V3 C = site.squareCentre;
    const float pw = cfg.Num("square", "path_width", 1.6f);
    const float ww = cfg.Num("square", "worn_width", 1.1f);
    const float spineZ = cfg.Num("square", "spine_z", sq.z1 + 6.5f);
    const float vw = cfg.Num("scenery", "verge_width", 3.0f);
    const float outReach = vw + 6.5f + 1.2f; // verge + drive lane + a step onto the open asphalt
    const Area cy = site.courtyard;
    const Area play = PlaygroundPatch(cfg, site);

    auto add = [&](std::vector<V3> pts, float w, bool worn) {
        ScenerySite::Walkway wk;
        wk.pts = std::move(pts);
        wk.width = w;
        wk.worn = worn;
        site.walkways.push_back(std::move(wk));
    };

    // Entrance spurs. Doors on the side facing the square (-Z courtyard) feed the spine or the square;
    // doors facing away feed the far collector.
    float spineWest = cy.x0 + 1.0f;
    std::vector<V3> farDoors;
    const Footprint* farFoot = nullptr;
    const Footprint* mainFoot = site.footprints.empty() ? nullptr : &site.footprints[0];
    V3 nearPlayDoor{1e30f, 0, 0};
    for (const V3& e : site.entrances)
    {
        const Footprint* f = FootprintOf(site, e);
        if (!f) continue;
        const V3 d = f->courtyardDir;
        const V3 start = e + d * 1.0f; // just clear of the facade (the door is recessed into the footprint)
        if (d.z < -0.5f)
        {
            if (e.x > sq.x0 + 1.5f && e.x < sq.x1 - 1.5f)
                add({start, {e.x, 0, 0.5f * (e.z + sq.z1)}, {C.x + 0.4f * (e.x - C.x), 0, sq.z1 - 0.3f}}, pw, false); // axial approach
            else
                add({start, {e.x, 0, spineZ}}, pw, false);
            const float dp = std::fabs(e.x - site.playground.x);
            if (dp < std::fabs(nearPlayDoor.x - site.playground.x)) nearPlayDoor = e;
        }
        else
        {
            farDoors.push_back(e);
            farFoot = f;
            add({start, e + d * outReach}, pw, false);
        }
    }

    // The spine: west edge of the courtyard -> along the drive lane -> the square's north-west gate.
    // It crosses the keep_clear corridor in front of the middle entrances at a right angle.
    add({{spineWest, 0, spineZ}, {sq.x0 + 1.0f, 0, spineZ}, {sq.x0 + 3.0f, 0, sq.z1 - 0.3f}}, pw, false);

    // Far collector: along the far block's outer drive lane, round its east end, down past the main block's
    // east end, and into the east approach of the square.
    const float eastX = mainFoot ? mainFoot->area.x1 + 8.0f : sq.x1 + 8.0f;
    if (farFoot && !farDoors.empty())
    {
        float xmin = 1e30f, zc = 0;
        for (const V3& e : farDoors)
        {
            xmin = std::min(xmin, e.x);
            zc = (e + farFoot->courtyardDir * outReach).z;
        }
        const float fx = farFoot->area.x1 + 8.0f;
        const float backZ = farFoot->courtyardDir.z > 0 ? farFoot->area.z0 - vw - 2.0f : farFoot->area.z1 + vw + 2.0f;
        std::vector<V3> pts{{xmin, 0, zc}, {fx, 0, zc}, {fx, 0, backZ}};
        if (mainFoot) pts.push_back({eastX, 0, mainFoot->area.z1 + vw + 2.0f});
        pts.push_back({eastX, 0, sq.z1 + 4.0f});
        pts.push_back({eastX, 0, C.z + 0.5f});
        add(pts, pw, false);
    }

    // Square -> east edge of the courtyard.
    add({{sq.x1 + 0.3f, 0, C.z}, {0.5f * (sq.x1 + cy.x1) + 4.0f, 0, C.z + 1.5f}, {cy.x1 - 0.5f, 0, C.z + 3.0f}}, pw, false);
    // Square -> south edge, staying west of the establishing-shot corridor.
    add({{C.x, 0, sq.z0 + 0.3f}, {C.x - 1.5f, 0, sq.z0 - 12.0f}, {C.x - 3.0f, 0, cy.z0 + 0.5f}}, pw, false);
    // Square -> garages: out of the south-west corner, behind the corridor's end, to the east end of the row.
    add({{sq.x0 + 3.0f, 0, sq.z0 + 0.3f}, {sq.x0 + 1.0f, 0, sq.z0 - 4.2f}, {sq.x0 - 15.0f, 0, sq.z0 - 4.5f}}, pw, false);
    // Playground -> spine -> drive lane (north edge of the playground).
    {
        const float x = site.playground.x + 1.0f;
        const float laneZ = mainFoot ? mainFoot->area.z0 - vw - 6.4f : spineZ + 4.0f;
        add({{x, 0, play.z1 + 0.2f}, {x, 0, laneZ}}, pw, false);
    }

    // Worn desire lines (trodden earth).
    // 1. playground -> square straight across (crosses the middle keep_clear corridor at a right angle).
    add({{play.x1 + 0.3f, 0, site.playground.z}, {play.x1 + 7.0f, 0, site.playground.z - 1.6f},
         {sq.x0 - 1.0f, 0, C.z + 1.6f}, {sq.x0 + 0.2f, 0, C.z + 1.0f}},
        ww, true);
    // 2. nearest door -> playground corner, diagonally instead of the right-angled paved route.
    if (nearPlayDoor.x < 1e29f && mainFoot)
    {
        const float laneZ = mainFoot->area.z0 - vw - 6.4f;
        add({{nearPlayDoor.x, 0, laneZ}, {0.5f * (nearPlayDoor.x + play.x1 - 1.0f) + 0.4f, 0, 0.5f * (laneZ + play.z1)},
             {play.x1 - 1.0f, 0, play.z1 + 0.2f}},
            ww, true);
    }
    // 3. the east approach's corner, cut diagonally to the square's north-east.
    if (farFoot)
        add({{eastX, 0, sq.z1 + 5.5f}, {0.5f * (eastX + sq.x1) + 0.5f, 0, sq.z1 + 2.2f}, {sq.x1 - 2.5f, 0, sq.z1 - 0.2f}}, ww, true);
}

// ------------------------------------------------------------------------------------------- geometry
namespace {

struct SquareParams
{
    float slab = 1.0f;          // slab pitch (m)
    float joint = 0.025f;       // gap between slabs (dirt shows)
    float slabTop = 0.04f;      // slab top above y = 0
    float bedY = 0.027f;        // dirt bed / dead lawn surface
    float stepOuter = 6.0f;     // lower step outer radius
    float stepMid = 4.8f;       // upper step outer radius
    float clearR = 3.6f;        // inner edge of the upper step (statue plinth zone inside)
    float apronR = 7.5f;        // cast concrete apron around the steps
    float step = 0.14f;         // riser height
    float lawn = 3.0f;          // dead lawn ring around the paving
    float missing = 0.04f, tilted = 0.06f, cracked = 0.07f;
};

class Square
{
public:
    Square(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene)
        : cfg_(cfg), site_(site), b_(b), scene_(scene),
          rng_(static_cast<uint64_t>(cfg.Int("square", "seed", 1967))), built_(BuiltPaths(cfg, site)),
          play_(PlaygroundPatch(cfg, site))
    {
        p_.missing = cfg.Num("square", "missing_slabs", p_.missing);
        p_.tilted = cfg.Num("square", "tilted_slabs", p_.tilted);
        p_.cracked = cfg.Num("square", "cracked_slabs", p_.cracked);
        p_.clearR = cfg.Num("square", "clear_radius", 3.5f) + 0.1f;
        seedBase_ = static_cast<uint64_t>(cfg.Int("square", "seed", 1967));
    }

    void Run()
    {
        if (!(site_.square.x1 > site_.square.x0)) return;
        b_.xf = Xform{};
        b_.maxCell = 4.0f;
        Paving();
        Edging();
        Lawn();
        Steps();
        Beds();
        Benches();
        Walkways();
        b_.xf = Xform{};
        b_.maxCell = 0.75f;

        SceneGeometry::Marker mk;
        mk.name = "square";
        mk.pos = {site_.squareCentre.x, 0.0f, site_.squareCentre.z};
        mk.normal = {0, 1, 0};
        scene_.markers.push_back(mk);
    }

private:
    const Config& cfg_;
    const ScenerySite& site_;
    MeshBuilder& b_;
    SceneGeometry& scene_;
    Rng rng_;
    std::vector<Area> built_;
    Area play_;
    SquareParams p_;
    uint64_t seedBase_ = 0;

    // ---- helpers
    float R(float x, float z) const
    {
        const float dx = x - site_.squareCentre.x, dz = z - site_.squareCentre.z;
        return std::sqrt(dx * dx + dz * dz);
    }
    bool InFoot(float x, float z, float m) const
    {
        for (const Footprint& f : site_.footprints)
            if (InRect(f.area, x, z, m)) return true;
        return false;
    }
    bool OnBuilt(float x, float z, float m) const
    {
        for (const Area& a : built_)
            if (InRect(a, x, z, m)) return true;
        return false;
    }
    bool NearWalk(float x, float z, float extra, size_t before = static_cast<size_t>(-1), bool pavedOnly = false) const
    {
        for (size_t i = 0; i < site_.walkways.size() && i < before; ++i)
        {
            const auto& w = site_.walkways[i];
            if (pavedOnly && w.worn) continue;
            if (WalkDist(w, x, z) < 0.5f * w.width + extra) return true;
        }
        return false;
    }

    // Horizontal slab: centre (x, z), unit axis u along the slab, half sizes, top height, tilt (radians)
    // about the local axes. Bottom sits below the ground so it never floats.
    void Slab(float x, float z, V3 u, float hu, float hv, float top, float tiltU, float tiltV)
    {
        V3 ax = u, ay{0, 1, 0}, az = Normalize(Cross(u, ay)); // az horizontal, perpendicular to u
        if (tiltU != 0) { ay = Rotate(ay, ax, tiltU); az = Rotate(az, ax, tiltU); }
        if (tiltV != 0) { ax = Rotate(ax, az, tiltV); ay = Rotate(ay, az, tiltV); }
        const float bottom = -0.035f, hy = 0.5f * (top - bottom);
        b_.OBox({x, bottom + hy, z}, ax, ay, az, {hu, hy, hv}, F_NY);
    }

    // One slab with the per-slab defects; returns false if it is missing.
    void DefectSlab(uint64_t key, float x, float z, V3 u, float hu, float hv, bool allowMissing)
    {
        const float r = Hash01(seedBase_, key, 1);
        const float top = p_.slabTop + 0.008f * (Hash01(seedBase_, key, 2) - 0.5f);
        b_.seed = Hash01(seedBase_, key, 3);
        if (allowMissing && r < p_.missing) return;
        if (r < p_.missing + p_.tilted)
        {
            const float a = (0.02f + 0.035f * Hash01(seedBase_, key, 4)) * (Hash01(seedBase_, key, 5) < 0.5f ? -1.f : 1.f);
            const bool aboutU = Hash01(seedBase_, key, 6) < 0.5f;
            Slab(x, z, u, hu, hv, top + 0.012f, aboutU ? a : 0.0f, aboutU ? 0.0f : a);
            return;
        }
        if (r < p_.missing + p_.tilted + p_.cracked)
        {
            // Cracked across: two pieces with a gap, the second sunk and tipped.
            const float f = 0.3f + 0.4f * Hash01(seedBase_, key, 7), g = 0.012f;
            const V3 v = Normalize(Cross(u, {0, 1, 0}));
            const float h1 = hu * f - 0.5f * g, h2 = hu * (1.0f - f) - 0.5f * g;
            const float c1 = -hu + h1, c2 = hu - h2;
            Slab(x + u.x * c1, z + u.z * c1, u, h1, hv, top, 0, 0);
            Slab(x + u.x * c2, z + u.z * c2, u, h2, hv, top - 0.009f, 0, 0.025f);
            (void)v;
            return;
        }
        Slab(x, z, u, hu, hv, top, 0, 0);
    }

    // Flat dirt rectangle (axis aligned) at height y.
    void DirtRect(float x0, float z0, float x1, float z1, float y)
    {
        b_.material = MAT_DIRT;
        b_.seed = rng_.Uniform();
        b_.Rect({x0, y, z0}, {x1, y, z1}, {0, 1, 0});
    }

    // Triangle with its own flat normal (pointing to the +Y side unless `down`).
    void Tri3(V3 a, V3 b, V3 c, V3 hint)
    {
        V3 n = Cross(b - a, c - a);
        if (Length(n) < 1e-9f) return;
        n = Normalize(n);
        if (Dot(n, hint) < 0) n = -n;
        V3 T = V3{1, 0, 0} - n * n.x;
        if (Length(T) < 1e-4f) T = V3{0, 0, 1} - n * n.z;
        T = Normalize(T);
        const V3 B = Cross(n, T);
        const uint32_t ia = b_.Emit(a, n, T, B), ib = b_.Emit(b, n, T, B), ic = b_.Emit(c, n, T, B);
        b_.Tri(ia, ib, ic, a, b, c, n);
    }

    // ---- the paved field
    void Paving()
    {
        const Area& s = site_.square;
        // The bed shows in the joints and where slabs are missing; a hole under the steps keeps the statue
        // circle empty (the upper step covers the hole's corners).
        {
            const V3 C = site_.squareCentre;
            const float h = p_.clearR + 0.05f;
            DirtRect(s.x0, s.z0, s.x1, C.z - h, p_.bedY);
            DirtRect(s.x0, C.z + h, s.x1, s.z1, p_.bedY);
            DirtRect(s.x0, C.z - h, C.x - h, C.z + h, p_.bedY);
            DirtRect(C.x + h, C.z - h, s.x1, C.z + h, p_.bedY);
        }
        b_.material = MAT_PAVING;
        const int nx = static_cast<int>(std::round((s.x1 - s.x0) / p_.slab));
        const int nz = static_cast<int>(std::round((s.z1 - s.z0) / p_.slab));
        const float px = (s.x1 - s.x0) / static_cast<float>(nx), pz = (s.z1 - s.z0) / static_cast<float>(nz);
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i)
            {
                const float x0 = s.x0 + px * static_cast<float>(i), z0 = s.z0 + pz * static_cast<float>(j);
                // Nearest point of the cell to the centre: skip cells reaching into the steps.
                const float qx = Clamp(site_.squareCentre.x, x0, x0 + px), qz = Clamp(site_.squareCentre.z, z0, z0 + pz);
                if (R(qx, qz) < p_.stepOuter) continue;
                const float cx = x0 + 0.5f * px, cz = z0 + 0.5f * pz;
                if (InFoot(cx, cz, 0.3f)) continue;
                const bool inner = R(cx, cz) < p_.apronR + 0.8f;
                b_.material = MAT_PAVING;
                DefectSlab(HashU(static_cast<uint64_t>(i), static_cast<uint64_t>(j), 11), cx, cz, {1, 0, 0},
                           0.5f * (px - p_.joint), 0.5f * (pz - p_.joint), !inner);
            }
    }

    // ---- concrete curb round the paving, broken where walkways come in
    void Edging()
    {
        const Area& s = site_.square;
        b_.material = MAT_CONCRETE;
        const float w = 0.14f, top = 0.11f, seg = 1.0f;
        auto run = [&](V3 a, V3 d, float len, V3 out) {
            const int n = static_cast<int>(std::round(len / seg));
            for (int k = 0; k < n; ++k)
            {
                const float t = (static_cast<float>(k) + 0.5f) * len / static_cast<float>(n);
                const V3 c = a + d * t + out * (0.5f * w);
                if (NearWalk(c.x, c.z, 0.15f)) continue;            // gap for a walkway
                if (Hash01(seedBase_, static_cast<uint64_t>(static_cast<int64_t>(c.x * 10)), static_cast<uint64_t>(static_cast<int64_t>(c.z * 10)), 21) < 0.05f) continue; // lost curb
                b_.seed = rng_.Uniform();
                const float h = top + 0.02f * (rng_.Uniform() - 0.5f), lean = 0.04f * (rng_.Uniform() - 0.5f);
                Slab(c.x, c.z, d, 0.5f * len / static_cast<float>(n) - 0.01f, 0.5f * w, h, lean, 0);
            }
        };
        run({s.x0 - 0.14f, 0, s.z0 - 0.14f}, {1, 0, 0}, s.x1 - s.x0 + 0.28f, {0, 0, 1});   // south (inside the corner)
        run({s.x0 - 0.14f, 0, s.z1}, {1, 0, 0}, s.x1 - s.x0 + 0.28f, {0, 0, 1});
        run({s.x0 - 0.14f, 0, s.z0}, {0, 0, 1}, s.z1 - s.z0, {1, 0, 0});
        run({s.x1, 0, s.z0}, {0, 0, 1}, s.z1 - s.z0, {1, 0, 0});
    }

    // ---- dead lawn ring round the square: trodden where any walkway crosses it
    void Lawn()
    {
        const Area& s = site_.square;
        const float L = p_.lawn, m = 0.14f;
        const Area outer{s.x0 - m - L, s.z0 - m - L, s.x1 + m + L, s.z1 + m + L};
        const int nx = static_cast<int>(std::round(outer.x1 - outer.x0)), nz = static_cast<int>(std::round(outer.z1 - outer.z0));
        const float cx = (outer.x1 - outer.x0) / static_cast<float>(nx), cz = (outer.z1 - outer.z0) / static_cast<float>(nz);
        b_.maxCell = 2.0f;
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i)
            {
                const float x0 = outer.x0 + cx * static_cast<float>(i), z0 = outer.z0 + cz * static_cast<float>(j);
                const float x1 = x0 + cx, z1 = z0 + cz, mx = 0.5f * (x0 + x1), mz = 0.5f * (z0 + z1);
                if (InRect(s, mx, mz, m + 0.05f)) continue;
                const bool edge = i == 0 || j == 0 || i == nx - 1 || j == nz - 1;
                if (edge && Hash01(seedBase_, static_cast<uint64_t>(i), static_cast<uint64_t>(j), 31) < 0.35f) continue; // ragged
                if (NearWalk(mx, mz, 0.45f) || InFoot(mx, mz, 0.5f) || OnBuilt(mx, mz, 0.1f)) continue;
                DirtRect(x0, z0, x1, z1, p_.bedY + 0.004f * Hash01(seedBase_, static_cast<uint64_t>(i), static_cast<uint64_t>(j), 32));
            }
        b_.maxCell = 4.0f;
    }

    // ---- two low concrete steps and the apron; the circle inside clearR stays empty for the plinth
    void Ring(float r0, float r1, float bottom, float top, int n, bool innerWall, bool outerWall, float jitter, uint64_t salt)
    {
        const V3 C = site_.squareCentre;
        const float k = 1.0f / std::cos(kPi / static_cast<float>(n)); // chords stay outside r0
        for (int i = 0; i < n; ++i)
        {
            const float a0 = 2 * kPi * static_cast<float>(i) / static_cast<float>(n), a1 = 2 * kPi * static_cast<float>(i + 1) / static_cast<float>(n);
            const float h = top + jitter * (Hash01(seedBase_, salt, static_cast<uint64_t>(i)) - 0.5f);
            const V3 d0{std::cos(a0), 0, std::sin(a0)}, d1{std::cos(a1), 0, std::sin(a1)};
            const V3 c{C.x, 0, C.z};
            const V3 i0 = c + d0 * (r0 * k), i1 = c + d1 * (r0 * k), o0 = c + d0 * r1, o1 = c + d1 * r1;
            auto Y = [](V3 p, float y) { return V3{p.x, y, p.z}; };
            b_.seed = Hash01(seedBase_, salt, static_cast<uint64_t>(i), 2);
            b_.Quad(Y(i0, h), Y(o0, h), Y(o1, h), Y(i1, h), {0, 1, 0});
            if (outerWall) b_.Quad(Y(o0, bottom), Y(o1, bottom), Y(o1, h), Y(o0, h), Normalize(d0 + d1));
            if (innerWall) b_.Quad(Y(i0, bottom), Y(i1, bottom), Y(i1, h), Y(i0, h), -Normalize(d0 + d1));
            // Radial ends so a segment set lower than its neighbour still reads as a solid block.
            b_.Quad(Y(i0, bottom), Y(o0, bottom), Y(o0, h), Y(i0, h), Normalize(Cross({0, 1, 0}, d0)));
            b_.Quad(Y(i1, bottom), Y(o1, bottom), Y(o1, h), Y(i1, h), Normalize(Cross({0, 1, 0}, d1)) * -1.0f);
        }
    }

    void Steps()
    {
        b_.material = MAT_CONCRETE;
        Ring(p_.stepOuter, p_.apronR, -0.035f, 0.052f, 32, false, true, 0.01f, 41);     // cast apron
        Ring(p_.stepMid, p_.stepOuter, -0.035f, 0.052f + p_.step, 28, false, true, 0.012f, 42);
        Ring(p_.clearR, p_.stepMid, -0.035f, 0.052f + 2 * p_.step, 24, true, true, 0.01f, 43);
    }

    // ---- flower beds: concrete curbs, lumpy earth, dead stalks
    void Bed(float cx, float cz, float hx, float hz, uint64_t salt)
    {
        const float t = 0.12f, top = 0.30f, bottom = -0.035f;
        b_.material = MAT_CONCRETE;
        b_.seed = Hash01(seedBase_, salt, 1);
        const float lean = 0.03f * (Hash01(seedBase_, salt, 2) - 0.5f);
        Slab(cx, cz - hz + 0.5f * t, {1, 0, 0}, hx, 0.5f * t, top, lean, 0);
        Slab(cx, cz + hz - 0.5f * t, {1, 0, 0}, hx, 0.5f * t, top - 0.015f, 0, 0);
        Slab(cx - hx + 0.5f * t, cz, {0, 0, 1}, hz - t, 0.5f * t, top - 0.005f, 0, 0);
        Slab(cx + hx - 0.5f * t, cz, {0, 0, 1}, hz - t, 0.5f * t, top + 0.01f, -lean, 0);
        (void)bottom;
        // Earth: a lumpy height field inside the curbs, a little below their top.
        b_.material = MAT_DIRT;
        const size_t earth0 = b_.mesh().vertices.size();
        const int n = 6;
        const float ix0 = cx - hx + t, iz0 = cz - hz + t, sx = 2 * (hx - t) / n, sz = 2 * (hz - t) / n;
        auto H = [&](int i, int j) {
            const bool rim = i == 0 || j == 0 || i == n || j == n;
            return 0.19f + (rim ? 0.0f : 0.05f * Hash01(seedBase_, salt, static_cast<uint64_t>(i), static_cast<uint64_t>(j)));
        };
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
            {
                const V3 a{ix0 + sx * static_cast<float>(i), H(i, j), iz0 + sz * static_cast<float>(j)};
                const V3 bb{a.x + sx, H(i + 1, j), a.z};
                const V3 c{a.x + sx, H(i + 1, j + 1), a.z + sz};
                const V3 d{a.x, H(i, j + 1), a.z + sz};
                b_.seed = Hash01(seedBase_, salt, static_cast<uint64_t>(i * 7 + j), 9);
                Tri3(a, bb, c, {0, 1, 0});
                Tri3(a, c, d, {0, 1, 0});
            }
        for (size_t i = earth0; i < b_.mesh().vertices.size(); ++i) b_.mesh().vertices[i].panelSize = {kBedEarth, 0.0f};
        // Dead stalks (last summer's flowers), bent and broken.
        const int stalks = 10 + static_cast<int>(8 * Hash01(seedBase_, salt, 5));
        const float oldCell = b_.maxCell;
        b_.maxCell = 2.0f;
        for (int k = 0; k < stalks; ++k)
        {
            const float x = ix0 + 0.15f + (2 * (hx - t) - 0.3f) * rng_.Uniform();
            const float z = iz0 + 0.15f + (2 * (hz - t) - 0.3f) * rng_.Uniform();
            const float h = 0.25f + 0.5f * rng_.Uniform();
            const V3 base{x, 0.2f, z};
            const V3 tip = base + Normalize(V3{rng_.Range(-0.5f, 0.5f), 1.0f, rng_.Range(-0.5f, 0.5f)}) * h;
            b_.seed = rng_.Uniform();
            b_.Pole(base, tip, 0.007f, 0.004f, 3, false, true);
            if (rng_.Chance(0.35f)) // snapped head hanging down
            {
                const V3 hang = tip + V3{rng_.Range(-0.12f, 0.12f), -0.12f, rng_.Range(-0.12f, 0.12f)};
                b_.Pole(tip, hang, 0.004f, 0.003f, 3, false, true);
            }
        }
        b_.maxCell = oldCell;
    }

    void Beds()
    {
        const V3 C = site_.squareCentre;
        const float off = cfg_.Num("square", "bed_offset", 7.6f), half = 1.5f;
        int k = 0;
        for (int sz = -1; sz <= 1; sz += 2)
            for (int sx = -1; sx <= 1; sx += 2, ++k)
                Bed(C.x + off * static_cast<float>(sx), C.z + off * static_cast<float>(sz), half, half, 100 + static_cast<uint64_t>(k));
    }

    // ---- benches: each one is its own call with its own transform (future physics body)
    // Local frame: seat along x (length 1.9 m), front (towards the statue) is -z, ground y = 0.
    // damage 0 intact, 1 missing a seat slat and a sagging back board, 2 back gone, a snapped slat, a leg tipped.
    static void Bench(MeshBuilder& b, const Xform& xf, int damage, uint64_t seed)
    {
        const Xform saved = b.xf;
        b.xf = xf;
        const float L = 0.95f;
        // Concrete end supports: a seat block and a back upright.
        b.material = MAT_CONCRETE;
        for (int side = -1; side <= 1; side += 2)
        {
            const float x = 0.78f * static_cast<float>(side);
            const float tip = (damage == 2 && side > 0) ? 0.06f : 0.0f;
            b.seed = Hash01(seed, static_cast<uint64_t>(side + 2));
            const V3 ax{1, 0, 0}, ay = Rotate({0, 1, 0}, {0, 0, 1}, tip), az{0, 0, 1};
            b.OBox({x, 0.19f, -0.02f}, ax, ay, az, {0.07f, 0.22f, 0.24f}, F_NY);          // leg
            b.OBox({x, 0.52f, 0.20f}, ax, ay, az, {0.06f, 0.24f, 0.05f}, F_NY);           // back upright
        }
        // Wooden slats.
        b.material = MAT_FRAME;
        const float seatZ[3] = {-0.18f, -0.03f, 0.12f};
        for (int k = 0; k < 3; ++k)
        {
            b.seed = Hash01(seed, 10 + static_cast<uint64_t>(k));
            if (damage == 1 && k == 1) continue; // missing
            if (damage == 2 && k == 0)
            {
                // Snapped: two halves sagging toward the break.
                const float sag = 0.08f;
                const V3 ay0 = Rotate({0, 1, 0}, {0, 0, 1}, -sag), ax0 = Rotate({1, 0, 0}, {0, 0, 1}, -sag);
                const V3 ay1 = Rotate({0, 1, 0}, {0, 0, 1}, sag), ax1 = Rotate({1, 0, 0}, {0, 0, 1}, sag);
                b.OBox({-0.47f, 0.42f, seatZ[k]}, ax0, ay0, {0, 0, 1}, {0.47f, 0.02f, 0.06f});
                b.OBox({0.47f, 0.42f, seatZ[k]}, ax1, ay1, {0, 0, 1}, {0.47f, 0.02f, 0.06f});
                continue;
            }
            b.OBox({0, 0.435f, seatZ[k]}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {L, 0.02f, 0.06f});
        }
        if (damage != 2)
        {
            const float backY[2] = {0.60f, 0.74f};
            for (int k = 0; k < 2; ++k)
            {
                b.seed = Hash01(seed, 20 + static_cast<uint64_t>(k));
                if (damage == 1 && k == 0)
                {
                    // One end came off its bolt and dropped.
                    const float a = 0.16f;
                    const V3 ax = Rotate({1, 0, 0}, {0, 0, 1}, a), ay = Rotate({0, 1, 0}, {0, 0, 1}, a);
                    b.OBox({0.0f, backY[k] - 0.0f, 0.14f}, ax, ay, {0, 0, 1}, {L * 0.97f, 0.055f, 0.016f});
                    continue;
                }
                b.OBox({0, backY[k], 0.14f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {L, 0.055f, 0.016f});
            }
        }
        // Rusty bolts / strap under the seat.
        b.material = MAT_RUST_METAL;
        b.seed = Hash01(seed, 30);
        b.OBox({0, 0.395f, -0.03f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.72f, 0.012f, 0.02f});
        b.xf = saved;
    }

    void Benches()
    {
        const V3 C = site_.squareCentre;
        const int count = std::clamp(cfg_.Int("square", "bench_count", 5), 0, 8);
        const float r = cfg_.Num("square", "bench_radius", 8.5f);
        // Slots between the axial gates and the corner beds; broken ones per [square] broken_benches.
        const float slots[8] = {22.5f, 157.5f, 202.5f, 337.5f, 112.5f, 247.5f, 67.5f, 292.5f};
        const std::vector<float> broken = cfg_.List("square", "broken_benches");
        for (int i = 0; i < count; ++i)
        {
            const float a = (slots[i] + 6.0f * (Hash01(seedBase_, 50, static_cast<uint64_t>(i)) - 0.5f)) * (kPi / 180.0f);
            const V3 pos{C.x + r * std::cos(a), 0, C.z + r * std::sin(a)};
            const V3 u = Normalize(C - pos); // towards the statue
            const float yaw = std::atan2(-u.x, -u.z) * (180.0f / kPi) + 4.0f * (Hash01(seedBase_, 51, static_cast<uint64_t>(i)) - 0.5f);
            int damage = 0;
            for (size_t k = 0; k < broken.size(); ++k)
                if (static_cast<int>(broken[k]) == i) damage = 1 + static_cast<int>(k % 2);
            Bench(b_, Xform::RotY(yaw, pos), damage, HashU(seedBase_, 60, static_cast<uint64_t>(i)));
        }
    }

    // ---- walkways
    void Walkways()
    {
        for (size_t w = 0; w < site_.walkways.size(); ++w)
        {
            const auto& wk = site_.walkways[w];
            if (wk.worn) Worn(w); else Paved(w);
        }
    }

    bool SkipGround(float x, float z, float m) const
    {
        return InFoot(x, z, 0.3f + m) || OnBuilt(x, z, m) || InRect(site_.square, x, z, 0.15f + m) || InRect(play_, x, z, m);
    }

    int pavedLegs_ = 0;
    void Paved(size_t w)
    {
        const auto& wk = site_.walkways[w];
        const bool cast = (w % 3) == 2;               // some walks are long cast concrete slabs
        const float pitch = cast ? 2.0f : 1.0f;
        const int across = cast ? 1 : std::max(1, static_cast<int>(std::round(wk.width / 0.8f)));
        const float hv = 0.5f * wk.width / static_cast<float>(across);
        for (size_t s = 1; s < wk.pts.size(); ++s)
        {
            const V3 a = wk.pts[s - 1], bb = wk.pts[s];
            V3 d = bb - a;
            d.y = 0;
            const float len = Length(d);
            if (len < 0.2f) continue;
            const V3 u = d * (1.0f / len), v{-u.z, 0, u.x};
            // Beds overlap at bends and where walks cross: every leg of every walk lies 1 mm above the last, so one is on
            // top (all stay under the slabs).
            const float bedLift = p_.bedY + 0.001f * static_cast<float>(pavedLegs_++ % 8);
            const int rows = std::max(1, static_cast<int>(std::round(len / pitch)));
            const float pl = len / static_cast<float>(rows);
            for (int r = 0; r < rows; ++r)
            {
                const V3 rc = a + u * ((static_cast<float>(r) + 0.5f) * pl);
                if (SkipGround(rc.x, rc.z, 0.0f) || NearWalk(rc.x, rc.z, 0.1f, w, true)) continue;
                // dirt bed under the row
                b_.material = MAT_DIRT;
                b_.seed = Hash01(seedBase_, w, s, static_cast<uint64_t>(r));
                const float hb = 0.5f * wk.width + 0.08f, hl = 0.5f * pl;
                const V3 y{0, bedLift, 0};
                b_.Quad(rc - u * hl - v * hb + y, rc + u * hl - v * hb + y, rc + u * hl + v * hb + y, rc - u * hl + v * hb + y, {0, 1, 0});
                b_.material = cast ? MAT_CONCRETE : MAT_PAVING;
                for (int k = 0; k < across; ++k)
                {
                    const float off = -0.5f * wk.width + hv * (2 * static_cast<float>(k) + 1);
                    const V3 c = rc + v * off;
                    if (SkipGround(c.x, c.z, 0.0f)) continue;
                    DefectSlab(HashU(w, s, static_cast<uint64_t>(r), static_cast<uint64_t>(k), 77), c.x, c.z, u, 0.5f * pl - 0.015f,
                               hv - 0.015f, true);
                }
            }
        }
    }

    // Trodden earth: a shallow trough with ragged, uneven edges, broken where it meets slabs or asphalt lanes.
    void Worn(size_t w)
    {
        const auto& wk = site_.walkways[w];
        b_.material = MAT_DIRT;
        const float hw = 0.5f * wk.width;
        struct Sec { V3 p[5]; bool ok; };
        std::vector<Sec> secs;
        for (size_t s = 1; s < wk.pts.size(); ++s)
        {
            const V3 a = wk.pts[s - 1], bb = wk.pts[s];
            const float len = Length(bb - a);
            const int n = std::max(1, static_cast<int>(std::ceil(len / 0.5f)));
            const V3 u = Normalize(bb - a), v{-u.z, 0, u.x};
            for (int i = (s == 1 ? 0 : 1); i <= n; ++i)
            {
                const V3 c = Lerp(a, bb, static_cast<float>(i) / static_cast<float>(n));
                const uint64_t key = HashU(w, s, static_cast<uint64_t>(i));
                const float eL = 0.75f + 0.45f * Hash01(seedBase_, key, 1), eR = 0.75f + 0.45f * Hash01(seedBase_, key, 2);
                const float wob = 0.12f * (Hash01(seedBase_, key, 3) - 0.5f);
                Sec sec;
                const float offs[5] = {-hw * eL, -hw * 0.4f, wob, hw * 0.4f, hw * eR};
                const float ys[5] = {0.034f, 0.024f, 0.020f + 0.004f * Hash01(seedBase_, key, 4), 0.024f, 0.034f};
                for (int k = 0; k < 5; ++k) sec.p[k] = c + v * offs[k] + V3{0, ys[k], 0};
                sec.ok = !SkipGround(c.x, c.z, 0.2f) && !NearWalk(c.x, c.z, 0.2f, static_cast<size_t>(-1), true);
                secs.push_back(sec);
            }
        }
        for (size_t i = 1; i < secs.size(); ++i)
        {
            if (!secs[i - 1].ok || !secs[i].ok) continue;
            b_.seed = Hash01(seedBase_, w, i, 5);
            for (int k = 0; k < 4; ++k)
            {
                Tri3(secs[i - 1].p[k], secs[i].p[k], secs[i].p[k + 1], {0, 1, 0});
                Tri3(secs[i - 1].p[k], secs[i].p[k + 1], secs[i - 1].p[k + 1], {0, 1, 0});
            }
        }
    }
};

} // namespace

void BuildSquare(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene)
{
    Square sq(cfg, site, b, scene);
    sq.Run();
}

} // namespace sw::geo

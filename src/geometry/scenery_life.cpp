// scenery_life.cpp - BuildCourtyardLife: the lived-in clutter of the courtyard ([life] section).
// Owned by the courtyard-life agent.
//
// Everything is built in WORLD space (b.xf stays identity). Each loose object is emitted by its own
// function through its own Frame (yaw, pitch, roll + translation), and recorded with its vertex/index
// range so a later physics pass can turn it into a rigid body.
//
// Placement: every footprint test samples the object's rectangle (plus clearance) on a 0.25 m grid and
// rejects it when a sample is
//   - SiteBlocked-equivalent (footprints, paths, keep_clear corridors, square, walkways), EXCEPT that a
//     car may stand on a block's drive lane: the lane rectangles are recomputed from the footprints with
//     the same formula ComputeSite uses, and the site.paths entries equal to them are skipped for cars;
//   - on the playground patch ([scenery] playground_size around site.playground, +1 m);
//   - in a cell already occupied by raised geometry built before us (blocks' steps and canopies,
//     trees, lamps, benches, garages, mounds, the square's furniture), found by rasterising every
//     existing triangle that reaches above 0.16 m and starts below 2.6 m into an occupancy grid;
//   - in a cell taken by an object placed earlier here.
#include "geometry/car_model.h"
#include "geometry/hung_cloth.h"
#include "geometry/scenery_parts.h"
#include "shared/cloth_shared.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace sw::geo {
namespace {

constexpr float kDeg = kPi / 180.0f;

// ------------------------------------------------------------------ frames
// Orthonormal frame with determinant +1; local +X forward, +Y up, +Z to the side.
struct Frame
{
    V3 ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1}, t;
    V3 P(V3 p) const { return t + ax * p.x + ay * p.y + az * p.z; }
    V3 D(V3 d) const { return ax * d.x + ay * d.y + az * d.z; }
    V3 InvP(V3 p) const
    {
        const V3 d = p - t;
        return {Dot(d, ax), Dot(d, ay), Dot(d, az)};
    }
    // Child frame at local point lp: yaw about the local up (same sense as Xform::RotY), then pitch
    // about the new local Z (nose up for +), then roll about the new local X.
    Frame Child(V3 lp, float yawDeg, float pitchDeg = 0, float rollDeg = 0) const
    {
        Frame g;
        g.t = P(lp);
        g.ay = ay;
        g.ax = Rotate(ax, ay, yawDeg * kDeg);
        g.az = Rotate(az, ay, yawDeg * kDeg);
        if (pitchDeg != 0)
        {
            g.ax = Rotate(g.ax, g.az, pitchDeg * kDeg);
            g.ay = Rotate(g.ay, g.az, pitchDeg * kDeg);
        }
        if (rollDeg != 0)
        {
            g.ay = Rotate(g.ay, g.ax, rollDeg * kDeg);
            g.az = Rotate(g.az, g.ax, rollDeg * kDeg);
        }
        return g;
    }
};
Frame At(V3 pos, float yawDeg, float pitchDeg = 0, float rollDeg = 0) { return Frame{}.Child(pos, yawDeg, pitchDeg, rollDeg); }

// ------------------------------------------------------------------ shader-side colour picks
// Mirrors HashF in shaders/noise.hlsli so MAT_FRAME paint (ShadeFrame: pick < 0.5 white enamel,
// < 0.82 brown, else bare grey) can be chosen per object.
uint32_t HashU32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float ShaderHashF(float s)
{
    uint32_t u;
    std::memcpy(&u, &s, 4);
    return static_cast<float>(HashU32(u * 747796405u + 2891336453u) >> 8) * (1.0f / 16777216.0f);
}
// Yard enamel: paint brushed on by the housing office, years ago (ShadeYardEnamel, shaders/street_mat.hlsli; mirrors
// YARD_ENAMEL there). MAT_PAINTED_METAL with VF_ALBEDO_OVERRIDE (windowRect = paint, roughness) and
//   panelSize.y = YARD_ENAMEL - sheet height (m); panelSize.x = sheet width (m), 0 a small part, -1 rubber under the paint;
//   panelPos = place on the sheet from its lower left corner, on rubber along and round the strip (m); extra.y = wear 0..1 (folds, ribs, tread).
constexpr float YARD_ENAMEL = -3.0f;
enum Paint { PAINT_WHITE, PAINT_BROWN, PAINT_GREY };
float PaintSeed(Rng& rng, Paint p)
{
    for (int i = 0; i < 4000; ++i)
    {
        float s = rng.Uniform();
        float pick = ShaderHashF(s + 0.123f);
        Paint got = pick < 0.5f ? PAINT_WHITE : (pick < 0.82f ? PAINT_BROWN : PAINT_GREY);
        if (got == p) return s;
    }
    return rng.Uniform();
}

// ------------------------------------------------------------------ occupancy grid
struct Grid
{
    float x0 = 0, z0 = 0, cell = 0.25f;
    int nx = 0, nz = 0;
    std::vector<uint8_t> c;
    void Init(const Area& a, float cs)
    {
        cell = cs;
        x0 = a.x0;
        z0 = a.z0;
        nx = std::max(1, static_cast<int>(std::ceil((a.x1 - a.x0) / cs)));
        nz = std::max(1, static_cast<int>(std::ceil((a.z1 - a.z0) / cs)));
        c.assign(static_cast<size_t>(nx) * static_cast<size_t>(nz), 0);
    }
    bool Get(float x, float z) const
    {
        int i = static_cast<int>(std::floor((x - x0) / cell)), j = static_cast<int>(std::floor((z - z0) / cell));
        if (i < 0 || j < 0 || i >= nx || j >= nz) return true;
        return c[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)] != 0;
    }
    void Mark(float ax, float az, float bx, float bz)
    {
        int i0 = std::max(0, static_cast<int>(std::floor((ax - x0) / cell)));
        int i1 = std::min(nx - 1, static_cast<int>(std::floor((bx - x0) / cell)));
        int j0 = std::max(0, static_cast<int>(std::floor((az - z0) / cell)));
        int j1 = std::min(nz - 1, static_cast<int>(std::floor((bz - z0) / cell)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) c[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)] = 1;
    }
};

bool InA(const Area& a, float x, float z, float m) { return x > a.x0 - m && x < a.x1 + m && z > a.z0 - m && z < a.z1 + m; }
bool SameArea(const Area& a, const Area& b)
{
    return std::fabs(a.x0 - b.x0) < 0.05f && std::fabs(a.x1 - b.x1) < 0.05f && std::fabs(a.z0 - b.z0) < 0.05f &&
           std::fabs(a.z1 - b.z1) < 0.05f;
}

// A drive lane and the block it serves.
struct Lane
{
    Area area;
    V3 along;      // unit, long axis of the lane
    V3 toBlock;    // unit, from the lane towards its block's facade
    bool inPaths = false;
};

// ------------------------------------------------------------------ the builder
class Life
{
public:
    Life(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene,
         std::vector<CourtyardObject>* objects, std::vector<CarBuild>* cars)
        : cfg_(cfg), site_(site), b_(b), scene_(scene), objects_(objects), carBuilds_(cars),
          rng_(static_cast<uint64_t>(cfg.Int("life", "seed", 1977)))
    {
        seed_ = static_cast<uint64_t>(cfg.Int("life", "seed", 1977));
    }

    void Run()
    {
        b_.xf = Xform{};
        b_.panel = nullptr;
        b_.facade = false;
        b_.flags = 0;
        b_.maxCell = 0.75f;
        vStart_ = static_cast<uint32_t>(scene_.mesh.vertices.size());
        const size_t firstIndex = scene_.mesh.indices.size();
        Setup();
        const auto tc0 = std::chrono::steady_clock::now();
        const size_t carTri0 = scene_.mesh.indices.size();
        Cars();
        carMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tc0).count();
        carTris_ = (scene_.mesh.indices.size() - carTri0) / 3;
        BinSite();
        CarpetFrame();
        LaundryPoles();
        FrontGardens();
        TyreDecor();
        NoticeBoards();
        Kiosk();
        BikeAtRailing();
        CatCorner();
        // Undersides never take snow.
        for (size_t i = vStart_; i < scene_.mesh.vertices.size(); ++i)
            if (scene_.mesh.vertices[i].normal.y < -0.2f) scene_.mesh.vertices[i].flags |= VF_NO_SNOW;
        b_.flags = 0;
        b_.seed = 0;
        std::printf("[life] %zu objects (%d cars, %d on lanes: %zu tris, %.0f ms), %zu verts / %zu tris\n", objectCount_, cars_, laneCars_,
                    carTris_, carMs_, scene_.mesh.vertices.size() - vStart_, (scene_.mesh.indices.size() - firstIndex) / 3);
    }

private:
    const Config& cfg_;
    const ScenerySite& site_;
    MeshBuilder& b_;
    SceneGeometry& scene_;
    std::vector<CourtyardObject>* objects_;
    std::vector<CarBuild>* carBuilds_;
    Rng rng_;
    uint64_t seed_ = 0;
    uint32_t vStart_ = 0;
    Grid grid_;
    Area ground_{};
    Area playArea_{};
    std::vector<Lane> lanes_;
    std::vector<const Area*> lanePaths_;
    float vergeW_ = 3.0f;
    int cars_ = 0, laneCars_ = 0;
    size_t carTris_ = 0;
    double carMs_ = 0;
    size_t objectCount_ = 0;

    // ---------------------------------------------------------- setup
    void Setup()
    {
        vergeW_ = cfg_.Num("scenery", "verge_width", 3.0f);
        const float margin = cfg_.Num("scenery", "ground_margin", 30.0f);
        ground_ = {site_.courtyard.x0 - margin + 3.0f, site_.courtyard.z0 - margin + 3.0f, site_.courtyard.x1 + margin - 3.0f,
                   site_.courtyard.z1 + margin - 3.0f};
        float2 ps = cfg_.Vec2("scenery", "playground_size", {14, 10});
        playArea_ = {site_.playground.x - 0.5f * ps.x, site_.playground.z - 0.5f * ps.y, site_.playground.x + 0.5f * ps.x,
                     site_.playground.z + 0.5f * ps.y};

        // Drive lanes, recomputed exactly as ComputeSite builds them (6 m past each end, from
        // verge + 0.6 to verge + 6.5 out from the courtyard facade).
        for (const Footprint& f : site_.footprints)
        {
            Lane l;
            const V3 d = f.courtyardDir;
            const float a = vergeW_ + 0.6f, c = vergeW_ + 6.5f;
            if (std::fabs(d.z) >= std::fabs(d.x))
            {
                l.along = {1, 0, 0};
                if (d.z < 0) l.area = {f.area.x0 - 6.0f, f.area.z0 - c, f.area.x1 + 6.0f, f.area.z0 - a};
                else l.area = {f.area.x0 - 6.0f, f.area.z1 + a, f.area.x1 + 6.0f, f.area.z1 + c};
            }
            else
            {
                l.along = {0, 0, 1};
                if (d.x < 0) l.area = {f.area.x0 - c, f.area.z0 - 6.0f, f.area.x0 - a, f.area.z1 + 6.0f};
                else l.area = {f.area.x1 + a, f.area.z0 - 6.0f, f.area.x1 + c, f.area.z1 + 6.0f};
            }
            l.toBlock = -d;
            for (const Area& p : site_.paths)
                if (SameArea(p, l.area))
                {
                    l.inPaths = true;
                    lanePaths_.push_back(&p);
                }
            lanes_.push_back(l);
        }

        // Occupancy of everything already built (blocks, ground details, square, statue, trees, props).
        grid_.Init(ground_, 0.25f);
        const auto& V = scene_.mesh.vertices;
        const auto& I = scene_.mesh.indices;
        for (size_t t = 0; t + 2 < I.size(); t += 3)
        {
            const float3& p0 = V[I[t]].pos;
            const float3& p1 = V[I[t + 1]].pos;
            const float3& p2 = V[I[t + 2]].pos;
            float ymax = std::max(p0.y, std::max(p1.y, p2.y)), ymin = std::min(p0.y, std::min(p1.y, p2.y));
            if (ymax < 0.16f || ymin > 2.6f) continue;
            float xa = std::min(p0.x, std::min(p1.x, p2.x)), xb = std::max(p0.x, std::max(p1.x, p2.x));
            float za = std::min(p0.z, std::min(p1.z, p2.z)), zb = std::max(p0.z, std::max(p1.z, p2.z));
            if (xb - xa > 40.0f || zb - za > 40.0f) continue; // a facade-sized sliver: inside a footprint anyway
            grid_.Mark(xa, za, xb, zb);
        }
    }

    bool IsLanePath(const Area& p) const
    {
        for (const Area* a : lanePaths_)
            if (a == &p) return true;
        return false;
    }

    // SiteBlocked with the drive lanes optionally allowed.
    bool Blocked(float x, float z, float m, bool allowLane) const
    {
        if (!allowLane) return SiteBlocked(site_, x, z, m);
        for (const Footprint& f : site_.footprints)
            if (InA(f.area, x, z, m)) return true;
        for (const Area& p : site_.paths)
            if (!IsLanePath(p) && InA(p, x, z, m)) return true;
        if (site_.square.x1 > site_.square.x0 && InA(site_.square, x, z, m)) return true;
        for (const ScenerySite::Walkway& w : site_.walkways)
            for (size_t i = 1; i < w.pts.size(); ++i)
            {
                const float ax = w.pts[i - 1].x, az = w.pts[i - 1].z, dx = w.pts[i].x - ax, dz = w.pts[i].z - az;
                const float l2 = dx * dx + dz * dz;
                const float tt = l2 > 1e-6f ? std::clamp(((x - ax) * dx + (z - az) * dz) / l2, 0.0f, 1.0f) : 0.0f;
                const float ex = x - (ax + tt * dx), ez = z - (az + tt * dz);
                const float r = 0.5f * w.width + m;
                if (ex * ex + ez * ez < r * r) return true;
            }
        return false;
    }

    bool InVerge(float x, float z) const
    {
        for (const Area& v : site_.verges)
            if (InA(v, x, z, 0)) return true;
        return false;
    }
    float GroundY(float x, float z) const
    {
        if (site_.groundAt) return site_.groundAt(x, z);   // street track: the real ground surface
        return InVerge(x, z) ? 0.072f : 0.0f;
    }

    // Rectangle centred at c, yawed, half extents hx (local X) and hz (local Z), grown by clear.
    template <class Extra>
    bool FitsEx(V3 c, float yawDeg, float hx, float hz, float clear, bool allowLane, Extra extra) const
    {
        const float ca = std::cos(yawDeg * kDeg), sa = std::sin(yawDeg * kDeg);
        const V3 ax{ca, 0, -sa}, az{sa, 0, ca};
        const float ux = hx + clear, uz = hz + clear;
        const int nx = std::max(1, static_cast<int>(std::ceil(2 * ux / 0.25f)));
        const int nz = std::max(1, static_cast<int>(std::ceil(2 * uz / 0.25f)));
        for (int j = 0; j <= nz; ++j)
            for (int i = 0; i <= nx; ++i)
            {
                float u = -ux + 2 * ux * static_cast<float>(i) / static_cast<float>(nx);
                float v = -uz + 2 * uz * static_cast<float>(j) / static_cast<float>(nz);
                V3 p = c + ax * u + az * v;
                if (!InA(ground_, p.x, p.z, 0)) return false;
                if (Blocked(p.x, p.z, 0.0f, allowLane)) return false;
                if (InA(playArea_, p.x, p.z, 1.0f)) return false;
                if (grid_.Get(p.x, p.z)) return false;
                if (!extra(p)) return false;
            }
        return true;
    }
    // A marked parking bay or the bin pad (street track): inside the ground and free in the occupancy grid only.
    bool FitsBay(V3 c, float yawDeg, float hx, float hz) const
    {
        const float ca = std::cos(yawDeg * kDeg), sa = std::sin(yawDeg * kDeg);
        const V3 ax{ca, 0, -sa}, az{sa, 0, ca};
        const int nx = std::max(1, static_cast<int>(std::ceil(2 * hx / 0.25f)));
        const int nz = std::max(1, static_cast<int>(std::ceil(2 * hz / 0.25f)));
        for (int j = 0; j <= nz; ++j)
            for (int i = 0; i <= nx; ++i)
            {
                const V3 p = c + ax * (-hx + 2 * hx * static_cast<float>(i) / static_cast<float>(nx)) +
                             az * (-hz + 2 * hz * static_cast<float>(j) / static_cast<float>(nz));
                if (!InA(ground_, p.x, p.z, 0) || grid_.Get(p.x, p.z)) return false;
            }
        return true;
    }
    bool Fits(V3 c, float yawDeg, float hx, float hz, float clear, bool allowLane = false) const
    {
        return FitsEx(c, yawDeg, hx, hz, clear, allowLane, [](V3) { return true; });
    }
    void Stamp(V3 c, float yawDeg, float hx, float hz, float grow)
    {
        const float ca = std::cos(yawDeg * kDeg), sa = std::sin(yawDeg * kDeg);
        const V3 ax{ca, 0, -sa}, az{sa, 0, ca};
        float xa = 1e30f, xb = -1e30f, za = 1e30f, zb = -1e30f;
        for (int k = 0; k < 4; ++k)
        {
            V3 p = c + ax * ((k & 1) ? hx + grow : -hx - grow) + az * ((k & 2) ? hz + grow : -hz - grow);
            xa = std::min(xa, p.x);
            xb = std::max(xb, p.x);
            za = std::min(za, p.z);
            zb = std::max(zb, p.z);
        }
        grid_.Mark(xa, za, xb, zb);
    }

    // ---------------------------------------------------------- object bookkeeping
    CourtyardObject cur_;
    void Begin(const std::string& name, V3 pos, float yaw, V3 half, uint32_t flags)
    {
        if (objects_)
        {
            cur_.name = name;
            cur_.position = pos;
            cur_.yaw = yaw;
            cur_.halfExtent = half;
            cur_.flags = flags;
            cur_.firstVertex = static_cast<uint32_t>(scene_.mesh.vertices.size());
            cur_.firstIndex = static_cast<uint32_t>(scene_.mesh.indices.size());
        }
        b_.flags = 0;
    }
    void End()
    {
        ++objectCount_;
        if (objects_)
        {
            cur_.vertexCount = static_cast<uint32_t>(scene_.mesh.vertices.size()) - cur_.firstVertex;
            cur_.indexCount = static_cast<uint32_t>(scene_.mesh.indices.size()) - cur_.firstIndex;
            objects_->push_back(cur_);
        }
        b_.flags = 0;
    }

    // ---------------------------------------------------------- primitives (local to a frame)
    void Box(const Frame& F, V3 c, V3 h, uint32_t skip = 0) { b_.OBox(F.P(c), F.ax, F.ay, F.az, h, skip); }
    void BoxR(const Frame& F, V3 c, V3 h, float yaw, float pitch = 0, float roll = 0, uint32_t skip = 0)
    {
        Frame g = F.Child(c, yaw, pitch, roll);
        b_.OBox(g.t, g.ax, g.ay, g.az, h, skip);
    }
    void Quad(const Frame& F, V3 a, V3 b, V3 c, V3 d, V3 n) { b_.Quad(F.P(a), F.P(b), F.P(c), F.P(d), F.D(n)); }
    void Tube(const Frame& F, std::vector<V3> pts, const std::vector<float>& r, int sides, bool c0, bool c1)
    {
        for (V3& p : pts) p = F.P(p);
        b_.Tube(pts, r, sides, c0, c1);
    }
    void Rod(const Frame& F, V3 a, V3 b, float r, int sides = 6, bool caps = true) { Tube(F, {a, b}, {r, r}, sides, caps, caps); }
    // Triangle fan over a convex polygon (local points), normal n (local).
    void Fan(const Frame& F, const std::vector<V3>& poly, V3 n)
    {
        V3 c{};
        for (const V3& p : poly) c += p;
        c = c * (1.0f / static_cast<float>(poly.size()));
        V3 N = Normalize(F.D(n)), T, B;
        T = AnyPerp(N);
        B = Cross(N, T);
        V3 wc = F.P(c);
        uint32_t ic = b_.Emit(wc, N, T, B);
        std::vector<uint32_t> ids;
        std::vector<V3> wp;
        for (const V3& p : poly)
        {
            wp.push_back(F.P(p));
            ids.push_back(b_.Emit(wp.back(), N, T, B));
        }
        for (size_t k = 0; k < poly.size(); ++k)
        {
            size_t k1 = (k + 1) % poly.size();
            if (Length(Cross(wp[k] - wc, wp[k1] - wc)) < 1e-7f) continue;
            b_.Tri(ic, ids[k], ids[k1], wc, wp[k], wp[k1], N);
        }
    }
    // Disc (cylinder) along local Z: centre c, radius r, from z0 to z1.
    void Cyl(const Frame& F, V3 c, float r, float z0, float z1, int sides, bool c0 = true, bool c1 = true)
    {
        Tube(F, {{c.x, c.y, z0}, {c.x, c.y, z1}}, {r, r}, sides, c0, c1);
    }
    // Upright cylinder (along local Y).
    void CylY(const Frame& F, V3 base, float r, float h, int sides, bool c0 = true, bool c1 = true)
    {
        Tube(F, {base, base + V3{0, h, 0}}, {r, r}, sides, c0, c1);
    }

    // Sweep a profile along a strip or around a ring. Wrapped samples give
    // identical normals on both sides of the seam without wrapping the UV.
    template <class Sample>
    void SmoothStrip(const Frame& F, int length, int width, bool ring, bool closedProfile,
                     float metresAlong, float metresAcross, Sample sample)
    {
        struct Point { V3 p, n; uint32_t id; };
        std::vector<Point> points;
        points.reserve((length + 1) * (width + 1));
        auto position = [&](int i, int j) {
            i = ring ? (i + length) % length : std::clamp(i, 0, length);
            j = closedProfile ? (j + width) % width : std::clamp(j, 0, width);
            return sample(i, j);
        };
        for (int i = 0; i <= length; ++i)
            for (int j = 0; j <= width; ++j)
            {
                const V3 p = F.P(position(i, j));
                const V3 t = Normalize(F.D(position(i + 1, j) - position(i - 1, j)));
                const V3 across = F.D(position(i, j + 1) - position(i, j - 1));
                const V3 n = Normalize(Cross(across, t));
                const V3 bitangent = Cross(n, t);
                const float u = metresAlong * static_cast<float>(i) / length;
                const float v = -metresAcross * static_cast<float>(j) / width;
                points.push_back({p, n, b_.EmitUV(p, n, t, bitangent, u, v)});
            }
        auto at = [&](int i, int j) -> const Point& { return points[i * (width + 1) + j]; };
        auto triangle = [&](const Point& a, const Point& b, const Point& c) {
            b_.Tri(a.id, b.id, c.id, a.p, b.p, c.p, a.n + b.n + c.n);
        };
        for (int i = 0; i < length; ++i)
            for (int j = 0; j < width; ++j)
            {
                triangle(at(i, j), at(i + 1, j), at(i + 1, j + 1));
                triangle(at(i, j), at(i + 1, j + 1), at(i, j + 1));
            }
    }

    size_t Vertices() { return b_.mesh().vertices.size(); }

    // Paints everything emitted since `first` with yard enamel; wear(k) is the k-th vertex's wear.
    template <class Wear>
    void Enamel(size_t first, float3 paint, float rough, float width, float height, Wear wear)
    {
        auto& vs = b_.mesh().vertices;
        for (size_t i = first; i < vs.size(); ++i)
        {
            Vertex& v = vs[i];
            v.material = MAT_PAINTED_METAL;
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.windowRect = {paint.x, paint.y, paint.z, rough};
            v.panelPos = {0, 0};
            v.panelSize = {width, YARD_ENAMEL - height};
            v.extra.y = wear(i - first);
        }
    }
    // The same for one sheet, spanned by the edges u and v from its lower left corner o (in F).
    template <class Wear>
    void EnamelSheet(size_t first, const Frame& F, V3 o, V3 u, V3 v, float3 paint, float rough, Wear wear)
    {
        const float w = Length(u), h = Length(v);
        Enamel(first, paint, rough, w, h, wear);
        auto& vs = b_.mesh().vertices;
        const V3 at = F.P(o), du = F.D(u) * (1.0f / w), dv = F.D(v) * (1.0f / h);
        for (size_t i = first; i < vs.size(); ++i)
        {
            const V3 d = V3{vs[i].pos.x, vs[i].pos.y, vs[i].pos.z} - at;
            vs[i].panelPos = {std::clamp(Dot(d, du), 0.0f, w), std::clamp(Dot(d, dv), 0.0f, h)};
        }
    }

    // Places rubber emitted by SmoothStrip (rows of `row` vertices) by true lengths: the sections are drawn unevenly,
    // so the strip's own uv would stretch the flakes. Distance along is taken at the row's middle vertex.
    void AlongStrip(size_t first, size_t row)
    {
        auto& vs = b_.mesh().vertices;
        auto gap = [&](size_t a, size_t b) {
            const auto &p = vs[a].pos, &q = vs[b].pos;
            return Length(V3{p.x - q.x, p.y - q.y, p.z - q.z});
        };
        float along = 0;
        for (size_t r = first; r + row <= vs.size(); r += row)
        {
            if (r > first) along += gap(r + row / 4, r - row + row / 4);
            float round = 0;
            for (size_t j = 0; j < row; ++j)
            {
                if (j) round += gap(r + j, r + j - 1);
                vs[r + j].panelPos = {along, round};
            }
        }
    }

    // Snow on a closed lid, w wide and d deep from z0: rounded edges that wander, and the strip round the handle
    // knocked clear by whoever lifted the lid last.
    void LidSnow(const Frame& F, float w, float z0, float d, float y, uint64_t key)
    {
        const size_t first = Vertices();
        b_.material = MAT_SNOW;
        constexpr int nx = 24, nz = 12;
        const float deep = 0.055f + 0.025f * Hash01(key, 41), p0 = 6.28f * Hash01(key, 42), grab = 0.10f * (Hash01(key, 43) - 0.5f);
        auto point = [&](int i, int j) {
            const float s = 0.5f - 0.5f * std::cos(kPi * static_cast<float>(i) / nx), t = 0.5f - 0.5f * std::cos(kPi * static_cast<float>(j) / nz);
            const float x0 = (s - 0.5f) * w;
            const float side = 0.012f + 0.010f * std::sin(9.0f * t + p0), back = 0.012f + 0.010f * std::sin(7.0f * s + 2.0f * p0);
            const float hand = (x0 - grab) / 0.20f;
            const float front = 0.022f + 0.014f * std::sin(11.0f * s + p0) + 0.15f * std::exp(-hand * hand * hand * hand);
            const float x = x0 * (1.0f - 2.0f * side / w), z = z0 + back + t * (d - back - front);
            const float edge = std::min({s * w, (1.0f - s) * w, t * d, (1.0f - t) * d}) / 0.055f;
            const float round = edge < 1.0f ? std::sqrt(std::max(0.0f, 1.0f - (1.0f - edge) * (1.0f - edge))) : 1.0f;
            const float lie = 0.86f + 0.14f * std::sin(4.0f * x + p0) * std::sin(5.0f * z + 1.7f * p0);
            return V3{x, y + deep * round * lie, z};
        };
        SmoothStrip(F, nx, nz, false, false, w, d, point);
        auto& vs = b_.mesh().vertices;
        for (size_t i = first; i < vs.size(); ++i)
        {
            vs[i].panelPos = {0, 1};
            vs[i].panelSize = {w, d};
            vs[i].extra.y = 0;
        }
    }

    // Torus around local Y at c: ring radius R, tube radius r. deform(p, phi, theta) may move points.
    template <class Fn>
    void Torus(const Frame& F, V3 c, float R, float r, int segs, int sides, Fn deform)
    {
        auto P = [&](int i, int j) {
            float ph = 2 * kPi * static_cast<float>(i % segs) / static_cast<float>(segs);
            float th = 2 * kPi * static_cast<float>(j % sides) / static_cast<float>(sides);
            V3 radial{std::cos(ph), 0, std::sin(ph)};
            V3 p = c + radial * (R + r * std::cos(th)) + V3{0, r * std::sin(th), 0};
            return deform(p, ph, th);
        };
        auto Ctr = [&](int i) {
            float ph = 2 * kPi * static_cast<float>(i % segs) / static_cast<float>(segs);
            return deform(c + V3{std::cos(ph), 0, std::sin(ph)} * R, ph, -1.0f);
        };
        for (int i = 0; i < segs; ++i)
            for (int j = 0; j < sides; ++j)
            {
                V3 a = P(i, j), bq = P(i + 1, j), cq = P(i + 1, j + 1), d = P(i, j + 1);
                V3 mid = (a + cq) * 0.5f;
                V3 hint = mid - (Ctr(i) + Ctr(i + 1)) * 0.5f;
                Quad(F, a, bq, cq, d, hint);
            }
    }
    // Heightfield patch over local rect [x0,x1]x[z0,z1] at height h(x,z), facing up.
    template <class Fn>
    void HeightPatch(const Frame& F, float x0, float x1, float z0, float z1, int nx, int nz, Fn h)
    {
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i)
            {
                float xa = LerpF(x0, x1, static_cast<float>(i) / static_cast<float>(nx));
                float xb = LerpF(x0, x1, static_cast<float>(i + 1) / static_cast<float>(nx));
                float za = LerpF(z0, z1, static_cast<float>(j) / static_cast<float>(nz));
                float zb = LerpF(z0, z1, static_cast<float>(j + 1) / static_cast<float>(nz));
                Quad(F, {xa, h(xa, za), za}, {xb, h(xb, za), za}, {xb, h(xb, zb), zb}, {xa, h(xa, zb), zb}, {0, 1, 0});
            }
    }
    // Double-sided sheet over a grid of points pts[j][i] (cloth). offset separates the two faces. One vertex per grid
    // point and smooth normals: separate flat cells, each pushed out along its own normal, show as darker rectangles
    // with slits along their seams.
    void Sheet(const Frame& F, const std::vector<std::vector<V3>>& g, V3 frontHint, float offset)
    {
        const int nr = static_cast<int>(g.size()), nc = static_cast<int>(g[0].size());
        auto at = [&](int i, int j) { return g[static_cast<size_t>(std::clamp(j, 0, nr - 1))][static_cast<size_t>(std::clamp(i, 0, nc - 1))]; };
        // The hint is for the first row: over a bar the front turns away from it.
        const float hand = Dot(Cross(at(1, 0) - at(0, 0), at(0, 1) - at(0, 0)), frontHint) < 0 ? -1.0f : 1.0f;
        for (float sg : {1.0f, -1.0f})
        {
            std::vector<uint32_t> id;
            std::vector<V3> p;
            for (int j = 0; j < nr; ++j)
                for (int i = 0; i < nc; ++i)
                {
                    const V3 du = at(i + 1, j) - at(i - 1, j), dv = at(i, j + 1) - at(i, j - 1);
                    const V3 n = Normalize(Cross(du, dv)) * (hand * sg), T = Normalize(du) * sg;
                    const V3 q = at(i, j) + n * (0.5f * offset);
                    p.push_back(F.P(q));
                    id.push_back(b_.Emit(F.P(q), F.D(n), F.D(T), F.D(Normalize(-dv))));
                }
            for (int j = 0; j + 1 < nr; ++j)
                for (int i = 0; i + 1 < nc; ++i)
                {
                    const size_t a = static_cast<size_t>(j * nc + i), bq = a + 1, d = a + static_cast<size_t>(nc), cq = d + 1;
                    const V3 hint = Cross(p[cq] - p[a], p[d] - p[bq]) * (hand * sg);
                    b_.Tri(id[a], id[bq], id[cq], p[a], p[bq], p[cq], hint);
                    b_.Tri(id[a], id[cq], id[d], p[a], p[cq], p[d], hint);
                }
        }
    }

    // ---------------------------------------------------------- cars
    // Real models (car_model.cpp): VAZ-2101, Moskvich-412 and GAZ-24, placed in the street plan's marked bays first.
    // The cars draw from their own random stream, so changing them never re-rolls the rest of the courtyard.
    struct CarSlot { V3 c; float yaw; bool lane; int laneIdx; float bayHalfLen, bayHalfWid; };

    static V3 CarPaint(Rng& r, CarModelId m)
    {
        // Linear albedo of period enamels (street.md C7/C8): reds, olive, beige, light blue, white (rarer: rust shows
        // on it), the Volga's restrained black, grey, beige, blue and green.
        static const V3 vaz[] = {{0.30f, 0.030f, 0.022f}, {0.085f, 0.10f, 0.045f}, {0.40f, 0.31f, 0.17f}, {0.17f, 0.28f, 0.38f},
                                 {0.56f, 0.56f, 0.52f}, {0.50f, 0.15f, 0.025f}, {0.12f, 0.018f, 0.022f}, {0.55f, 0.40f, 0.05f}};
        static const V3 mos[] = {{0.20f, 0.24f, 0.26f}, {0.38f, 0.33f, 0.22f}, {0.10f, 0.16f, 0.09f}, {0.52f, 0.43f, 0.12f},
                                 {0.30f, 0.06f, 0.035f}};
        static const V3 gaz[] = {{0.016f, 0.016f, 0.018f}, {0.40f, 0.34f, 0.24f}, {0.24f, 0.25f, 0.26f}, {0.14f, 0.24f, 0.33f},
                                 {0.09f, 0.15f, 0.10f}};
        if (m == CarModelId::Gaz24) return gaz[static_cast<size_t>(r.NextU64() % 5u)];
        if (m == CarModelId::Moskvich412) return mos[static_cast<size_t>(r.NextU64() % 5u)];
        return vaz[static_cast<size_t>(r.NextU64() % 8u)];
    }

    void Cars()
    {
        const int want = std::clamp(cfg_.Int("life", "cars", 7), 0, 12);
        Rng crng(HashU(seed_, 0xCA25u));
        std::vector<CarSlot> slots;
        // Street track: the marked bays come first, nose-in, in order (site.parking).
        std::vector<CarSlot> bays;
        for (const ScenerySite::ParkingBay& pb : site_.parking)
            bays.push_back({{pb.centre.x, GroundY(pb.centre.x, pb.centre.z), pb.centre.z}, pb.yawDeg + crng.Range(-1.0f, 1.0f), true, -1,
                            pb.halfLen, pb.halfWid});
        for (size_t li = 0; li < lanes_.size(); ++li)
        {
            const Lane& l = lanes_[li];
            const bool alongX = l.along.x > 0.5f;
            const float a0 = alongX ? l.area.x0 : l.area.z0, a1 = alongX ? l.area.x1 : l.area.z1;
            const float lo = alongX ? l.area.z0 : l.area.x0, hi = alongX ? l.area.z1 : l.area.x1;
            const float tb = alongX ? l.toBlock.z : l.toBlock.x;
            for (int side = 0; side < 2; ++side)
            {
                const float lat = (side == 0) == (tb > 0) ? hi - 0.35f - 0.95f : lo + 0.35f + 0.95f;
                for (float a = a0 + 2.6f; a <= a1 - 2.6f; a += 0.5f)
                {
                    const V3 c = alongX ? V3{a, 0, lat} : V3{lat, 0, a};
                    float yaw = (alongX ? 0.0f : 90.0f) + (Hash01(seed_, static_cast<uint64_t>(a * 10 + 1000), static_cast<uint64_t>(side)) < 0.5f ? 0.0f : 180.0f);
                    yaw += crng.Range(-2.5f, 2.5f);
                    slots.push_back({c, yaw, true, static_cast<int>(li), 0, 0});
                }
            }
            const float out = tb > 0 ? lo - 0.3f - 2.5f : hi + 0.3f + 2.5f;
            for (float a = a0 + 2.0f; a <= a1 - 2.0f; a += 0.5f)
            {
                const V3 c = alongX ? V3{a, 0, out} : V3{out, 0, a};
                const float face = alongX ? (tb > 0 ? -90.0f : 90.0f) : (tb > 0 ? 0.0f : 180.0f);
                slots.push_back({c, face + crng.Range(-6.0f, 6.0f), false, static_cast<int>(li), 0, 0});
            }
        }
        for (size_t i = slots.size(); i > 1; --i) std::swap(slots[i - 1], slots[static_cast<size_t>(crng.NextU64() % i)]);
        slots.insert(slots.begin(), bays.begin(), bays.end());
        // Model mix of a 1970s courtyard: mostly Zhiguli, some Moskviches, one or two Volgas.
        const CarModelId pool[] = {CarModelId::Vaz2101, CarModelId::Moskvich412, CarModelId::Vaz2101, CarModelId::Gaz24, CarModelId::Vaz2101,
                                   CarModelId::Moskvich412, CarModelId::Vaz2101, CarModelId::Gaz24};
        size_t next = static_cast<size_t>(HashU(seed_, 0xCA26u) % 8u);
        struct Placed { CarSlot s; CarModelId model; };
        std::vector<Placed> placed;
        for (const CarSlot& s : slots)
        {
            if (static_cast<int>(placed.size()) >= want) break;
            for (size_t tryK = 0; tryK < 8; ++tryK)
            {
                const CarModelId m = pool[(next + tryK) % 8u];
                const CarReference& r = CarRef(m);
                const float hl = 0.5f * r.length + 0.05f, hw = 0.5f * r.width + 0.08f;
                bool ok = false;
                if (s.laneIdx < 0)
                {   // A marked bay: the car with 10 cm to spare at both ends and 15 cm at both sides, and the occupancy grid
                    // free under it. The grid's 0.25 m cells mark the curb at the bay's head one cell into the bay, so the
                    // grid is sampled to one cell short of the bay's ends (the length test above already keeps the car in).
                    ok = r.length + 0.2f <= 2.0f * s.bayHalfLen && r.width + 0.3f <= 2.0f * s.bayHalfWid &&
                         FitsBay(s.c, s.yaw, std::min(hl, s.bayHalfLen - 0.26f), hw);
                }
                else
                    ok = Fits(s.c, s.yaw, hl, hw, 0.35f, true);
                if (!ok) continue;
                Stamp(s.c, s.yaw, hl, hw, 0.45f);
                placed.push_back({s, m});
                next = (next + tryK + 1) % 8u;
                break;
            }
        }
        // Specials by x: the westmost is the wreck on blocks, the eastmost is under a cover,
        // the next one in is snowed in, the middle one sits on a flat tyre.
        std::vector<size_t> order(placed.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b2) { return placed[a].s.c.x < placed[b2].s.c.x; });
        std::vector<CarState> state(placed.size(), CarState::Parked);
        if (!order.empty()) state[order.front()] = CarState::Wreck;
        if (order.size() >= 2) state[order.back()] = CarState::Covered;
        if (order.size() >= 3) state[order[order.size() - 2]] = CarState::SnowedIn;
        if (order.size() >= 4) state[order[order.size() / 2 - 1]] = CarState::FlatTyre;
        const GroundFn ground = [this](float x, float z) { return GroundY(x, z); };
        for (size_t n = 0; n < order.size(); ++n)
        {
            const Placed& pl = placed[order[n]];
            CarParams p;
            p.model = pl.model;
            p.state = state[order[n]];
            p.paint = CarPaint(crng, p.model);
            p.seed = (static_cast<float>(n) + 0.25f + 0.5f * crng.Uniform()) / static_cast<float>(std::max<size_t>(order.size(), 1));
            p.age = p.state == CarState::Wreck ? 1.0f : crng.Range(0.25f, 0.75f);
            // Single-stage melamine-alkyd enamel (C10): glossy when sound, chalking duller as it oxidises.
            p.paintRough = LerpF(0.10f, 0.34f, p.age);
            // A few nights' fall on a car left standing (3-9 cm); one in five was swept or driven today.
            p.snowDepth = p.state == CarState::SnowedIn ? 0.17f : (crng.Chance(0.2f) ? 0.0f : crng.Range(0.03f, 0.09f));
            p.flatWheel = static_cast<int>(crng.NextU64() % 4u);
            p.replacedPanel = crng.Chance(0.35f) ? static_cast<int>(1 + crng.NextU64() % 6u) : -1;
            p.clearGlass = cfg_.Int("street", "car_clear_glass", 0) != 0;
            const CarReference& r = CarRef(p.model);
            char nm[32];
            std::snprintf(nm, sizeof(nm), "car_%zu", n);
            Begin(nm, pl.s.c, pl.s.yaw, {0.5f * r.length, 0.5f * r.height, 0.5f * r.width}, 2u | (pl.s.lane ? 1u : 0u));
            const CarBuild cb = BuildCar(b_, p, pl.s.c, pl.s.yaw, ground);
            End();
            if (carBuilds_) carBuilds_->push_back(cb);
            ++cars_;
            if (pl.s.lane) ++laneCars_;
            if (p.state == CarState::Wreck)
            {
                // One of its wheels lies flat on the ground beside it.
                V3 wp = pl.s.c + cb.az * -(0.5f * r.width + 0.6f) + cb.ax * 0.2f;
                wp.y = GroundY(wp.x, wp.z);
                if (Fits(wp, 0, 0.34f, 0.34f, 0.05f, true) || FitsBay(wp, 0, 0.34f, 0.34f))
                {
                    Begin(std::string(nm) + "_loose_wheel", wp, 0, {r.tyreRadius, 0.5f * r.tyreWidth, r.tyreRadius}, 2u | (pl.s.lane ? 1u : 0u));
                    BuildLooseWheel(b_, p.model, wp, crng.Range(0.0f, 90.0f), p.seed, ground);
                    End();
                    Stamp(wp, 0, 0.34f, 0.34f, 0.1f);
                }
            }
        }
    }

    // ---------------------------------------------------------- bins
    // Old steel container, tapered (wider at the top), open, on four stub legs; local front = +Z.
    void Container(const std::string& name, const Frame& F, int lidState, uint64_t key, bool odd)
    {
        Begin(name, F.t, 0, {0.68f, lidState == 1 ? 1.06f : 0.62f, 0.53f}, 2u);
        b_.material = MAT_PAINTED_METAL;
        b_.seed = Hash01(key, 1);
        // One lot of grey-blue or grey-green per yard, faded unevenly; one bin came from elsewhere, in ochre.
        const float fade = 0.88f + 0.24f * Hash01(key, 31);
        const bool green = Hash01(seed_, 52) < 0.5f;
        const float3 lot = green ? float3{0.40f, 0.475f, 0.415f} : float3{0.385f, 0.455f, 0.495f};
        const float3 paint = odd ? float3{0.52f * fade, 0.42f * fade, 0.255f * fade} : float3{lot.x * fade, lot.y * fade, lot.z * fade};
        const float rough = 0.78f;
        auto flat = [](float wear) { return [wear](size_t) { return wear; }; };
        const float hb = 0.13f, H = 1.05f, bx = 0.55f, bz = 0.37f, tx = 0.63f, tz = 0.45f, th = 0.03f;
        V3 B[4] = {{-bx, hb, -bz}, {bx, hb, -bz}, {bx, hb, bz}, {-bx, hb, bz}};
        V3 T[4] = {{-tx, hb + H, -tz}, {tx, hb + H, -tz}, {tx, hb + H, tz}, {-tx, hb + H, tz}};
        auto In = [&](V3 p, float d) { return V3{p.x - (p.x > 0 ? d : -d), p.y, p.z - (p.z > 0 ? d : -d)}; };
        for (int k = 0; k < 4; ++k)
        {
            int k1 = (k + 1) % 4;
            V3 mid = (B[k] + B[k1] + T[k] + T[k1]) * 0.25f;
            const V3 out = Normalize(V3{mid.x, 0, mid.z});
            const uint64_t face = HashU(key, static_cast<uint64_t>(k));
            const float dentU = 0.22f + 0.56f * Hash01(face, 1);
            const float dentV = 0.25f + 0.35f * Hash01(face, 2);
            auto panel = [&](int i, int j) {
                const float u = static_cast<float>(i) / 24.0f;
                const float v = static_cast<float>(j) / 10.0f;
                const V3 p = Lerp(Lerp(B[k], B[k1], u), Lerp(T[k], T[k1], u), v);
                const float ribHeight = std::min({1.0f, 6.0f * v, 6.0f * (1.0f - v)});
                const float rib = std::max({0.0f, 1.0f - 18.0f * std::fabs(u - 0.25f),
                                            1.0f - 18.0f * std::fabs(u - 0.75f),
                                            k == 2 ? 1.0f - 18.0f * std::fabs(u - 0.50f) : 0.0f});
                const float dentX = (u - dentU) * 8.0f, dentY = (v - dentV) * 6.0f;
                const float edge = std::min({1.0f, 6.0f * u, 6.0f * (1.0f - u), ribHeight});
                return p + out * (0.020f * rib * ribHeight - 0.025f * edge * std::exp(-dentX * dentX - dentY * dentY));
            };
            size_t first = Vertices();
            SmoothStrip(F, 24, 10, false, false, Length(T[k1] - T[k]), H, panel);
            // Wear where the sheet stands proud of its plane (ribs) or is knocked in (the dent).
            const V3 up = (T[k] + T[k1] - B[k] - B[k1]) * 0.5f, low = Lerp(B[k], B[k1], 0.5f);
            const V3 along = Normalize(B[k1] - B[k]) * Length(T[k1] - T[k]);
            EnamelSheet(first, F, low - along * 0.5f, along, up, paint, rough, [&](size_t n) {
                const int i = static_cast<int>(n) / 11, j = static_cast<int>(n) % 11;
                const float u = static_cast<float>(i) / 24.0f, v = static_cast<float>(j) / 10.0f;
                return std::min(1.0f, std::fabs(Dot(panel(i, j) - Lerp(Lerp(B[k], B[k1], u), Lerp(T[k], T[k1], u), v), out)) / 0.022f);
            });
            first = Vertices();
            Quad(F, In(B[k], th) + V3{0, th, 0}, In(B[k1], th) + V3{0, th, 0},
                 In(T[k1], th), In(T[k], th), -out);
            Quad(F, T[k], T[k1], In(T[k1], th), In(T[k], th), {0, 1, 0});
            Enamel(first, paint, rough, 0, 0, flat(0.8f));   // inside and mouth: scraped by every load
        }
        size_t part = Vertices();
        Quad(F, B[0], B[1], B[2], B[3], {0, -1, 0});
        Quad(F, In(B[0], th) + V3{0, th, 0}, In(B[1], th) + V3{0, th, 0},
             In(B[2], th) + V3{0, th, 0}, In(B[3], th) + V3{0, th, 0}, {0, 1, 0});

        // Welded angle around the mouth, folded shoes and lifting trunnions.
        for (float side : {-1.0f, 1.0f})
        {
            Box(F, {0, hb + H - 0.010f, side * tz}, {tx + 0.021f, 0.019f, 0.023f});
            Box(F, {side * tx, hb + H - 0.010f, 0}, {0.021f, 0.019f, tz - 0.023f});
            Box(F, {side * 0.613f, hb + H * 0.80f, 0}, {0.018f, 0.054f, 0.063f});
            Rod(F, {side * 0.625f, hb + H * 0.80f, 0}, {side * 0.707f, hb + H * 0.80f, 0}, 0.025f, 10);
            Rod(F, {side * 0.694f, hb + H * 0.80f, 0}, {side * 0.712f, hb + H * 0.80f, 0}, 0.035f, 10);
        }
        for (float sx : {-1.0f, 1.0f})
            for (float sz : {-1.0f, 1.0f})
                Box(F, {sx * (bx - 0.07f), 0.5f * hb, sz * (bz - 0.07f)}, {0.034f, 0.5f * hb, 0.036f});
        for (float x : {-0.39f, 0.39f})
            Rod(F, {x - 0.055f, hb + H + 0.014f, -tz}, {x + 0.055f, hb + H + 0.014f, -tz}, 0.019f, 10);

        Enamel(part, paint, rough, 0, 0, flat(0.55f));

        if (lidState != 2)
        {
            // The lid rotates about the same rear hinge in both states.
            const Frame lid = F.Child({0, hb + H + 0.021f, -tz}, 0.0f, 0.0f, lidState == 0 ? 0.0f : -105.0f);
            const float half = tx + 0.022f, front = 2.0f * tz + 0.020f;
            const V3 outer[4] = {{-half, 0.015f, -0.020f}, {half, 0.015f, -0.020f},
                                 {half, 0.015f, front}, {-half, 0.015f, front}};
            const V3 inner[4] = {{-half + 0.004f, -0.009f, -0.016f}, {half - 0.004f, -0.009f, -0.016f},
                                 {half - 0.004f, -0.009f, front - 0.004f}, {-half + 0.004f, -0.009f, front - 0.004f}};
            const V3 across{2.0f * half, 0, 0}, deep{0, 0, front + 0.020f};
            size_t sheet = Vertices();
            Quad(lid, outer[0], outer[1], outer[2], outer[3], {0, 1, 0});
            EnamelSheet(sheet, lid, outer[0], across, deep, paint, rough, flat(0.15f));
            sheet = Vertices();
            Quad(lid, inner[0], inner[1], inner[2], inner[3], {0, -1, 0});
            EnamelSheet(sheet, lid, outer[0], across, deep, paint, rough, flat(0.25f));
            part = Vertices();
            constexpr V3 facing[4] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
            for (int side = 0; side < 4; ++side)
            {
                const int next = (side + 1) % 4;
                Quad(lid, outer[side], outer[next], inner[next], inner[side], facing[side]);
            }
            Rod(lid, {-0.105f, 0.037f, 2.0f * tz - 0.055f}, {0.105f, 0.037f, 2.0f * tz - 0.055f}, 0.012f, 8);
            for (float x : {-0.105f, 0.105f})
                Rod(lid, {x, 0.019f, 2.0f * tz - 0.055f}, {x, 0.037f, 2.0f * tz - 0.055f}, 0.012f, 8);
            Enamel(part, paint, rough, 0, 0, flat(0.6f));
            if (lidState == 0) LidSnow(lid, 2.0f * half, -0.020f, front + 0.020f, 0.016f, key);
        }

        if (lidState != 0)
        {
            // Some bags show through the mouth, below the hinge line.
            for (int i = 0; i < 3; ++i)
            {
                const uint64_t bagKey = HashU(key, static_cast<uint64_t>(20 + i));
                const float y = 0.57f + 0.18f * Hash01(bagKey, 4);
                BagShape(F.Child({0.31f * (i - 1), y, 0.0f}, 360.0f * Hash01(bagKey, 9)), 0.18f, bagKey);
            }
        }
        End();
    }

    void BagShape(const Frame& F, float r, uint64_t key)
    {
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_REFUSE, Hash01(key, 1));
        const float height = r * (1.32f + 0.48f * Hash01(key, 5));
        const float width = 0.76f + 0.24f * Hash01(key, 6);
        const float lean = r * (Hash01(key, 7) - 0.5f) * 0.46f;
        const float phase = 2.0f * kPi * Hash01(key, 8);
        constexpr int segments = 24, rows = 11;
        const float profile[rows + 1] = {0.36f, 0.69f, 0.90f, 0.99f, 1.0f, 0.94f,
                                        0.79f, 0.59f, 0.36f, 0.15f, 0.12f, 0.20f};
        auto point = [&](int i, int j) {
            const float angle = 2.0f * kPi * static_cast<float>(i) / segments;
            const float t = static_cast<float>(j) / rows;
            const float longFold = std::cos(5.0f * angle + phase + 1.9f * t);
            const float shoulderCrease = std::cos(9.0f * angle - phase + 6.0f * t);
            const float bulge = 1.0f + 0.09f * std::cos(3.0f * angle + phase) +
                                t * (0.13f * longFold + 0.055f * shoulderCrease);
            const float radius = r * profile[j] * bulge;
            const float y = height * (t * t * (3.0f - 2.0f * t));
            return V3{lean * t * t + radius * std::cos(angle), y, width * radius * std::sin(angle)};
        };
        SmoothStrip(F, segments, rows, true, false, 2.0f * kPi * r, height, point);
        std::vector<V3> base, gathered;
        for (int i = 0; i < segments; ++i)
        {
            base.push_back(point(i, 0));
            gathered.push_back(point(i, rows));
        }
        Fan(F, base, {0, -1, 0});
        Fan(F, gathered, {0, 1, 0});
        const float knotY = height * 0.978f;
        Rod(F, {lean - r * 0.14f, knotY, 0}, {lean + r * 0.14f, knotY + r * 0.04f, 0}, r * 0.11f, 8);
    }

    void Bag(const std::string& name, V3 p, float r, uint64_t key)
    {
        const float yaw = 360.0f * Hash01(key, 9);
        Begin(name, p, 0, {r, 0.90f * r, r}, 2u);
        BagShape(At(p, yaw), r, key);
        End();
    }

    void BinSite()
    {
        const int n = std::clamp(cfg_.Int("life", "bins", 4), 3, 4);
        const float W = 0.5f * (static_cast<float>(n) * 1.4f + 0.5f), D = 1.15f;
        // Candidates: off the west and east ends of the main block's lane, then anywhere near it.
        // Street track: exactly on the refuse container pad (site.binPad), back wall at the pad's back edge.
        std::vector<std::pair<V3, float>> cand;
        const bool onPad = site_.binPad.valid;
        if (onPad)
        {
            const float yaw = site_.binPad.yawDeg;
            const V3 open{std::sin(yaw * kDeg), 0, std::cos(yaw * kDeg)};
            cand.push_back({site_.binPad.centre - open * cfg_.Num("street", "bin_enclosure_setback", 0.4f), yaw});
        }
        else if (!lanes_.empty())
        {
            const Area& a = lanes_[0].area;
            for (int i = 0; i < 60; ++i)
            {
                float side = (i % 2 == 0) ? -1.0f : 1.0f;
                float x = side < 0 ? a.x0 - rng_.Range(2.0f, 14.0f) : a.x1 + rng_.Range(2.0f, 14.0f);
                float z = rng_.Range(a.z0 - 8.0f, a.z1 + 1.0f);
                cand.push_back({{x, 0, z}, side < 0 ? 90.0f : -90.0f}); // open side faces the lane end
            }
            for (int i = 0; i < 60; ++i)
                cand.push_back({{rng_.Range(a.x0, a.x1), 0, a.z0 - rng_.Range(6.0f, 20.0f)}, 0.0f});
        }
        for (const auto& [c, yaw] : cand)
        {
            if (!onPad && !Fits(c, yaw, W + 0.1f, D + 0.1f, 0.3f)) continue;
            // Open side (local +Z) needs ~2.5 m of free ground for the bin lorry and the spill.
            V3 front = c + V3{std::sin(yaw * kDeg), 0, std::cos(yaw * kDeg)} * (D + 1.4f);
            if (onPad ? !FitsBay(c, yaw, W + 0.1f, D + 0.1f) : !Fits(front, yaw, W, 1.0f, 0.1f)) continue;
            Frame F = At(c, yaw);
            Begin("bin_enclosure", c, yaw, {W, 0.75f, D}, 0u);
            b_.material = MAT_CONCRETE;
            b_.seed = rng_.Uniform();
            Box(F, {0, 0.05f, 0.1f}, {W + 0.15f, 0.07f, D + 0.1f}, F_NY);
            Box(F, {0, 0.8f, -D + 0.06f}, {W, 0.7f, 0.07f}, F_NY);
            for (float sx : {-1.0f, 1.0f}) Box(F, {sx * (W - 0.07f), 0.8f, 0.0f}, {0.07f, 0.7f, D - 0.13f}, F_NY);
            // A rusted sheet roof over half of it, sagging.
            b_.material = MAT_RUST_METAL;
            for (float sx : {-1.0f, 1.0f}) Rod(F, {sx * (W - 0.07f), 1.5f, D - 0.15f}, {sx * (W - 0.07f), 1.62f, D - 0.15f}, 0.03f);
            End();
            for (int i = 0; i < n; ++i)
            {
                uint64_t key = HashU(seed_, 50, static_cast<uint64_t>(i));
                float x = -W + 0.7f + 0.2f + static_cast<float>(i) * 1.4f + 0.1f * (Hash01(key, 5) - 0.5f);
                float zo = (i == n - 1) ? 0.55f : 0.05f * (Hash01(key, 6) - 0.5f);   // the last one dragged out
                Frame C = F.Child({x, 0.12f, -0.1f + zo}, (i == n - 1 ? 14.0f : 6.0f * (Hash01(key, 7) - 0.5f)));
                int lid = Hash01(key, 8) < 0.45f ? 0 : (Hash01(key, 8) < 0.8f ? 1 : 2);
                char nm[32];
                std::snprintf(nm, sizeof(nm), "bin_container_%d", i);
                Container(nm, C, lid, key, i == 1);
            }
            // Spilled bags in front.
            for (int i = 0; i < 6; ++i)
            {
                uint64_t key = HashU(seed_, 60, static_cast<uint64_t>(i));
                V3 p = F.P({rng_.Range(-W + 0.3f, W - 0.3f), 0, D + rng_.Range(0.3f, 1.8f)});
                p.y = GroundY(p.x, p.z) - 0.01f;
                char nm[32];
                std::snprintf(nm, sizeof(nm), "rubbish_bag_%d", i);
                Bag(nm, p, rng_.Range(0.17f, 0.26f), key);
            }
            Stamp(c, yaw, W + 0.2f, D + 0.2f, 0.3f);
            Stamp(front, yaw, W, 1.0f, 0.0f);
            return;
        }
        std::printf("[life] warning: no room for the bin enclosure\n");
    }

    // ---------------------------------------------------------- carpet frame, laundry
    // Region search over open ground, preferred areas first.
    bool FindSpot(const std::vector<Area>& regions, int tries, float hx, float hz, float clear, V3& c, float& yaw,
                  bool verge = false)
    {
        for (const Area& r : regions)
            for (int i = 0; i < tries; ++i)
            {
                V3 p{rng_.Range(r.x0, r.x1), 0, rng_.Range(r.z0, r.z1)};
                float y = rng_.Chance(0.5f) ? rng_.Range(-12.0f, 12.0f) : 90.0f + rng_.Range(-12.0f, 12.0f);
                if (verge && !InVerge(p.x, p.z)) continue;
                if (Fits(p, y, hx, hz, clear))
                {
                    c = p;
                    yaw = y;
                    return true;
                }
            }
        return false;
    }

    void CarpetFrame()
    {
        V3 c;
        float yaw;
        const std::vector<Area> regions = {{14, -19, 46, -11}, {-46, -18, -20, -11}, {-60, -40, 60, -10}};
        if (!FindSpot(regions, 80, 1.5f, 0.4f, 1.6f, c, yaw))
        {
            std::printf("[life] warning: no room for the carpet frame\n");
            return;
        }
        c.y = GroundY(c.x, c.z);
        Frame F = At(c, yaw);
        Begin("carpet_frame", c, yaw, {1.45f, 1.1f, 0.4f}, 0u);
        b_.material = MAT_RUST_METAL;
        b_.seed = rng_.Uniform();
        const float hw = 1.35f, H = 2.05f;
        for (float sx : {-1.0f, 1.0f})
        {
            Rod(F, {sx * hw, -0.05f, 0}, {sx * hw, H + 0.03f, 0}, 0.032f, 8);
            Rod(F, {sx * hw, 0.0f, -0.38f}, {sx * hw, 0.0f, 0.38f}, 0.028f, 6);   // splayed feet
            Rod(F, {sx * hw, 0.0f, -0.35f}, {sx * hw, 0.7f, 0}, 0.022f, 6);
            Rod(F, {sx * hw, 0.0f, 0.35f}, {sx * hw, 0.7f, 0}, 0.022f, 6);
        }
        Rod(F, {-hw - 0.06f, H, 0}, {hw + 0.06f, H, 0}, 0.03f, 8);
        Rod(F, {-hw, 1.15f, 0}, {hw, 1.15f, 0}, 0.025f, 8);
        End();
        // A rug thrown over the top bar, hanging down both sides with soft folds.
        Begin("rug_on_carpet_frame", F.P({0, H, 0}), yaw, {0.85f, 0.6f, 0.15f}, 2u);
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_RUG, rng_.Uniform());
        const float rw = 0.82f, dropF = 1.05f, dropB = 0.82f;
        std::vector<std::vector<V3>> g;
        const int nu = 9, nv = 14;
        for (int j = 0; j <= nv; ++j)
        {
            // Rows from the front hem over the bar to the back hem: five down each side, four round the bar.
            const float r = 0.045f, fj = static_cast<float>(j);
            const float s = j <= 5 ? dropF * fj / 5.0f : (j <= 9 ? dropF + kPi * r * (fj - 5.0f) / 4.0f : dropF + kPi * r + dropB * (fj - 9.0f) / 5.0f);
            const float t = s / (dropF + dropB + kPi * r);
            std::vector<V3> row;
            for (int i = 0; i <= nu; ++i)
            {
                float x = -rw + 0.03f + 2 * rw * static_cast<float>(i) / static_cast<float>(nu);
                const float off = std::max(dropF - s, s - dropF - kPi * r);   // metres below the bar on either side
                float wave = 0.025f * std::sin(x * 7.0f + t * 2.0f) * Clamp(off / 0.4f, 0.0f, 1.0f);   // held flat by the bar
                V3 p;
                if (s < dropF) p = {x, H - dropF + s, r + 0.02f * (1 - s / dropF) + wave};
                else if (s < dropF + kPi * r)
                {
                    float a = (s - dropF) / r;
                    p = {x, H + r * std::sin(a), r * std::cos(a)};
                }
                else
                {
                    float q = s - dropF - kPi * r;
                    p = {x, H - q, -r - 0.015f * (q / dropB) - wave};
                }
                row.push_back(p);
            }
            g.push_back(row);
        }
        const size_t rugV = scene_.mesh.vertices.size();
        Sheet(F, g, {0, 0, 1}, 0.012f);
        // The carpet's own coordinates: metres across, and minus metres along it from the front hem over the bar.
        const float over = kPi * 0.045f, rugLen = dropF + dropB + over;
        for (size_t k = rugV; k < scene_.mesh.vertices.size(); ++k)
        {
            Vertex& v = scene_.mesh.vertices[k];
            const V3 p = F.InvP({v.pos.x, v.pos.y, v.pos.z});
            const float s = p.y > H ? dropF + 0.045f * std::acos(Clamp(p.z / 0.045f, -1.0f, 1.0f))
                                    : (p.z > 0 ? p.y - (H - dropF) : dropF + over + H - p.y);
            v.uv = {p.x + rw, -s};
            v.panelSize = {2 * rw, rugLen};
        }
        End();
        Stamp(c, yaw, 1.5f, 0.45f, 0.6f);
    }

    void LaundryPoles()
    {
        V3 c;
        float yaw;
        const float span = 6.0f;
        const std::vector<Area> regions = {{-46, -18, -20, -11}, {14, -19, 46, -11}, {-60, -40, 60, -10}};
        if (!FindSpot(regions, 80, 0.5f * span + 0.4f, 0.9f, 0.8f, c, yaw))
        {
            std::printf("[life] warning: no room for the laundry poles\n");
            return;
        }
        c.y = GroundY(c.x, c.z);
        Frame F = At(c, yaw);
        Begin("laundry_poles", c, yaw, {0.5f * span, 1.2f, 0.8f}, 0u);
        b_.material = MAT_RUST_METAL;
        b_.seed = rng_.Uniform();
        const float H = 2.3f, arm = 0.75f, kPoleCord = 0.0025f;
        float lean[2] = {rng_.Range(-2.0f, 2.0f), rng_.Range(-4.0f, -1.0f)};
        V3 tips[2][4];
        for (int p = 0; p < 2; ++p)
        {
            float x = (p == 0 ? -0.5f : 0.5f) * span;
            Frame P = F.Child({x, 0, 0}, 0, 0, lean[p]);
            Rod(P, {0, -0.1f, 0}, {0, H, 0}, 0.038f, 8);
            Rod(P, {0, H - 0.05f, -arm}, {0, H - 0.05f, arm}, 0.03f, 6);
            Rod(P, {0, H - 0.45f, -0.0f}, {0, H - 0.07f, -0.5f}, 0.018f, 5);
            Rod(P, {0, H - 0.45f, 0.0f}, {0, H - 0.07f, 0.5f}, 0.018f, 5);
            for (int k = 0; k < 4; ++k)
            {
                float z = -arm + 0.1f + (2 * arm - 0.2f) * static_cast<float>(k) / 3.0f;
                tips[p][k] = F.InvP(P.P({0, H - 0.02f, z}));
            }
        }
        // Lines with sag.
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_ROPE, 0.21f);
        std::vector<std::vector<V3>> lines(4);
        for (int k = 0; k < 4; ++k)
        {
            std::vector<V3> pts;
            std::vector<float> rs;
            float sag = 0.10f + 0.04f * static_cast<float>(k % 2);
            for (int i = 0; i <= 10; ++i)
            {
                float t = static_cast<float>(i) / 10.0f;
                V3 q = Lerp(tips[0][k], tips[1][k], t);
                q.y -= sag * 4 * t * (1 - t);
                pts.push_back(q);
                rs.push_back(kPoleCord);
            }
            lines[static_cast<size_t>(k)] = pts;
            if (k == 2 && rng_.Chance(0.4f)) continue; // one line snapped
            Tube(F, pts, rs, 5, false, false);
        }
        End();
        // A few things left out on the lines: the balconies' generator, in the open yard's wind.
        struct Item { int line; float t0, t1, drop; Washing kind; };
        const Item items[] = {{1, 0.12f, 0.42f, 0.95f, Washing::Sheet}, {1, 0.5f, 0.62f, 0.55f, Washing::Shirt}, {3, 0.3f, 0.45f, 0.5f, Washing::Towel}};
        int idx = 0;
        for (const Item& it : items)
        {
            const auto& L = lines[static_cast<size_t>(it.line)];
            auto OnLine = [&](float t) {
                float f = Clamp(t, 0.0f, 1.0f) * 10.0f;
                size_t i = std::min<size_t>(9, static_cast<size_t>(f));
                return Lerp(L[i], L[i + 1], f - static_cast<float>(i));
            };
            char nm[32];
            std::snprintf(nm, sizeof(nm), "laundry_item_%d", idx++);
            const float len = Length(L[10] - L[0]);
            HungSpec h;
            h.kind = it.kind;
            h.w = std::min(len * (it.t1 - it.t0), it.kind == Washing::Sheet ? 2.1f : 0.54f);
            h.len = it.drop;
            h.maxLen = it.drop + 0.15f;
            h.seed = ClothSeed(CLOTH_LAUNDRY, rng_.Uniform());
            h.side = Normalize(F.D({0, 0, 1}));
            h.lineRadius = kPoleCord;
            h.wind = 1.6f;
            h.roomFront = h.roomBack = 0.4f;
            h.cell = 0.045f;
            V3 mid = F.P(OnLine(0.5f * (it.t0 + it.t1)));
            Begin(nm, mid, yaw, {0.5f * h.w, 0.5f * it.drop, 0.12f}, 2u);
            const uint32_t flags = b_.flags;
            b_.flags |= VF_NO_SNOW;
            HangPiece(b_, [&](float s) { return F.P(OnLine(s / len)); }, len, it.t0 * len, h);
            b_.flags = flags;
            End();
        }
        Stamp(c, yaw, 0.5f * span + 0.3f, 0.9f, 0.4f);
    }

    // ---------------------------------------------------------- front gardens, tyres, boards
    struct Garden { V3 c; float yaw; float hx, hz; };
    std::vector<Garden> gardens_;

    void Fence(const Frame& F, V3 a, V3 bq, uint64_t key, bool posts)
    {
        V3 d = bq - a;
        float len = Length(d);
        if (len < 0.2f) return;
        V3 u = d * (1.0f / len);
        float yaw = std::atan2(-u.z, u.x) / kDeg; // local yaw so that the run's +X follows a->b
        Frame R = F.Child(a, yaw);
        const float hp = 0.72f;
        int n = static_cast<int>(len / 0.15f);
        for (int i = 0; i <= n; ++i)
        {
            float x = std::min(len - 0.04f, 0.04f + static_cast<float>(i) * 0.15f);
            float h = Hash01(key, static_cast<uint64_t>(i), 1);
            if (h < 0.07f) continue; // missing picket
            float tilt = h > 0.93f ? 9.0f * (h - 0.93f) / 0.07f + 4.0f : 0.0f;
            BoxR(R, {x, 0.5f * hp - 0.03f, 0}, {0.035f, 0.5f * hp, 0.01f}, 0, 0, tilt);
            // pointed top
            Frame T = R.Child({x, hp - 0.03f, 0}, 0, 0, tilt);
            Quad(T, {-0.035f, 0, 0.0101f}, {0.035f, 0, 0.0101f}, {0.0005f, 0.05f, 0.0101f}, {-0.0005f, 0.05f, 0.0101f}, {0, 0, 1});
            Quad(T, {-0.035f, 0, -0.0101f}, {0.035f, 0, -0.0101f}, {0.0005f, 0.05f, -0.0101f}, {-0.0005f, 0.05f, -0.0101f}, {0, 0, -1});
        }
        for (float y : {0.18f, 0.55f}) Box(R, {0.5f * len, y, -0.025f}, {0.5f * len, 0.03f, 0.012f});
        if (posts)
            for (float x : {0.03f, len - 0.03f}) Box(R, {x, 0.4f, -0.04f}, {0.04f, 0.45f, 0.04f});
    }

    void FrontGardens()
    {
        const int want = std::clamp(cfg_.Int("life", "front_gardens", 3), 0, 6);
        if (site_.footprints.empty()) return;
        const Footprint& m = site_.footprints[0];
        const V3 d = m.courtyardDir;
        if (std::fabs(d.z) < 0.5f) return;               // gardens are laid out for a block facing +-Z
        const float face = d.z < 0 ? m.area.z0 : m.area.z1; // facade line
        const float sgn = d.z < 0 ? -1.0f : 1.0f;            // outward along z
        const float depth = std::min(2.3f, vergeW_ - 0.5f);
        std::vector<std::pair<float, float>> spans;
        for (const V3& e : site_.entrances)
        {
            if (std::fabs(e.z - face) > 1.0f) continue;
            for (float side : {-1.0f, 1.0f})
                for (float L : {7.0f, 5.5f, 4.0f})
                {
                    float xa = side > 0 ? e.x + 2.0f : e.x - 2.0f - L, xb = xa + L;
                    spans.push_back({xa, xb});
                }
        }
        int made = 0;
        std::vector<char> used(spans.size(), 0);
        // Visit spans in a shuffled order, try the longest per slot first.
        std::vector<size_t> order;
        for (size_t i = 0; i < spans.size(); i += 3) order.push_back(i);
        for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[static_cast<size_t>(rng_.NextU64() % i)]);
        for (size_t oi : order)
        {
            if (made >= want) break;
            for (size_t k = oi; k < oi + 3; ++k)
            {
                float xa = spans[k].first, xb = spans[k].second;
                V3 c{0.5f * (xa + xb), 0, face + sgn * (0.5f * depth + 0.15f)};
                float hx = 0.5f * (xb - xa), hz = 0.5f * depth - 0.15f;
                if (!Fits(c, 0, hx, hz, 0.15f)) continue;
                Garden gd{c, 0, hx, 0.5f * depth};
                gardens_.push_back(gd);
                uint64_t key = HashU(seed_, 70, static_cast<uint64_t>(made));
                char nm[32];
                std::snprintf(nm, sizeof(nm), "front_garden_fence_%d", made);
                Frame F = At({c.x, 0.06f, face}, 0);
                Begin(nm, F.t, 0, {hx, 0.4f, 0.5f * depth}, 0u);
                b_.material = MAT_FRAME;
                Paint p = Hash01(key, 3) < 0.5f ? PAINT_BROWN : (Hash01(key, 3) < 0.8f ? PAINT_WHITE : PAINT_GREY);
                b_.seed = PaintSeed(rng_, p);
                const float zo = sgn * depth, zw = sgn * 0.08f;
                Fence(F, {-hx, 0, zw}, {-hx, 0, zo}, HashU(key, 1), true);
                Fence(F, {-hx, 0, zo}, {hx, 0, zo}, HashU(key, 2), true);
                Fence(F, {hx, 0, zo}, {hx, 0, zw}, HashU(key, 3), true);
                // A dead shrub and dry stalks inside.
                b_.material = MAT_BARK;
                b_.seed = rng_.Uniform();
                V3 sh{rng_.Range(-hx + 0.8f, hx - 0.8f), 0, sgn * rng_.Range(0.7f, depth - 0.6f)};
                for (int s = 0; s < 6; ++s)
                {
                    float a = static_cast<float>(s) * 1.05f + rng_.Range(0, 0.5f);
                    V3 tip = sh + V3{0.35f * std::cos(a), rng_.Range(0.6f, 1.0f), 0.35f * std::sin(a)};
                    Tube(F, {sh, Lerp(sh, tip, 0.5f) + V3{0, 0.05f, 0}, tip}, {0.018f, 0.011f, 0.004f}, 4, false, false);
                }
                End();
                Stamp(c, 0, hx, 0.5f * depth, 0.2f);
                ++made;
                break;
            }
        }
    }

    void TyreRing(const Frame& F, bool turned)
    {
        constexpr int segments = 64, sides = 12;
        // Tread shoulders, two sidewalls and the inner bead come from one
        // closed section. Turning out the upper bead lifts the swan wings.
        constexpr float2 profile[sides] = {
            {0.380f, 0.024f}, {0.398f, 0.051f}, {0.400f, 0.094f}, {0.391f, 0.139f},
            {0.364f, 0.169f}, {0.294f, 0.185f}, {0.244f, 0.162f}, {0.236f, 0.146f},
            {0.254f, 0.098f}, {0.251f, 0.028f}, {0.271f, 0.011f}, {0.342f, 0.010f},
        };
        auto point = [&](int i, int j) {
            const float phi = 2.0f * kPi * static_cast<float>(i) / segments;
            const float c = std::cos(phi), s = std::sin(phi);
            const float lip = j >= 4 && j <= 8 ? 1.0f : (j == 3 ? 0.33f : 0.0f);
            const float wing = turned ? std::pow(std::fabs(s), 2.2f) : 0.0f;
            const float tail = turned ? std::pow(std::max(0.0f, -c), 10.0f) : 0.0f;
            const float tread = j >= 1 && j <= 3 && (i + j) % 4 == 0 ? -0.009f : 0.0f;
            const float radius = profile[j].x + lip * wing * 0.052f + tread;
            const float y = profile[j].y + lip * (0.16f * wing + 0.13f * tail);
            return V3{radius * c, y, radius * s * (turned ? 0.89f : 1.0f)};
        };
        SmoothStrip(F, segments, sides, true, true, 2.0f * kPi * 0.40f, 0.55f, point);
    }

    void TyrePlanter(const std::string& name, V3 p, uint64_t key)
    {
        const float yaw = 360.0f * Hash01(key, 1);
        const Frame F = At(p, yaw);
        Begin(name, p, 0, {0.4f, 0.12f, 0.4f}, 2u);
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_PAINTED, Hash01(key, 2));
        TyreRing(F, false);
        b_.material = MAT_DIRT;
        b_.seed = Hash01(key, 3);
        std::vector<V3> disc;
        for (int i = 0; i < 24; ++i)
        {
            float a = -2.0f * kPi * static_cast<float>(i) / 24.0f;
            disc.push_back({0.249f * std::cos(a), 0.14f, 0.249f * std::sin(a)});
        }
        Fan(F, disc, {0, 1, 0});
        End();
    }

    void TyreSwan(const std::string& name, V3 p, float yaw)
    {
        const Frame F = At(p, yaw);
        Begin(name, p, yaw, {0.51f, 0.4f, 0.39f}, 2u);
        // White paint brushed over rubber: it goes first where the tread stands proud (extra.y).
        b_.material = MAT_FRAME;
        b_.seed = PaintSeed(rng_, PAINT_WHITE);
        const float3 white{0.66f, 0.65f, 0.61f}, beak{0.50f, 0.13f, 0.035f};
        size_t first = Vertices();
        TyreRing(F, true);
        Enamel(first, white, 0.82f, -1, 0, [](size_t n) {
            const int i = static_cast<int>(n) / 13, j = static_cast<int>(n) % 13 % 12;
            if (j >= 1 && j <= 3) return (i + j) % 4 == 0 ? 0.0f : 0.95f;   // groove, tread block
            return j == 4 || j == 0 ? 0.55f : 0.2f;                         // shoulders, walls
        });
        AlongStrip(first, 13);
        first = Vertices();

        // The neck is a flat strip of tread, sprung into an S. Its crown
        // has a rounded rectangular section, with the cut edges in view.
        constexpr int segments = 36, sides = 10;
        const V3 anchors[] = {{0.315f, 0.125f, 0}, {0.396f, 0.33f, 0}, {0.313f, 0.61f, 0},
                              {0.388f, 0.735f, 0}, {0.515f, 0.692f, 0}};
        auto centre = [&](int i) {
            const float t = std::clamp(static_cast<float>(i), 0.0f, 36.0f) / 9.0f;
            const int k = std::min(static_cast<int>(t), 3);
            const float f = t - k, f2 = f * f, f3 = f2 * f;
            const V3 a = anchors[std::max(0, k - 1)], b = anchors[k];
            const V3 c = anchors[k + 1], d = anchors[std::min(4, k + 2)];
            return (b * 2.0f + (c - a) * f + (a * 2.0f - b * 5.0f + c * 4.0f - d) * f2 +
                    (b * 3.0f - a - c * 3.0f + d) * f3) * 0.5f;
        };
        constexpr float2 section[sides] = {
            {0.50f, 0.0f}, {0.46f, -0.37f}, {0.30f, -0.5f}, {-0.30f, -0.5f}, {-0.46f, -0.37f},
            {-0.50f, 0.0f}, {-0.46f, 0.37f}, {-0.30f, 0.5f}, {0.30f, 0.5f}, {0.46f, 0.37f},
        };
        auto point = [&](int i, int j) {
            const V3 tangent = Normalize(centre(i + 1) - centre(i - 1));
            const V3 normal{tangent.y, -tangent.x, 0};
            const float t = static_cast<float>(i) / segments;
            const float width = 0.13f * (1.0f - 0.60f * t) *
                                (1.0f - 0.73f * std::clamp((t - 0.84f) / 0.16f, 0.0f, 1.0f));
            const float groove = i % 4 == 1 && t < 0.84f && (j == 0 || j == 1 || j == 9) ? 0.002f : 0.0f;
            return centre(i) + normal * (section[j].x * (0.016f - 0.004f * t) - groove) +
                   V3{0, 0, section[j].y * width};
        };
        SmoothStrip(F, segments, sides, false, true, 0.94f, 0.14f, point);
        std::vector<V3> tip;
        for (int j = 0; j < sides; ++j) tip.push_back(point(segments, j));
        const size_t cut = Vertices() - first;
        Fan(F, tip, Normalize(centre(segments) - centre(segments - 1)));
        Enamel(first, white, 0.82f, -1, 0, [cut](size_t n) {
            const int i = static_cast<int>(n) / 11, j = static_cast<int>(n) % 11 % 10;
            if (n >= cut) return 0.5f;
            return j == 2 || j == 3 || j == 7 || j == 8 ? 0.8f : (i % 4 == 1 ? 0.0f : 0.45f);   // cut edges, grooves, face
        });
        AlongStrip(first, 11);
        auto& vs = b_.mesh().vertices;
        for (size_t n = 0; first + n < vs.size(); ++n)
            if (n >= cut || n / 11 >= 32) vs[first + n].windowRect = {beak.x, beak.y, beak.z, 0.75f};
        End();
    }

    void TyreDecor()
    {
        const int want = std::clamp(cfg_.Int("life", "tyre_decor", 5), 0, 8);
        int made = 0, swans = 0;
        // First inside the front gardens, then along the verge beside entrances.
        std::vector<V3> cand;
        for (const Garden& g : gardens_)
            for (int i = 0; i < 6; ++i)
                cand.push_back(g.c + V3{rng_.Range(-g.hx + 0.6f, g.hx - 0.6f), 0, rng_.Range(-g.hz + 0.55f, g.hz - 0.55f)});
        for (const V3& e : site_.entrances)
            for (int i = 0; i < 6; ++i)
            {
                float s = rng_.Chance(0.5f) ? 1.0f : -1.0f;
                cand.push_back(e + V3{s * rng_.Range(2.2f, 6.0f), 0, rng_.Range(-2.5f, -0.9f) * (e.z < 40 ? 1.0f : -1.0f)});
            }
        std::vector<V3> placed;
        for (const V3& c : cand)
        {
            if (made >= want) break;
            bool inGarden = false;
            for (const Garden& g : gardens_)
                if (InA({g.c.x - g.hx, g.c.z - g.hz, g.c.x + g.hx, g.c.z + g.hz}, c.x, c.z, 0)) inGarden = true;
            bool nearOther = false;
            for (const V3& q : placed)
                if (Length(q - c) < 1.0f) nearOther = true;
            if (nearOther) continue;
            // Garden interiors are stamped already; test them only against the site rules.
            bool ok = inGarden ? !Blocked(c.x, c.z, 0.45f, false) : Fits(c, 0, 0.42f, 0.42f, 0.1f);
            if (!ok) continue;
            V3 p{c.x, GroundY(c.x, c.z) - 0.03f, c.z};
            uint64_t key = HashU(seed_, 80, static_cast<uint64_t>(made));
            char nm[32];
            bool swan = (made % 2 == 1) || (made == want - 1 && swans == 0);
            if (swan)
            {
                std::snprintf(nm, sizeof(nm), "tyre_swan_%d", swans++);
                TyreSwan(nm, p, rng_.Range(0, 360));
            }
            else
            {
                std::snprintf(nm, sizeof(nm), "tyre_planter_%d", made - swans);
                TyrePlanter(nm, p, key);
            }
            placed.push_back(c);
            if (!inGarden) Stamp(c, 0, 0.42f, 0.42f, 0.1f);
            ++made;
        }
    }

    void NoticeBoards()
    {
        int idx = 0;
        for (size_t fi = 0; fi < site_.footprints.size(); ++fi)
        {
            const Footprint& f = site_.footprints[fi];
            const V3 d = f.courtyardDir;
            const V3 right = Normalize(Cross({0, 1, 0}, d)); // as seen facing the door
            for (const V3& e : site_.entrances)
            {
                // Entrances of this footprint lie on its courtyard facade line.
                const float lineDist = std::fabs(d.z) > 0.5f ? std::fabs(e.z - (d.z < 0 ? f.area.z0 : f.area.z1))
                                                               : std::fabs(e.x - (d.x < 0 ? f.area.x0 : f.area.x1));
                if (lineDist > 1.0f) continue;
                uint64_t key = HashU(seed_, 90, static_cast<uint64_t>(idx));
                const float side = Hash01(key, 1) < 0.5f ? -1.0f : 1.0f;
                // Stair tower front: 0.3 m proud of the facade; the entrance point sits 0.08 m behind it.
                V3 c = e + d * (0.08f + 0.3f + 0.013f) + right * (side * 1.08f);
                c.y = 1.62f;
                float yaw = std::atan2(-d.z, d.x) / kDeg - 90.0f; // local +Z = d (out of the wall)
                Frame F = At(c, yaw);
                char nm[32];
                std::snprintf(nm, sizeof(nm), "notice_board_%d", idx);
                Begin(nm, c, yaw, {0.27f, 0.33f, 0.012f}, 4u);
                b_.material = MAT_FRAME;
                b_.seed = PaintSeed(rng_, Hash01(key, 2) < 0.6f ? PAINT_BROWN : PAINT_GREY);
                Box(F, {0, 0, 0}, {0.27f, 0.33f, 0.012f}, F_NZ);
                b_.material = MAT_CLOTH;
                int np = 3 + static_cast<int>(Hash01(key, 3) * 3.0f);
                for (int k = 0; k < np; ++k)
                {
                    b_.seed = ClothSeed(CLOTH_PAPER, Hash01(key, 10, static_cast<uint64_t>(k)));
                    float pw = 0.07f + 0.04f * Hash01(key, 11, static_cast<uint64_t>(k)), ph = 0.09f + 0.04f * Hash01(key, 12, static_cast<uint64_t>(k));
                    float px = -0.15f + 0.3f * Hash01(key, 13, static_cast<uint64_t>(k)), py = -0.2f + 0.4f * Hash01(key, 14, static_cast<uint64_t>(k));
                    float rot = 10.0f * (Hash01(key, 15, static_cast<uint64_t>(k)) - 0.5f);
                    float cr = std::cos(rot * kDeg), sr = std::sin(rot * kDeg);
                    float zz = 0.0125f + 0.001f * static_cast<float>(k);
                    auto Pt = [&](float u, float v) { return V3{px + u * cr - v * sr, py + u * sr + v * cr, zz}; };
                    Quad(F, Pt(-pw, -ph), Pt(pw, -ph), Pt(pw, ph), Pt(-pw, ph), {0, 0, 1});
                }
                End();
                ++idx;
            }
        }
    }

    // ---------------------------------------------------------- kiosk
    void Kiosk()
    {
        V3 c;
        float yaw = 0;
        const float hx = 1.3f, hz = 1.0f;
        std::vector<std::pair<V3, float>> cand;
        const Area& sq = site_.square;
        if (sq.x1 > sq.x0)
        {
            for (int i = 0; i < 40; ++i) cand.push_back({{sq.x1 + rng_.Range(2.5f, 6.0f), 0, rng_.Range(sq.z0, sq.z1)}, -90.0f});
            for (int i = 0; i < 40; ++i) cand.push_back({{rng_.Range(sq.x0, sq.x1), 0, sq.z0 - rng_.Range(2.5f, 6.0f)}, 180.0f});
            for (int i = 0; i < 40; ++i) cand.push_back({{sq.x0 - rng_.Range(2.5f, 6.0f), 0, rng_.Range(sq.z0, sq.z1)}, 90.0f});
        }
        for (int i = 0; i < 80; ++i) cand.push_back({{rng_.Range(-50.0f, 50.0f), 0, rng_.Range(-55.0f, -12.0f)}, rng_.Range(0, 360)});
        bool found = false;
        for (const auto& [p, y] : cand)
        {
            // Local +Z is the front (serving window): turn the facing so +Z points at the square.
            float yy = y + 180.0f;
            if (Fits(p, yy, hx + 0.1f, hz + 0.1f, 0.6f))
            {
                c = p;
                yaw = yy;
                found = true;
                break;
            }
        }
        if (!found)
        {
            std::printf("[life] warning: no room for the kiosk\n");
            return;
        }
        Frame F = At(c, yaw);
        Begin("kiosk", c, yaw, {hx, 1.3f, hz}, 0u);
        b_.material = MAT_CONCRETE;
        b_.seed = rng_.Uniform();
        Box(F, {0, 0.06f, 0}, {hx + 0.12f, 0.09f, hz + 0.12f}, F_NY);
        // Painted sheet-metal box.
        b_.material = MAT_FRAME;
        b_.seed = PaintSeed(rng_, PAINT_WHITE);
        const float y0 = 0.15f, H = 2.35f;
        Box(F, {0, y0 + 0.45f, 0}, {hx, 0.45f, hz}, F_NY);                  // lower body
        Box(F, {0, y0 + 2.1f, 0}, {hx, 0.25f, hz}, F_NY);                    // fascia band
        Box(F, {0, y0 + 1.5f, -0.2f}, {hx, 0.35f, hz - 0.2f}, F_NY | F_PY);  // back half behind the window band
        for (float sx : {-1.0f, 1.0f}) Box(F, {sx * (hx - 0.06f), y0 + 1.5f, 0.6f}, {0.06f, 0.35f, 0.4f}, F_NY | F_PY);
        // Roller shutter over the window band.
        b_.material = MAT_RUST_METAL;
        b_.seed = rng_.Uniform();
        for (int i = 0; i < 10; ++i)
        {
            float y = y0 + 0.93f + 0.07f * static_cast<float>(i);
            Box(F, {0, y + 0.03f, hz - 0.05f}, {hx - 0.12f, 0.033f, 0.012f}, 0);
        }
        Box(F, {0, y0 + 1.88f, hz - 0.02f}, {hx - 0.06f, 0.06f, 0.06f});     // shutter box
        // Serving hatch shelf and a padlock.
        Box(F, {0, y0 + 0.93f, hz + 0.08f}, {hx - 0.1f, 0.02f, 0.12f});
        Box(F, {0.5f, y0 + 0.85f, hz + 0.02f}, {0.03f, 0.04f, 0.015f});
        // Side door with a hasp.
        Box(F, {hx + 0.008f, y0 + 1.0f, -0.25f}, {0.008f, 0.95f, 0.4f}, F_NX);
        Box(F, {hx + 0.03f, y0 + 1.05f, 0.1f}, {0.02f, 0.05f, 0.02f});
        // Flat roof with an overhang, sign board above the front.
        b_.material = MAT_ROOF;
        b_.seed = rng_.Uniform();
        Box(F, {0, y0 + H + 0.04f, 0.1f}, {hx + 0.18f, 0.04f, hz + 0.3f});
        b_.material = MAT_CLOTH;
        b_.seed = ClothSeed(CLOTH_PAINTED, rng_.Uniform());
        Box(F, {0, y0 + 2.1f, hz + 0.02f}, {hx - 0.15f, 0.17f, 0.015f}, F_NZ);
        End();
        Stamp(c, yaw, hx + 0.2f, hz + 0.3f, 0.6f);
    }

    // ---------------------------------------------------------- bicycle frame chained to a railing
    void BikeAtRailing()
    {
        if (site_.footprints.empty() || lanes_.empty()) return;
        const float len = 2.4f;
        // On the verge beside an entrance, parallel to the facade.
        std::vector<V3> cand;
        for (const V3& e : site_.entrances)
            for (int i = 0; i < 10; ++i)
            {
                float s = (i % 2) ? 1.0f : -1.0f;
                float zz = e.z < 40 ? -rng_.Range(1.8f, 2.4f) : rng_.Range(1.8f, 2.4f);
                cand.push_back(e + V3{s * rng_.Range(2.4f, 7.0f), 0, zz});
            }
        for (const V3& p : cand)
        {
            if (!InVerge(p.x, p.z)) continue;
            if (!Fits(p, 0, 0.5f * len + 0.1f, 0.35f, 0.15f)) continue;
            Frame F = At({p.x, GroundY(p.x, p.z), p.z}, 0);
            Begin("pipe_railing", F.t, 0, {0.5f * len, 0.45f, 0.05f}, 0u);
            b_.material = MAT_RUST_METAL;
            b_.seed = rng_.Uniform();
            for (float x : {-0.5f * len, 0.5f * len}) Rod(F, {x, -0.1f, 0}, {x, 0.88f, 0}, 0.03f, 8);
            Rod(F, {-0.5f * len - 0.04f, 0.86f, 0}, {0.5f * len + 0.04f, 0.86f, 0}, 0.025f, 8);
            Rod(F, {-0.5f * len, 0.45f, 0}, {0.5f * len, 0.45f, 0}, 0.02f, 6);
            End();
            // The frame leans against the rail on the courtyard side, front wheel gone, nose on the ground.
            const float side = p.z < 40 ? -1.0f : 1.0f;
            Frame B = F.Child({0.15f, 0.0f, side * 0.17f}, 180.0f + rng_.Range(-4.0f, 4.0f), 0, 0);
            Frame R = B.Child({-0.52f, 0.33f, 0}, 0, -15.0f, side * 9.0f);   // pivot at the rear axle
            Begin("bicycle_frame", F.P({0.15f, 0.45f, side * 0.2f}), 180.0f, {0.6f, 0.45f, 0.25f}, 2u);
            b_.material = MAT_FRAME;
            b_.seed = PaintSeed(rng_, PAINT_BROWN);
            auto L = [](float x, float y, float z = 0) { return V3{x + 0.52f, y - 0.33f, z}; }; // frame coords about the rear axle
            const float r = 0.016f;
            V3 BB = L(0, 0.28f), ST = L(-0.12f, 0.85f), HT = L(0.5f, 0.85f), HB = L(0.53f, 0.7f), FA = L(0.6f, 0.33f);
            Rod(R, HB, BB, r);
            Rod(R, ST, HT, r);
            Rod(R, BB, ST + V3{-0.03f, 0.12f, 0}, r);
            Rod(R, HB, HT, 0.02f);
            for (float zs : {-0.06f, 0.06f})
            {
                Rod(R, BB, L(0, 0.33f, zs), 0.011f);
                Rod(R, ST, L(0, 0.33f, zs), 0.011f);
                Rod(R, HB, FA + V3{0, 0, zs * 0.8f}, 0.013f);
            }
            Rod(R, HT, HT + V3{-0.03f, 0.1f, 0}, 0.014f);
            Rod(R, HT + V3{-0.05f, 0.1f, -0.26f}, HT + V3{-0.05f, 0.1f, 0.26f}, 0.012f);
            // Rear rim (no tyre) at the axle.
            b_.material = MAT_RUST_METAL;
            Frame Wf = R.Child({0, 0, 0}, 0, 0, 90.0f);
            Torus(Wf, {0, 0, 0}, 0.31f, 0.014f, 24, 4, [](V3 q, float, float) { return q; });
            Rod(R, {0, 0, -0.06f}, {0, 0, 0.06f}, 0.02f);
            // Chain from the seat tube around the railing post, with a padlock.
            V3 a = R.P(Lerp(BB, ST, 0.45f)), bq = F.P({0.5f * len, 0.5f, 0});
            for (int k = 0; k < 7; ++k)
            {
                V3 q = Lerp(a, bq, static_cast<float>(k) / 6.0f);
                q.y -= 0.06f * std::sin(kPi * static_cast<float>(k) / 6.0f);
                Frame Lk = At(q, static_cast<float>(k) * 47.0f, 0, (k % 2) ? 90.0f : 0.0f);
                Torus(Lk, {0, 0, 0}, 0.022f, 0.005f, 8, 4, [](V3 q2, float, float) { return q2; });
            }
            Frame Pl = At(bq + V3{0, -0.08f, side * 0.06f}, 0);
            Box(Pl, {0, 0, 0}, {0.025f, 0.03f, 0.012f});
            End();
            Stamp(p, 0, 0.5f * len + 0.2f, 0.45f, 0.1f);
            return;
        }
        std::printf("[life] warning: no room for the railing and bicycle\n");
    }

    // ---------------------------------------------------------- stray cats' corner
    void CatCorner()
    {
        if (site_.footprints.empty()) return;
        const Footprint& m = site_.footprints[0];
        if (std::fabs(m.courtyardDir.z) < 0.5f) return;
        const float face = m.courtyardDir.z < 0 ? m.area.z0 : m.area.z1, sgn = m.courtyardDir.z < 0 ? -1.0f : 1.0f;
        for (int i = 0; i < 60; ++i)
        {
            V3 c{rng_.Range(m.area.x0 + 2.0f, m.area.x1 - 2.0f), 0, face + sgn * 0.55f};
            if (!Fits(c, 0, 0.8f, 0.3f, 0.1f)) continue;
            const float gy = GroundY(c.x, c.z);
            Frame F = At({c.x, gy, c.z}, 0);
            // Cardboard box shelter against the plinth, opening facing out.
            Begin("cat_box", F.P({-0.35f, 0, 0}), 0, {0.24f, 0.17f, 0.2f}, 2u);
            b_.material = MAT_CLOTH;
            b_.seed = ClothSeed(CLOTH_REFUSE, 0.11f);
            Frame Bx = F.Child({-0.35f, 0.0f, 0}, rng_.Range(-8.0f, 8.0f));
            Box(Bx, {0, 0.17f, 0}, {0.24f, 0.17f, 0.2f}, FaceBitOf({0, 0, sgn}));
            Quad(Bx, {-0.24f, 0.34f, sgn * 0.2f}, {0.24f, 0.34f, sgn * 0.2f}, {0.24f, 0.36f, sgn * 0.38f}, {-0.24f, 0.36f, sgn * 0.38f}, {0, 1, 0});
            Quad(Bx, {-0.24f, 0.3399f, sgn * 0.2f}, {0.24f, 0.3399f, sgn * 0.2f}, {0.24f, 0.3599f, sgn * 0.38f}, {-0.24f, 0.3599f, sgn * 0.38f}, {0, -1, 0});
            // Inside of the open face.
            Quad(Bx, {-0.23f, 0.01f, -sgn * 0.19f}, {0.23f, 0.01f, -sgn * 0.19f}, {0.23f, 0.33f, -sgn * 0.19f}, {-0.23f, 0.33f, -sgn * 0.19f}, {0, 0, sgn});
            End();
            for (int k = 0; k < 2; ++k)
            {
                char nm[24];
                std::snprintf(nm, sizeof(nm), "cat_bowl_%d", k);
                V3 bp = F.P({0.15f + 0.3f * static_cast<float>(k), 0, sgn * 0.05f});
                Begin(nm, bp, 0, {0.08f, 0.03f, 0.08f}, 2u);
                b_.material = MAT_RUST_METAL;
                b_.seed = rng_.Uniform();
                CylY(At(bp, 0), {0, -0.01f, 0}, 0.075f, 0.045f, 10, true, true);
                End();
            }
            Stamp(c, 0, 0.8f, 0.3f, 0.1f);
            return;
        }
    }
};

} // namespace

void BuildCourtyardLife(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene,
                        std::vector<CourtyardObject>* objects, std::vector<CarBuild>* cars)
{
    Life life(cfg, site, b, scene, objects, cars);
    life.Run();
}

} // namespace sw::geo

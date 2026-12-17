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
#include "geometry/scenery_parts.h"
#include <algorithm>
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
         std::vector<CourtyardObject>* objects)
        : cfg_(cfg), site_(site), b_(b), scene_(scene), objects_(objects),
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
        Cars();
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
        std::printf("[life] %zu objects (%d cars, %d on lanes), %zu verts / %zu tris\n", objectCount_, cars_, laneCars_,
                    scene_.mesh.vertices.size() - vStart_, (scene_.mesh.indices.size() - firstIndex) / 3);
    }

private:
    const Config& cfg_;
    const ScenerySite& site_;
    MeshBuilder& b_;
    SceneGeometry& scene_;
    std::vector<CourtyardObject>* objects_;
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
    // Double-sided sheet over a grid of points pts[j][i] (cloth). offset separates the two faces.
    void Sheet(const Frame& F, const std::vector<std::vector<V3>>& g, V3 frontHint, float offset)
    {
        for (size_t j = 0; j + 1 < g.size(); ++j)
            for (size_t i = 0; i + 1 < g[j].size(); ++i)
            {
                V3 a = g[j][i], bq = g[j][i + 1], cq = g[j + 1][i + 1], d = g[j + 1][i];
                V3 n = Normalize(Cross(cq - a, d - bq));
                if (Dot(n, frontHint) < 0) n = -n;
                V3 o = n * (0.5f * offset);
                Quad(F, a + o, bq + o, cq + o, d + o, n);
                Quad(F, a - o, bq - o, cq - o, d - o, -n);
            }
    }

    // ---------------------------------------------------------- cars
    struct CarSpec
    {
        bool hatch = false;
        float paint = 0;     // MAT_FRAME seed
        int state = 0;       // 0 parked, 1 wreck on blocks, 2 under a cover, 3 snowed in, 4 abandoned on a flat
        float len = 4.0f;
    };
    struct CarShape
    {
        float L, xr, xf, xwF, xwR, R = 0.29f, Ra = 0.37f, W = 0.80f, xc, roofY = 1.40f;
        bool hatch;
    };
    static float Clamp01(float v) { return Clamp(v, 0.0f, 1.0f); }
    static float Piece(const std::vector<std::pair<float, float>>& k, float x)
    {
        if (x <= k.front().first) return k.front().second;
        for (size_t i = 1; i < k.size(); ++i)
            if (x <= k[i].first)
            {
                float t = (x - k[i - 1].first) / std::max(1e-5f, k[i].first - k[i - 1].first);
                return LerpF(k[i - 1].second, k[i].second, t);
            }
        return k.back().second;
    }
    float BodyBottom(const CarShape& s, float x) const
    {
        float yb = 0.27f;
        if (x > s.xf - 0.16f) yb = LerpF(0.27f, 0.36f, Clamp01((x - (s.xf - 0.16f)) / 0.16f));
        if (x < s.xr + 0.16f) yb = LerpF(0.27f, 0.38f, Clamp01((s.xr + 0.16f - x) / 0.16f));
        for (float xw : {s.xwF, s.xwR})
        {
            float d = x - xw;
            if (std::fabs(d) < s.Ra) yb = std::max(yb, 0.30f + std::sqrt(std::max(0.0f, s.Ra * s.Ra - d * d)));
        }
        return yb;
    }
    float BodyTop(const CarShape& s, float x) const
    {
        std::vector<std::pair<float, float>> k;
        if (s.hatch)
            k = {{s.xr, 0.74f}, {s.xr + 0.06f, 0.88f}, {s.xr + 0.2f, 0.92f}, {s.xc, 0.91f}, {s.xf - 0.32f, 0.83f}, {s.xf - 0.08f, 0.76f}, {s.xf, 0.6f}};
        else
            k = {{s.xr, 0.72f}, {s.xr + 0.08f, 0.87f}, {s.xr + 0.3f, 0.93f}, {s.xr + 1.0f, 0.93f}, {s.xc, 0.91f}, {s.xf - 0.32f, 0.83f}, {s.xf - 0.08f, 0.76f}, {s.xf, 0.6f}};
        return Piece(k, x);
    }
    float BodyHalfW(const CarShape& s, float x) const
    {
        float e = std::min(x - s.xr, s.xf - x);
        return s.W - 0.06f * (1.0f - Clamp01(e / 0.3f));
    }
    // Rounded-rectangle cross-section (z, y) with 12 points, counter-clockwise from the right side.
    static void Section(float w, float yb, float yt, std::vector<V3>& out, float x)
    {
        out.clear();
        float rt = std::min(0.10f, (yt - yb) * 0.3f), rb = std::min(0.05f, (yt - yb) * 0.2f);
        struct C { float cz, cy, r, a0; } cs[4] = {{w - rt, yt - rt, rt, 0}, {-w + rt, yt - rt, rt, 90}, {-w + rb, yb + rb, rb, 180}, {w - rb, yb + rb, rb, 270}};
        for (const C& c : cs)
            for (int k = 0; k < 3; ++k)
            {
                float a = (c.a0 + 45.0f * static_cast<float>(k)) * kDeg;
                out.push_back({x, c.cy + c.r * std::sin(a), c.cz + c.r * std::cos(a)});
            }
    }
    void Loft(const Frame& F, const std::vector<std::vector<V3>>& rings, bool closed, bool capA, bool capB)
    {
        const size_t n = rings[0].size();
        for (size_t s = 0; s + 1 < rings.size(); ++s)
        {
            const auto& A = rings[s];
            const auto& B = rings[s + 1];
            float yc = 0;
            for (const V3& p : A) yc += p.y;
            yc /= static_cast<float>(n);
            for (size_t k = 0; k + (closed ? 0 : 1) < n; ++k)
            {
                size_t k1 = (k + 1) % n;
                V3 m = (A[k] + A[k1] + B[k] + B[k1]) * 0.25f;
                V3 hint{0, m.y - yc, m.z};
                if (Length(Cross(B[k1] - A[k], B[k] - A[k1])) < 1e-6f) continue;
                Quad(F, A[k], A[k1], B[k1], B[k], hint);
            }
        }
        if (capA) Fan(F, rings.front(), {rings.front()[0].x < rings.back()[0].x ? -1.0f : 1.0f, 0, 0});
        if (capB) Fan(F, rings.back(), {rings.front()[0].x < rings.back()[0].x ? 1.0f : -1.0f, 0, 0});
    }
    // Window pane on a loft face: bilinear between corners, inset (u along stations, v around), offset out.
    void Pane(const Frame& F, V3 c00, V3 c10, V3 c11, V3 c01, float u0, float u1, float v0, float v1, V3 outHint)
    {
        auto Bl = [&](float u, float v) { return Lerp(Lerp(c00, c10, u), Lerp(c01, c11, u), v); };
        V3 p0 = Bl(u0, v0), p1 = Bl(u1, v0), p2 = Bl(u1, v1), p3 = Bl(u0, v1);
        V3 n = Normalize(Cross(p2 - p0, p3 - p1));
        if (Dot(n, outHint) < 0) n = -n;
        V3 o = n * 0.008f;
        Quad(F, p0 + o, p1 + o, p2 + o, p3 + o, n);
    }

    void Wheel(const Frame& F, float xw, float R, float zIn, float zOut, float sideSign, bool hub)
    {
        b_.material = MAT_SEALANT;
        b_.seed = rng_.Uniform();
        Cyl(F, {xw, R, 0}, R, zIn, zOut, 14);
        if (hub)
        {
            b_.material = MAT_RUST_METAL;
            Cyl(F, {xw, R, 0}, 0.15f, zOut - 0.02f * sideSign, zOut + 0.008f * sideSign, 10, false, true);
        }
    }

    void BuildCar(const std::string& name, V3 pos, float yaw, const CarSpec& sp, bool onLane)
    {
        CarShape s;
        s.hatch = sp.hatch;
        s.L = sp.len;
        s.xf = 0.5f * s.L;
        s.xr = -0.5f * s.L;
        s.xwF = s.xf - 0.80f;
        s.xwR = s.xr + (s.hatch ? 0.66f : 0.84f);
        s.xc = s.xf - 1.42f;
        const bool wreck = sp.state == 1, covered = sp.state == 2, snowed = sp.state == 3, flat = sp.state == 4;
        float lift = wreck ? 0.12f : 0.0f;
        float pitch = flat ? -1.3f : (wreck ? 0.6f : rng_.Range(-0.3f, 0.3f));
        float roll = flat ? -2.0f : (wreck ? 1.0f : 0.0f);
        Frame F = At(pos + V3{0, lift, 0}, yaw, pitch, roll);
        Begin(name, pos, yaw, {0.5f * s.L, 0.75f, s.W}, 2u | (onLane ? 1u : 0u));

        // Stations along the body: dense through the wheel arches.
        std::vector<float> xs = {s.xr, s.xr + 0.06f, s.xr + 0.16f, s.xr + 0.3f, s.xc, s.xf - 0.32f, s.xf - 0.16f, s.xf - 0.08f, s.xf};
        if (!s.hatch) xs.push_back(s.xr + 1.0f);
        for (float xw : {s.xwF, s.xwR})
            for (int k = -4; k <= 4; ++k) xs.push_back(xw + s.Ra * static_cast<float>(k) / 4.0f);
        std::sort(xs.begin(), xs.end());
        std::vector<float> ux;
        for (float x : xs)
            if (ux.empty() || x - ux.back() > 0.02f) ux.push_back(std::min(x, s.xf));
        const float grow = covered ? 0.035f : 0.0f;
        std::vector<std::vector<V3>> rings;
        std::vector<V3> ring;
        for (float x : ux)
        {
            float yb = BodyBottom(s, x), yt = BodyTop(s, x) + grow;
            if (covered) yb = std::min(yb, 0.24f + 0.10f * std::fabs(std::sin(x * 3.1f)));
            Section(BodyHalfW(s, x) + grow, yb, yt, ring, x);
            rings.push_back(ring);
        }
        if (covered)
        {
            b_.material = MAT_CLOTH;
            b_.seed = sp.paint;
        }
        else if (wreck)
        {
            b_.material = MAT_RUST_METAL;
            b_.seed = rng_.Uniform();
        }
        else
        {
            b_.material = MAT_FRAME;
            b_.seed = sp.paint;
        }
        Loft(F, rings, true, true, true);

        // Greenhouse: a 6-point open trapezoid section lofted over the cabin.
        const float yB = 0.885f;
        std::vector<std::pair<float, float>> st; // x, roof height
        const float x0 = s.xc + 0.02f, x1 = s.xc - 0.58f, x2 = s.hatch ? s.xr + 0.34f : s.xr + 1.52f,
                    x3 = s.hatch ? s.xr + 0.12f : s.xr + 1.02f;
        st = {{x0, yB + 0.05f}, {x1, s.roofY}, {x2, s.roofY - 0.02f}, {x3, s.hatch ? 1.0f : yB + 0.08f}};
        std::vector<std::vector<V3>> cab;
        const float wb = 0.75f + grow, wt = 0.63f + grow;
        for (const auto& [x, yr] : st)
        {
            float yt = yr + grow, r = std::min(0.06f, (yt - yB) * 0.4f);
            cab.push_back({{x, yB, wb}, {x, yt - r, wt}, {x, yt, wt - r}, {x, yt, -wt + r}, {x, yt - r, -wt}, {x, yB, -wb}});
        }
        Loft(F, cab, false, true, true);

        if (!covered)
        {
            // Glazing: dark glossy panes (MAT_SEALANT) instead of the facade window shader.
            b_.material = MAT_SEALANT;
            b_.seed = rng_.Uniform();
            const auto& A = cab[0];
            const auto& B1 = cab[1];
            const auto& C2 = cab[2];
            const auto& D3 = cab[3];
            bool crackedSide = wreck;
            Pane(F, A[2], B1[2], B1[3], A[3], 0.08f, 0.94f, 0.0f, 1.0f, {1, 1, 0});            // windscreen
            Pane(F, C2[2], D3[2], D3[3], C2[3], 0.06f, 0.92f, 0.0f, 1.0f, {-1, 1, 0});          // rear window
            for (int side = 0; side < 2; ++side)
            {
                int k = side == 0 ? 0 : 4;
                V3 hint{0, 0, side == 0 ? 1.0f : -1.0f};
                if (!(crackedSide && side == 1))
                    Pane(F, B1[k], C2[k], C2[k + 1], B1[k + 1], 0.03f, 0.47f, 0.14f, 0.9f, hint);
                Pane(F, B1[k], C2[k], C2[k + 1], B1[k + 1], 0.53f, 0.95f, 0.14f, 0.9f, hint);
            }
            // Bumpers, grille, lamps, plates.
            b_.material = MAT_RUST_METAL;
            b_.seed = rng_.Uniform();
            Box(F, {s.xf + 0.03f, 0.40f, 0}, {0.04f, 0.05f, s.W - 0.04f});
            Box(F, {s.xr - 0.03f, 0.42f, 0}, {0.04f, 0.05f, s.W - 0.04f});
            b_.material = MAT_SEALANT;
            Box(F, {s.xf - 0.01f, 0.53f, 0}, {0.02f, 0.06f, 0.34f});
            b_.material = MAT_FRAME;
            b_.seed = PaintSeed(rng_, PAINT_WHITE);
            for (float zs : {-1.0f, 1.0f})
                Tube(F, {{s.xf - 0.03f, 0.56f, zs * 0.56f}, {s.xf + 0.012f, 0.56f, zs * 0.56f}}, {0.075f, 0.075f}, 10, false, true);
            Box(F, {s.xf + 0.075f, 0.40f, 0}, {0.006f, 0.055f, 0.25f});
            Box(F, {s.xr - 0.075f, 0.53f, 0}, {0.006f, 0.055f, 0.25f});
            b_.material = MAT_CLOTH;
            b_.seed = 0.93f;
            for (float zs : {-1.0f, 1.0f}) Box(F, {s.xr - 0.004f, 0.68f, zs * 0.6f}, {0.012f, 0.05f, 0.12f});
        }

        // Wheels (left out on the wreck; one sunk on the abandoned one).
        if (!wreck)
            for (float xw : {s.xwF, s.xwR})
                for (float zs : {-1.0f, 1.0f})
                {
                    float R = s.R;
                    if (flat && xw == s.xwF && zs < 0) R = 0.27f;
                    Frame W = F;
                    if (flat && xw == s.xwF && zs < 0) W = F.Child({0, -0.05f, 0}, 0);
                    float zi = zs * (s.W - 0.21f), zo = zs * (s.W - 0.03f);
                    Wheel(W, xw, R, std::min(zi, zo), std::max(zi, zo), zs, !covered);
                }
        if (wreck)
        {
            // Stacks of cinder blocks under the sills.
            b_.material = MAT_CONCRETE;
            for (float xw : {s.xwF, s.xwR})
                for (float zs : {-1.0f, 1.0f})
                {
                    float xb = xw + (xw > 0 ? -0.55f : 0.55f);
                    Frame G = At(F.P({xb, 0, zs * (s.W - 0.3f)}) - V3{0, F.P({xb, 0, 0}).y, 0}, yaw + rng_.Range(-12, 12));
                    b_.seed = rng_.Uniform();
                    Box(G, {0, 0.095f, 0}, {0.195f, 0.095f, 0.095f});
                    b_.seed = rng_.Uniform();
                    BoxR(G, {0.01f, 0.19f + 0.095f + 0.002f, 0}, {0.195f, 0.095f, 0.095f}, rng_.Range(-15, 15));
                    b_.seed = rng_.Uniform();
                    // a plank on top to the sill
                    b_.material = MAT_FRAME;
                    b_.seed = PaintSeed(rng_, PAINT_GREY);
                    Box(G, {0, 0.39f + 0.015f + lift - 0.12f, 0}, {0.22f, 0.012f, 0.1f});
                    b_.material = MAT_CONCRETE;
                }
        }
        if (snowed)
        {
            // Old snow cushion on roof, bonnet and boot: white-enamel MAT_FRAME heightfields (the shader
            // adds its own snow on top where the cover noise allows).
            b_.material = MAT_FRAME;
            b_.seed = PaintSeed(rng_, PAINT_WHITE);
            const float sx0 = x2 + 0.05f, sx1 = x1 - 0.05f, ry = s.roofY;
            uint64_t k = HashU(seed_, 777);
            auto cushion = [&](float x, float z, float xa, float xb, float zw, float hmax) {
                float ex = Clamp01(std::min(x - xa, xb - x) / 0.25f), ez = Clamp01((zw - std::fabs(z)) / 0.18f);
                float n = 0.7f + 0.3f * Hash01(k, static_cast<uint64_t>((x + 5) * 9), static_cast<uint64_t>((z + 5) * 9));
                return hmax * std::sqrt(ex * ez) * n;
            };
            HeightPatch(F, sx0, sx1, -0.58f, 0.58f, 6, 5, [&](float x, float z) { return ry + 0.004f + cushion(x, z, sx0, sx1, 0.58f, 0.11f); });
            const float hx0 = s.xc + 0.1f, hx1 = s.xf - 0.25f;
            HeightPatch(F, hx0, hx1, -0.62f, 0.62f, 5, 5, [&](float x, float z) {
                return BodyTop(s, x) + 0.012f + cushion(x, z, hx0, hx1, 0.62f, 0.06f);
            });
        }
        End();
        ++cars_;
        if (onLane) ++laneCars_;

        if (wreck)
        {
            // One of its wheels lies flat on the asphalt beside it.
            V3 wp = F.P({0.2f, 0, -(s.W + 0.55f)});
            wp.y = 0;
            if (Fits(wp, 0, 0.32f, 0.32f, 0.05f, true))
            {
                Frame Wf = At(wp, rng_.Range(0, 90));
                Begin(name + "_loose_wheel", wp, 0, {0.3f, 0.1f, 0.3f}, 2u | (onLane ? 1u : 0u));
                Frame Up = Wf.Child({0, 0.0f, 0}, 0, 0, 90); // wheel axis (local Z) turned to vertical
                Wheel(Up, 0, 0.0f, -0.19f, -0.01f, 1.0f, true);
                End();
                Stamp(wp, 0, 0.32f, 0.32f, 0.1f);
            }
        }
    }

    void Cars()
    {
        const int want = std::clamp(cfg_.Int("life", "cars", 7), 0, 12);
        struct Slot { V3 c; float yaw; bool lane; int laneIdx; };
        std::vector<Slot> slots;
        // Street track: the marked bays come first, nose-in, in order (site.parking).
        std::vector<Slot> bays;
        for (const ScenerySite::ParkingBay& pb : site_.parking)
            bays.push_back({{pb.centre.x, GroundY(pb.centre.x, pb.centre.z), pb.centre.z},
                            pb.yawDeg + rng_.Range(-3.0f, 3.0f), true, -1});
        for (size_t li = 0; li < lanes_.size(); ++li)
        {
            const Lane& l = lanes_[li];
            const bool alongX = l.along.x > 0.5f;
            const float a0 = alongX ? l.area.x0 : l.area.z0, a1 = alongX ? l.area.x1 : l.area.z1;
            const float lo = alongX ? l.area.z0 : l.area.x0, hi = alongX ? l.area.z1 : l.area.x1;
            const float tb = alongX ? l.toBlock.z : l.toBlock.x;
            // Parallel parking on the block side and on the far side of the lane.
            for (int side = 0; side < 2; ++side)
            {
                float lat = (side == 0) == (tb > 0) ? hi - 0.35f - 0.85f : lo + 0.35f + 0.85f;
                for (float a = a0 + 2.4f; a <= a1 - 2.4f; a += 0.5f)
                {
                    V3 c = alongX ? V3{a, 0, lat} : V3{lat, 0, a};
                    float yaw = (alongX ? 0.0f : 90.0f) + (Hash01(seed_, static_cast<uint64_t>(a * 10 + 1000), static_cast<uint64_t>(side)) < 0.5f ? 0.0f : 180.0f);
                    yaw += rng_.Range(-2.5f, 2.5f);
                    slots.push_back({c, yaw, true, static_cast<int>(li)});
                }
            }
            // Nose-in on the open asphalt just past the outer edge of the lane.
            const float out = tb > 0 ? lo - 0.3f - 2.1f : hi + 0.3f + 2.1f;
            for (float a = a0 + 2.0f; a <= a1 - 2.0f; a += 0.5f)
            {
                V3 c = alongX ? V3{a, 0, out} : V3{out, 0, a};
                float face = alongX ? (tb > 0 ? -90.0f : 90.0f) : (tb > 0 ? 0.0f : 180.0f);
                slots.push_back({c, face + rng_.Range(-6.0f, 6.0f), false, static_cast<int>(li)});
            }
        }
        // Deterministic shuffle, then greedy placement.
        for (size_t i = slots.size(); i > 1; --i) std::swap(slots[i - 1], slots[static_cast<size_t>(rng_.NextU64() % i)]);
        slots.insert(slots.begin(), bays.begin(), bays.end());
        struct Placed { Slot s; float len; bool hatch; };
        std::vector<Placed> placed;
        for (const Slot& s : slots)
        {
            if (static_cast<int>(placed.size()) >= want) break;
            bool hatch = rng_.Chance(0.4f);
            float len = hatch ? rng_.Range(3.6f, 3.8f) : rng_.Range(3.95f, 4.15f);
            if (s.laneIdx < 0)
            {
                // A marked bay is a street-plan hard area: only the occupancy grid can refuse it.
                if (!FitsBay(s.c, s.yaw, 0.5f * len + 0.1f, 0.86f)) continue;
            }
            else if (!Fits(s.c, s.yaw, 0.5f * len + 0.1f, 0.86f, 0.35f, true))
                continue;
            // Keep space between neighbours so a person could walk between them.
            Stamp(s.c, s.yaw, 0.5f * len + 0.1f, 0.86f, 0.45f);
            placed.push_back({s, len, hatch});
        }
        // Specials by x: the westmost is the wreck on blocks, the eastmost is under a cover,
        // the next one in is snowed in, the middle one sits abandoned on a flat.
        std::vector<size_t> order(placed.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b2) { return placed[a].s.c.x < placed[b2].s.c.x; });
        std::vector<int> state(placed.size(), 0);
        if (!order.empty()) state[order.front()] = 1;
        if (order.size() >= 2) state[order.back()] = 2;
        if (order.size() >= 3) state[order[order.size() - 2]] = 3;
        if (order.size() >= 4) state[order[order.size() / 2 - 1]] = 4;
        const Paint paints[] = {PAINT_WHITE, PAINT_BROWN, PAINT_GREY, PAINT_WHITE, PAINT_BROWN, PAINT_GREY, PAINT_BROWN, PAINT_WHITE};
        for (size_t n = 0; n < order.size(); ++n)
        {
            size_t i = order[n];
            CarSpec sp;
            sp.hatch = placed[i].hatch;
            sp.len = placed[i].len;
            sp.state = state[i];
            sp.paint = sp.state == 2 ? rng_.Uniform() : PaintSeed(rng_, paints[n % 8]);
            char nm[32];
            std::snprintf(nm, sizeof(nm), "car_%zu", n);
            BuildCar(nm, placed[i].s.c, placed[i].s.yaw, sp, placed[i].s.lane);
        }
    }

    // ---------------------------------------------------------- bins
    // Old steel container, tapered (wider at the top), open, on four stub legs; local front = +Z.
    void Container(const std::string& name, const Frame& F, int lidState, uint64_t key)
    {
        Begin(name, F.t, 0, {0.62f, 0.6f, 0.45f}, 2u);
        b_.material = MAT_RUST_METAL;
        b_.seed = Hash01(key, 1);
        const float hb = 0.13f, H = 1.05f, bx = 0.55f, bz = 0.37f, tx = 0.63f, tz = 0.45f, th = 0.03f;
        V3 B[4] = {{-bx, hb, -bz}, {bx, hb, -bz}, {bx, hb, bz}, {-bx, hb, bz}};
        V3 T[4] = {{-tx, hb + H, -tz}, {tx, hb + H, -tz}, {tx, hb + H, tz}, {-tx, hb + H, tz}};
        auto In = [&](V3 p, float d) { return V3{p.x - (p.x > 0 ? d : -d), p.y, p.z - (p.z > 0 ? d : -d)}; };
        for (int k = 0; k < 4; ++k)
        {
            int k1 = (k + 1) % 4;
            V3 mid = (B[k] + B[k1] + T[k] + T[k1]) * 0.25f;
            V3 out{mid.x, 0, mid.z};
            Quad(F, B[k], B[k1], T[k1], T[k], out);                                               // outer wall
            Quad(F, In(B[k], th) + V3{0, th, 0}, In(B[k1], th) + V3{0, th, 0}, In(T[k1], th), In(T[k], th), -out); // inner wall
            Quad(F, T[k], T[k1], In(T[k1], th), In(T[k], th), {0, 1, 0});                          // rim
        }
        Quad(F, B[0], B[1], B[2], B[3], {0, -1, 0});
        // Rubbish heaped inside (bags, cardboard).
        b_.material = MAT_CLOTH;
        b_.seed = Hash01(key, 2);
        const float fill = 0.55f + 0.4f * Hash01(key, 3);
        HeightPatch(F, -0.52f, 0.52f, -0.36f, 0.36f, 4, 3, [&](float x, float z) {
            return hb + H * fill + 0.12f * Hash01(key, static_cast<uint64_t>((x + 2) * 7), static_cast<uint64_t>((z + 2) * 7)) +
                   (H * 0.02f) * x;
        });
        b_.material = MAT_RUST_METAL;
        for (float sx : {-1.0f, 1.0f})
            for (float sz : {-1.0f, 1.0f}) Box(F, {sx * (bx - 0.07f), 0.5f * hb, sz * (bz - 0.07f)}, {0.03f, 0.5f * hb, 0.03f});
        // Side lifting pins.
        for (float sx : {-1.0f, 1.0f}) Rod(F, {sx * 0.6f, hb + H * 0.8f, 0}, {sx * 0.7f, hb + H * 0.8f, 0}, 0.025f, 6);
        // Lid: 0 closed, 1 thrown back, 2 missing.
        if (lidState == 0) Box(F, {0, hb + H + 0.02f, 0}, {tx + 0.02f, 0.015f, tz + 0.02f});
        if (lidState == 1)
            BoxR(F, {0, hb + H + 0.05f, -tz - 0.06f}, {tx + 0.02f, tz + 0.02f, 0.015f}, 0, 0, -12.0f);
        End();
    }

    void Bag(const std::string& name, V3 p, float r, uint64_t key)
    {
        Frame F = At(p, 360.0f * Hash01(key, 9));
        Begin(name, p, 0, {r, 0.7f * r, r}, 2u);
        b_.material = MAT_CLOTH;
        b_.seed = Hash01(key, 1);
        const int seg = 7, rows = 4;
        auto P = [&](int i, int j) {
            float ph = 2 * kPi * static_cast<float>(i % seg) / static_cast<float>(seg);
            float th = kPi * (static_cast<float>(j) / static_cast<float>(rows) - 0.5f);
            float rr = r * (0.8f + 0.35f * Hash01(key, static_cast<uint64_t>(i % seg), static_cast<uint64_t>(j)));
            if (j == 0 || j == rows) rr = r;
            V3 q{std::cos(ph) * std::cos(th) * rr, (std::sin(th) * 0.65f + 0.65f) * r, std::sin(ph) * std::cos(th) * rr * 0.85f};
            if (j == 0) q = {0, 0.02f, 0};
            if (j == rows) q = {0, 1.3f * r, 0};
            return q;
        };
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < seg; ++i)
            {
                V3 a = P(i, j), bq = P(i + 1, j), cq = P(i + 1, j + 1), d = P(i, j + 1);
                V3 hint = (a + cq) * 0.5f - V3{0, 0.65f * r, 0};
                if (j == 0)
                {
                    Frame G = F;
                    V3 n = Normalize(Cross(cq - a, d - a));
                    if (Dot(n, hint) < 0) n = -n;
                    b_.Tri(b_.Emit(G.P(a), G.D(n), AnyPerp(G.D(n)), Cross(G.D(n), AnyPerp(G.D(n)))),
                           b_.Emit(G.P(cq), G.D(n), AnyPerp(G.D(n)), Cross(G.D(n), AnyPerp(G.D(n)))),
                           b_.Emit(G.P(d), G.D(n), AnyPerp(G.D(n)), Cross(G.D(n), AnyPerp(G.D(n)))), G.P(a), G.P(cq), G.P(d), G.D(n));
                }
                else if (j == rows - 1)
                {
                    V3 n = Normalize(Cross(bq - a, d - a));
                    if (Dot(n, hint) < 0) n = -n;
                    V3 wn = F.D(n), T = AnyPerp(wn), B = Cross(wn, T);
                    b_.Tri(b_.Emit(F.P(a), wn, T, B), b_.Emit(F.P(bq), wn, T, B), b_.Emit(F.P(d), wn, T, B), F.P(a), F.P(bq), F.P(d), wn);
                }
                else
                    Quad(F, a, bq, cq, d, hint);
            }
        // knot
        Tube(F, {{0, 1.25f * r, 0}, {0.02f, 1.25f * r + 0.08f, 0.01f}}, {0.035f, 0.01f}, 5, false, true);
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
                Container(nm, C, lid, key);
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
        b_.seed = rng_.Uniform();
        const float rw = 0.82f, dropF = 1.05f, dropB = 0.82f;
        std::vector<std::vector<V3>> g;
        const int nu = 9, nv = 14;
        for (int j = 0; j <= nv; ++j)
        {
            float t = static_cast<float>(j) / static_cast<float>(nv); // 0 front hem .. 1 back hem
            std::vector<V3> row;
            for (int i = 0; i <= nu; ++i)
            {
                float x = -rw + 0.03f + 2 * rw * static_cast<float>(i) / static_cast<float>(nu);
                float wave = 0.025f * std::sin(x * 7.0f + t * 2.0f);
                V3 p;
                const float r = 0.045f;
                float s = t * (dropF + dropB + kPi * r);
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
        Sheet(F, g, {0, 0, 1}, 0.012f);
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
        const float H = 2.3f, arm = 0.75f;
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
        b_.seed = 0.21f;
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
                rs.push_back(0.006f);
            }
            lines[static_cast<size_t>(k)] = pts;
            if (k == 2 && rng_.Chance(0.4f)) continue; // one line snapped
            Tube(F, pts, rs, 4, false, false);
        }
        End();
        // A few things left out on the lines, frozen stiff.
        struct Item { int line; float t0, t1, drop; };
        const Item items[] = {{1, 0.12f, 0.42f, 0.95f}, {1, 0.5f, 0.62f, 0.55f}, {3, 0.3f, 0.45f, 0.5f}};
        int idx = 0;
        for (const Item& it : items)
        {
            const auto& L = lines[static_cast<size_t>(it.line)];
            auto OnLine = [&](float t) {
                float f = t * 10.0f;
                size_t i = std::min<size_t>(9, static_cast<size_t>(f));
                return Lerp(L[i], L[i + 1], f - static_cast<float>(i));
            };
            char nm[32];
            std::snprintf(nm, sizeof(nm), "laundry_item_%d", idx++);
            V3 mid = F.P(OnLine(0.5f * (it.t0 + it.t1)));
            Begin(nm, mid, yaw, {0.5f * span * (it.t1 - it.t0), 0.5f * it.drop, 0.05f}, 2u);
            b_.material = MAT_CLOTH;
            b_.seed = rng_.Uniform();
            std::vector<std::vector<V3>> g;
            for (int j = 0; j <= 3; ++j)
            {
                std::vector<V3> row;
                float v = static_cast<float>(j) / 3.0f;
                for (int i = 0; i <= 4; ++i)
                {
                    float t = LerpF(it.t0, it.t1, static_cast<float>(i) / 4.0f);
                    V3 q = OnLine(t) - V3{0, 0.01f + v * it.drop, 0};
                    q.z += 0.03f * std::sin(t * 40.0f + v * 3.0f) * v;
                    row.push_back(q);
                }
                g.push_back(row);
            }
            Sheet(F, g, {0, 0, 1}, 0.01f);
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

    void TyrePlanter(const std::string& name, V3 p, uint64_t key)
    {
        Frame F = At(p, 360.0f * Hash01(key, 1));
        Begin(name, p, 0, {0.4f, 0.12f, 0.4f}, 2u);
        b_.material = MAT_CLOTH;  // painted rubber: colour per object from the cloth shader
        b_.seed = Hash01(key, 2);
        Torus(F, {0, 0.05f, 0}, 0.3f, 0.105f, 16, 8, [](V3 q, float, float) { return V3{q.x, std::max(q.y, -0.02f), q.z}; });
        b_.material = MAT_DIRT;
        b_.seed = Hash01(key, 3);
        std::vector<V3> disc;
        for (int i = 0; i < 12; ++i)
        {
            float a = -2 * kPi * static_cast<float>(i) / 12.0f;
            disc.push_back({0.27f * std::cos(a), 0.11f, 0.27f * std::sin(a)});
        }
        Fan(F, disc, {0, 1, 0});
        End();
    }

    void TyreSwan(const std::string& name, V3 p, float yaw, uint64_t key)
    {
        Frame F = At(p, yaw);
        Begin(name, p, yaw, {0.45f, 0.4f, 0.35f}, 2u);
        b_.material = MAT_FRAME;
        b_.seed = PaintSeed(rng_, PAINT_WHITE);
        // Body: the tyre cut along the tread and turned out, wings raised at the sides, tail up at the back.
        Torus(F, {0, 0.1f, 0}, 0.28f, 0.1f, 18, 8, [](V3 q, float ph, float th) {
            float wing = 0.16f * std::pow(std::fabs(std::sin(ph)), 1.5f);
            float tail = 0.18f * std::max(0.0f, -std::cos(ph) - 0.6f) / 0.4f;
            float top = th < 0 ? 0.5f : std::max(0.0f, std::sin(th));
            q.y += (wing + tail) * (0.4f + 0.6f * top);
            q.y = std::max(q.y, -0.02f);
            return q;
        });
        // Neck rising from the front in an S, head and beak.
        std::vector<V3> neck = {{0.26f, 0.14f, 0}, {0.34f, 0.32f, 0}, {0.28f, 0.52f, 0}, {0.3f, 0.68f, 0}, {0.4f, 0.72f, 0}};
        Tube(F, neck, {0.06f, 0.05f, 0.04f, 0.04f, 0.035f}, 7, false, true);
        b_.material = MAT_CLOTH;
        b_.seed = 0.97f;
        Tube(F, {{0.42f, 0.72f, 0}, {0.52f, 0.69f, 0}}, {0.022f, 0.004f}, 5, false, false);
        (void)key;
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
                TyreSwan(nm, p, rng_.Range(0, 360), key);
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
                    b_.seed = Hash01(key, 10, static_cast<uint64_t>(k)) * 0.3f + 0.05f;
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
        b_.seed = rng_.Uniform();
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
            b_.seed = 0.11f;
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
                        std::vector<CourtyardObject>* objects)
{
    Life life(cfg, site, b, scene, objects);
    life.Run();
}

} // namespace sw::geo

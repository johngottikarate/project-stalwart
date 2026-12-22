// scenery_props.cpp - BuildProps: street lamps (+ PointLights), the rusted playground (+ "playground"
// marker), benches, the lock-up garage row with a sagging railing fence, and low dirt mounds where
// old snow piles up. Everything is emitted in WORLD space. Props agent.
//
// [scenery] keys read here:
//   lamps          number of lit street lamps (default 4); one extra broken lamp is always added
//   lamp_range     PointLight range in metres (default 22)
//   lamp_intensity PointLight intensity (default 60)
//   playground     playground centre (from ScenerySite)
//   bench_count    benches near entrances (default 3)
//   garage_count   lock-up garages in the row along the far -Z courtyard edge (default 8)
//   prop_seed      per-object variation (default tree_seed + 1000)
#include "geometry/street_snow.h"
#include "geometry/scenery_parts.h"
#include "shared/light_desc.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sw::geo {
namespace {

constexpr V3 kUp{0, 1, 0};

// ---------------------------------------------------------------------------------------------
// Site helpers
// ---------------------------------------------------------------------------------------------
float DistArea(const Area& a, float x, float z)
{
    float dx = std::max({a.x0 - x, 0.0f, x - a.x1});
    float dz = std::max({a.z0 - z, 0.0f, z - a.z1});
    return std::sqrt(dx * dx + dz * dz);
}

V3 ClosestOnArea(const Area& a, float x, float z)
{
    return {Clamp(x, a.x0, a.x1), 0.0f, Clamp(z, a.z0, a.z1)};
}

bool Overlaps(const Area& a, const Area& b, float margin)
{
    return a.x0 - margin < b.x1 && b.x0 - margin < a.x1 && a.z0 - margin < b.z1 && b.z0 - margin < a.z1;
}

bool InFootprint(const ScenerySite& s, float x, float z, float margin)
{
    for (const Footprint& f : s.footprints)
        if (x > f.area.x0 - margin && x < f.area.x1 + margin && z > f.area.z0 - margin && z < f.area.z1 + margin)
            return true;
    return false;
}

float HDist(V3 a, V3 b)
{
    float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// Rotation that maps local -Z to the horizontal unit direction f (local +X then points to f's right).
float YawFacing(V3 f) { return std::atan2(-f.x, -f.z) * (180.0f / kPi); }

struct Ctx
{
    const ScenerySite& site;
    MeshBuilder& b;
    SceneGeometry& scene;
    uint64_t seed;
    std::vector<Area> occupied; // rectangles already taken by props

    bool Free(const Area& a, float margin) const
    {
        for (const Area& o : occupied)
            if (Overlaps(a, o, margin)) return false;
        return true;
    }
    bool Inside(float x, float z, float margin) const
    {
        const Area& c = site.courtyard;
        return x > c.x0 + margin && x < c.x1 - margin && z > c.z0 + margin && z < c.z1 - margin;
    }
    float H(uint64_t a, uint64_t b2 = 0, uint64_t c = 0) const { return Hash01(seed, a, b2, c); }
    void Reset()
    {
        b.xf = Xform{};
        b.flags = 0;
        b.panel = nullptr;
        b.facade = false;
        b.uOff = b.vOff = 0;
        b.uvOrigin = V3{};
    }
};

// ---------------------------------------------------------------------------------------------
// Primitive helpers (local frame of the builder)
// ---------------------------------------------------------------------------------------------
void FlatTri(MeshBuilder& b, V3 p0, V3 p1, V3 p2, V3 hint)
{
    V3 c = Cross(p1 - p0, p2 - p0);
    if (Length(c) < 1e-9f) return;
    V3 n = Normalize(c);
    if (Dot(n, hint) < 0) n = -n;
    V3 T = Normalize(AnyPerp(n));
    if (std::fabs(n.y) > 0.7f)
    {
        V3 x{1, 0, 0};
        T = Normalize(x - n * Dot(x, n));
    }
    V3 B = Cross(n, T);
    uint32_t a = b.Emit(p0, n, T, B), bb = b.Emit(p1, n, T, B), cc = b.Emit(p2, n, T, B);
    b.Tri(a, bb, cc, p0, p1, p2, n);
}

// Flat disc (triangle fan) facing n.
void Disc(MeshBuilder& b, V3 c, V3 n, float r, int sides)
{
    V3 T = AnyPerp(n), B = Cross(n, T);
    uint32_t ci = b.Emit(c, n, T, B);
    std::vector<uint32_t> ids(static_cast<size_t>(sides));
    std::vector<V3> ps(static_cast<size_t>(sides));
    for (int k = 0; k < sides; ++k)
    {
        float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(sides);
        ps[static_cast<size_t>(k)] = c + (T * std::cos(a) + B * std::sin(a)) * r;
        ids[static_cast<size_t>(k)] = b.Emit(ps[static_cast<size_t>(k)], n, T, B);
    }
    for (int k = 0; k < sides; ++k)
    {
        size_t k0 = static_cast<size_t>(k), k1 = static_cast<size_t>((k + 1) % sides);
        b.Tri(ci, ids[k0], ids[k1], c, ps[k0], ps[k1], n);
    }
}

// Closed ring of pipe (polyline with the first point repeated).
void Ring(MeshBuilder& b, V3 c, float r, float pipe, int segs)
{
    std::vector<V3> pts;
    std::vector<float> rs;
    for (int k = 0; k <= segs; ++k)
    {
        float a = 2.0f * kPi * static_cast<float>(k % segs) / static_cast<float>(segs);
        pts.push_back(c + V3{std::cos(a) * r, 0, std::sin(a) * r});
        rs.push_back(pipe);
    }
    b.Tube(pts, rs, 6, false, false);
}

// Oriented box whose bottom face (-ay) carries VF_NO_SNOW.
void OBoxNoSnowBottom(MeshBuilder& b, V3 c, V3 ax, V3 ay, V3 az, V3 half)
{
    uint32_t keep = b.flags;
    b.OBox(c, ax, ay, az, half, 4u);
    b.flags = keep | VF_NO_SNOW;
    b.OBox(c, ax, ay, az, half, ~4u & 63u);
    b.flags = keep;
}

// ---------------------------------------------------------------------------------------------
// Street lamps
// ---------------------------------------------------------------------------------------------
struct LampSpot
{
    V3 base;   // pole base (ground)
    V3 armDir; // horizontal unit direction the arm reaches
};

// Soviet street lamp: thick base sleeve with a flange, tapered steel pole, curved arm, cobra-head
// housing with an emissive lens underneath. lean (radians) tilts the whole lamp about the arm's side axis.
// Returns the lens centre (world).
V3 BuildLamp(Ctx& cx, const LampSpot& s, bool lit, float lean, float seed)
{
    MeshBuilder& b = cx.b;
    cx.Reset();
    b.seed = seed;
    b.material = MAT_RUST_METAL;
    V3 d = s.armDir;
    V3 side = Normalize(Cross(kUp, d));
    V3 u = Rotate(kUp, side, lean);
    V3 dd = Normalize(d - u * Dot(d, u));
    V3 o = s.base;
    auto P = [&](float h, float r) { return o + u * h + dd * r; };

    b.Pole(P(-0.05f, 0), P(0.05f, 0), 0.17f, 0.17f, 10, false, true);          // flange (sunk slightly)
    b.Pole(P(0.05f, 0), P(0.75f, 0), 0.12f, 0.105f, 10, false, true);          // base sleeve
    b.Pole(P(0.75f, 0), P(0.82f, 0), 0.115f, 0.09f, 10, false, true);          // sleeve collar
    b.Pole(P(0.82f, 0), P(7.75f, 0), 0.085f, 0.055f, 8, false, true);          // tapered shaft
    // Little service door on the sleeve.
    b.OBox(P(0.42f, 0) - side * 0.0f - dd * 0.11f, side, u, -dd, {0.04f, 0.12f, 0.012f});

    // Curved arm: leaves the shaft vertically at 7.3 m, bends out to horizontal at ~8.1 m.
    std::vector<V3> pts;
    std::vector<float> rs;
    const int N = 9;
    for (int i = 0; i <= N; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(N);
        float a = t * 0.5f * kPi;
        pts.push_back(P(7.3f + 0.8f * std::sin(a), 1.25f * (1.0f - std::cos(a))));
        rs.push_back(LerpF(0.045f, 0.035f, t));
    }
    pts.push_back(P(8.1f, 1.45f));
    rs.push_back(0.035f);
    b.Tube(pts, rs, 7, false, false);

    // Housing: elongated box tilted 6 degrees nose-down along the arm.
    float tilt = 6.0f * kPi / 180.0f;
    V3 hx = Rotate(dd, side, tilt);   // dd rotated toward -u at the nose
    if (Dot(hx, u) > 0) hx = Rotate(dd, side, -tilt);
    V3 hy = Normalize(Cross(hx, side));
    if (Dot(hy, u) < 0) hy = -hy;
    V3 hc = P(8.08f, 1.45f) + hx * 0.30f;
    V3 half{0.34f, 0.075f, 0.15f};
    OBoxNoSnowBottom(b, hc, hx, hy, side, half);
    // Hood lip on top.
    b.OBox(hc + hy * (half.y + 0.015f) - hx * 0.02f, hx, hy, side, {0.36f, 0.015f, 0.165f});

    // Lens (or a rusted blind plate on the broken lamp) just below the housing bottom.
    b.flags = VF_NO_SNOW;
    b.material = lit ? MAT_LAMP : MAT_RUST_METAL;
    V3 lc = hc - hy * (half.y + 0.004f) + hx * 0.03f;
    V3 a1 = hx * 0.24f, a2 = side * 0.105f;
    b.Quad(lc - a1 - a2, lc + a1 - a2, lc + a1 + a2, lc - a1 + a2, -hy);
    cx.Reset();
    return lc;
}

// ---------------------------------------------------------------------------------------------
// Playground
// ---------------------------------------------------------------------------------------------
void BuildPlayground(Ctx& cx, V3 c)
{
    MeshBuilder& b = cx.b;
    const float pipe = 0.022f;

    // Dirt patch, raised 3 cm, ~10 x 8 m, with a couple of ragged lobes.
    cx.Reset();
    b.material = MAT_DIRT;
    b.seed = cx.H(300);
    const size_t patch0 = b.mesh().vertices.size();
    b.Box({c.x - 5.0f, -0.02f, c.z - 4.0f}, {c.x + 5.0f, 0.03f, c.z + 4.0f}, F_NY);
    b.Box({c.x - 3.5f, -0.02f, c.z + 4.0f}, {c.x + 1.2f, 0.022f, c.z + 4.6f}, F_NY | F_NZ);
    b.Box({c.x + 5.0f, -0.02f, c.z - 2.5f}, {c.x + 5.5f, 0.022f, c.z + 0.8f}, F_NY | F_NX);
    // The patch's 3 cm sides are ground steps: under deeper snow they are buried, not a black line round the playground.
    for (size_t i = patch0; i < b.mesh().vertices.size(); ++i)
    {
        Vertex& v = b.mesh().vertices[i];
        if (v.normal.y > 0.5f) continue;
        v.panelSize = {kGroundStepFace, 0.0f};
        v.panelPos = {0.0f, std::max(0.0f, v.pos.y - cx.site.groundY)};
    }
    cx.occupied.push_back({c.x - 5.6f, c.z - 4.2f, c.x + 5.6f, c.z + 4.8f});

    b.material = MAT_RUST_METAL;

    // --- Climbing dome ("globe") of 4 cm pipe: 10 meridians, 3 rings; one meridian bent in.
    {
        V3 dc = c + V3{-2.6f, 0.03f, 1.1f};
        const float R = 1.6f;
        b.seed = cx.H(301);
        const int M = 10;
        for (int m = 0; m < M; ++m)
        {
            float th = 2.0f * kPi * static_cast<float>(m) / static_cast<float>(M) + 0.15f;
            V3 dir{std::cos(th), 0, std::sin(th)};
            std::vector<V3> pts;
            std::vector<float> rs;
            const int S = 8;
            for (int i = 0; i <= S; ++i)
            {
                float ph = 0.5f * kPi * static_cast<float>(i) / static_cast<float>(S);
                float rr = R * std::cos(ph);
                if (m == 3 && i >= 2 && i <= 5) rr -= 0.14f * std::sin(kPi * static_cast<float>(i - 2) / 3.0f);
                if (i == S) rr = 0.0f;
                pts.push_back(dc + dir * rr + kUp * (R * std::sin(ph)));
                rs.push_back(pipe);
            }
            // Stop just short of the apex so meridian tubes do not collapse into one point.
            pts.back() = Lerp(pts[pts.size() - 2], pts.back(), 0.85f);
            b.Tube(pts, rs, 6, true, true);
        }
        for (int k = 1; k <= 3; ++k)
        {
            float ph = 0.5f * kPi * static_cast<float>(k) / 4.0f;
            Ring(b, dc + kUp * (R * std::sin(ph)), R * std::cos(ph), pipe, 20);
        }
        Ring(b, dc + kUp * 0.02f, R, pipe * 1.3f, 24); // ground ring
        b.Pole(dc + kUp * (R - 0.08f), dc + kUp * (R + 0.04f), 0.05f, 0.05f, 8, true, true); // apex hub
        cx.occupied.push_back({dc.x - R, dc.z - R, dc.x + R, dc.z + R});
    }

    // --- Swing A-frame: one intact swing (rigid hangers + board), one bent seatless hanger bar.
    {
        V3 sc = c + V3{2.0f, 0.03f, 1.9f};
        b.seed = cx.H(302);
        const float hw = 1.35f, top = 2.35f, spread = 0.95f;
        for (int e = -1; e <= 1; e += 2)
        {
            V3 apex = sc + V3{hw * static_cast<float>(e), top, 0};
            b.Pole(sc + V3{hw * static_cast<float>(e) * 1.04f, 0, -spread}, apex, 0.04f, 0.035f, 7, false, false);
            b.Pole(sc + V3{hw * static_cast<float>(e) * 1.04f, 0, spread}, apex, 0.04f, 0.035f, 7, false, false);
            b.Pole(sc + V3{hw * static_cast<float>(e) * 1.02f, 0.9f, -spread * 0.62f},
                   sc + V3{hw * static_cast<float>(e) * 1.02f, 0.9f, spread * 0.62f}, 0.02f, 0.02f, 6, true, true);
        }
        b.Pole(sc + V3{-hw - 0.12f, top, 0}, sc + V3{hw + 0.12f, top, 0}, 0.042f, 0.042f, 8, true, true);
        // Intact swing, hanging slightly back.
        float sx = -0.6f, swingBack = 0.08f;
        for (int k = -1; k <= 1; k += 2)
        {
            V3 t0 = sc + V3{sx + 0.24f * static_cast<float>(k), top - 0.03f, 0};
            V3 t1 = sc + V3{sx + 0.24f * static_cast<float>(k), 0.48f, swingBack};
            b.Pole(t0, t1, 0.012f, 0.012f, 5, false, true);
            b.Box(t0 + V3{-0.03f, -0.05f, -0.05f}, t0 + V3{0.03f, 0.05f, 0.05f}); // clamp
        }
        b.material = MAT_FRAME;
        b.seed = cx.H(303);
        b.Box(sc + V3{sx - 0.3f, 0.42f, swingBack - 0.13f}, sc + V3{sx + 0.3f, 0.47f, swingBack + 0.13f});
        b.material = MAT_RUST_METAL;
        // Broken swing: one bar left, bent at the bottom, seat gone; its partner snapped off at the top.
        float bx = 0.65f;
        std::vector<V3> pts{sc + V3{bx - 0.22f, top - 0.03f, 0}, sc + V3{bx - 0.22f, 1.35f, 0.02f},
                            sc + V3{bx - 0.19f, 0.95f, 0.10f}, sc + V3{bx - 0.02f, 0.72f, 0.32f}};
        b.Tube(pts, {0.012f, 0.012f, 0.012f, 0.012f}, 5, false, true);
        V3 cl = sc + V3{bx - 0.22f, top - 0.03f, 0};
        b.Box(cl + V3{-0.03f, -0.05f, -0.05f}, cl + V3{0.03f, 0.05f, 0.05f});
        V3 st = sc + V3{bx + 0.22f, top - 0.03f, 0};
        b.Pole(st, st - kUp * 0.32f, 0.012f, 0.012f, 5, false, true); // snapped stub
        b.Box(st + V3{-0.03f, -0.05f, -0.05f}, st + V3{0.03f, 0.05f, 0.05f});
    }

    // --- Slide, oriented along +X (ladder at the -X end).
    {
        cx.Reset();
        V3 o = c + V3{0.6f, 0.03f, -2.0f};
        b.xf = Xform::RotY(8.0f, o);
        b.material = MAT_RUST_METAL;
        b.seed = cx.H(304);
        const float ph = 1.5f, w = 0.27f;
        for (int k = -1; k <= 1; k += 2)
        {
            float z = w * static_cast<float>(k);
            b.Pole({0, 0, z}, {0.35f, ph + 0.9f, z}, 0.022f, 0.022f, 6, false, true); // ladder rail + handrail
        }
        for (int r = 1; r <= 5; ++r)
        {
            float y = 0.27f * static_cast<float>(r);
            float x = 0.35f * y / (ph + 0.9f);
            b.Pole({x, y, -w}, {x, y, w}, 0.016f, 0.016f, 6, false, false);
        }
        b.Box({0.3f, ph - 0.04f, -w - 0.02f}, {0.85f, ph, w + 0.02f}); // platform
        b.Pole({0.85f, 0, -w}, {0.85f, ph - 0.04f, -w}, 0.025f, 0.025f, 6, false, false);
        b.Pole({0.85f, 0, w}, {0.85f, ph - 0.04f, w}, 0.025f, 0.025f, 6, false, false);
        for (int k = -1; k <= 1; k += 2) // side guards at the platform
            b.Pole({0.35f, ph + 0.55f, w * static_cast<float>(k)}, {0.85f, ph + 0.55f, w * static_cast<float>(k)}, 0.018f, 0.018f,
                   6, true, true);
        // Chute: sloped plate + low side walls + flat run-out; underside never gets snow.
        V3 c0{0.85f, ph, 0}, c1{3.7f, 0.38f, 0};
        V3 ax = Normalize(c1 - c0), az{0, 0, 1};
        V3 ay = Normalize(Cross(az, ax));
        float len = Length(c1 - c0);
        OBoxNoSnowBottom(b, (c0 + c1) * 0.5f, ax, ay, az, {len * 0.5f, 0.008f, w});
        for (int k = -1; k <= 1; k += 2)
            OBoxNoSnowBottom(b, (c0 + c1) * 0.5f + ay * 0.07f + az * (w * static_cast<float>(k)), ax, ay, az,
                             {len * 0.5f, 0.075f, 0.01f});
        V3 r0 = c1, r1{4.25f, 0.33f, 0};
        V3 rx = Normalize(r1 - r0), ry = Normalize(Cross(az, rx));
        OBoxNoSnowBottom(b, (r0 + r1) * 0.5f, rx, ry, az, {Length(r1 - r0) * 0.5f, 0.008f, w});
        for (int k = -1; k <= 1; k += 2)
            b.Pole({3.9f, 0, w * static_cast<float>(k)}, {3.9f, 0.34f, w * static_cast<float>(k)}, 0.025f, 0.025f, 6, false,
                   false);
        cx.Reset();
    }

    // --- Little carousel (roundabout): disc on a hub, ring handle with spokes. Slightly tilted, stuck.
    {
        V3 cc = c + V3{-2.4f, 0.03f, -2.3f};
        b.material = MAT_RUST_METAL;
        b.seed = cx.H(305);
        const float r = 0.95f, dy0 = 0.32f, dy1 = 0.37f;
        b.Pole(cc, cc + kUp * dy0, 0.07f, 0.07f, 8, false, false);
        b.Pole(cc + kUp * dy0, cc + kUp * dy1, r, r, 18, false, true);
        b.flags = VF_NO_SNOW;
        Disc(b, cc + kUp * dy0, {0, -1, 0}, r, 18);
        b.flags = 0;
        b.Pole(cc + kUp * dy1, cc + kUp * 0.98f, 0.04f, 0.035f, 8, false, true);
        {   // its snow has a thickness: a slab with a rounded rim, set back a little from the edge
            const size_t v0 = b.mesh().vertices.size();
            b.material = MAT_SNOW;
            b.flags = VF_NO_SNOW;
            b.Pole(cc + kUp * dy1, cc + kUp * (dy1 + 0.035f), r - 0.02f, r - 0.03f, 18, false, false);
            b.Pole(cc + kUp * (dy1 + 0.035f), cc + kUp * (dy1 + 0.055f), r - 0.03f, r - 0.07f, 18, false, true);
            for (size_t i = v0; i < b.mesh().vertices.size(); ++i) b.mesh().vertices[i].extra.y = 4.0f;   // snow.hlsli SnowOnCar
            b.material = MAT_RUST_METAL;
            b.flags = 0;
        }
        Ring(b, cc + kUp * 0.88f, 0.6f, 0.02f, 16);
        float rot = cx.H(306) * 2.0f * kPi;
        for (int k = 0; k < 4; ++k)
        {
            float a = rot + 0.5f * kPi * static_cast<float>(k);
            V3 dir{std::cos(a), 0, std::sin(a)};
            b.Pole(cc + kUp * 0.95f + dir * 0.03f, cc + kUp * 0.88f + dir * 0.6f, 0.018f, 0.018f, 6, false, false);
            b.Pole(cc + kUp * dy1 + dir * 0.6f, cc + kUp * 0.88f + dir * 0.6f, 0.018f, 0.018f, 6, false, false);
        }
    }
    cx.Reset();

    cx.scene.markers.push_back({"playground", {c.x, cx.site.groundY, c.z}, {0, 1, 0}});
}

// ---------------------------------------------------------------------------------------------
// Benches: concrete L-shaped legs, three seat slats + two backrest slats.
// Local frame: long axis X, sitters face -Z.
// ---------------------------------------------------------------------------------------------
void BuildBench(Ctx& cx, V3 pos, V3 facing, int index, bool missingSlat)
{
    MeshBuilder& b = cx.b;
    cx.Reset();
    b.xf = Xform::RotY(YawFacing(facing), pos);
    const float L = 1.9f;
    b.material = MAT_CONCRETE;
    b.seed = cx.H(400, static_cast<uint64_t>(index));
    for (int k = -1; k <= 1; k += 2)
    {
        float x = 0.72f * static_cast<float>(k);
        b.Box({x - 0.07f, -0.03f, -0.22f}, {x + 0.07f, 0.40f, 0.24f}, F_NY);   // seat support
        b.Box({x - 0.07f, -0.03f, 0.24f}, {x + 0.07f, 0.86f, 0.36f}, F_NY);    // back upright
    }
    b.material = MAT_FRAME;
    for (int s = 0; s < 3; ++s)
    {
        if (missingSlat && s == 1) continue;
        float z0 = -0.24f + 0.165f * static_cast<float>(s);
        b.seed = cx.H(401, static_cast<uint64_t>(index), static_cast<uint64_t>(s));
        float sag = (s == 2 && missingSlat) ? -0.015f : 0.0f;
        b.Box({-L * 0.5f, 0.40f + sag, z0}, {L * 0.5f, 0.44f + sag, z0 + 0.13f});
    }
    for (int s = 0; s < 2; ++s)
    {
        float y0 = 0.55f + 0.17f * static_cast<float>(s);
        b.seed = cx.H(402, static_cast<uint64_t>(index), static_cast<uint64_t>(s));
        b.Box({-L * 0.5f, y0, 0.20f}, {L * 0.5f, y0 + 0.12f, 0.24f});
    }
    cx.Reset();
}

// ---------------------------------------------------------------------------------------------
// Garage row: corrugated steel lock-ups, flat sagging roofs, doors facing +Z.
// ---------------------------------------------------------------------------------------------
struct GarageRow
{
    float x0 = 0, zB = 0, zF = 0;
    int count = 0;
    bool valid = false;
};
constexpr float kGW = 3.2f, kGD = 6.0f, kGH = 2.4f;

void CorrugatedWallX(MeshBuilder& b, float x, float outSign, float zB, float zF, float h)
{
    // Wall plane x = const, ribs on the outside (outSign = -1 or +1).
    b.Box({x - 0.025f, 0, zB}, {x + 0.025f, h, zF}, F_NY);
    for (float z = zB + 0.12f; z < zF - 0.05f; z += 0.22f)
    {
        float xa = x + outSign * 0.025f, xb = x + outSign * 0.05f;
        b.Box({std::min(xa, xb), 0, z - 0.03f}, {std::max(xa, xb), h - 0.02f, z + 0.03f}, F_NY | FaceBitOf({-outSign, 0, 0}));
    }
}

void BuildGarages(Ctx& cx, const GarageRow& row)
{
    MeshBuilder& b = cx.b;
    cx.Reset();
    const float zB = row.zB, zF = row.zF;
    const float x1 = row.x0 + kGW * static_cast<float>(row.count);
    b.material = MAT_RUST_METAL;

    // End walls (corrugated outside) and plain partitions.
    b.seed = cx.H(500);
    CorrugatedWallX(b, row.x0, -1.0f, zB, zF, kGH);
    CorrugatedWallX(b, x1, 1.0f, zB, zF, kGH);
    for (int i = 1; i < row.count; ++i)
    {
        float x = row.x0 + kGW * static_cast<float>(i);
        b.Box({x - 0.02f, 0, zB}, {x + 0.02f, kGH, zF - 0.08f}, F_NY);
    }

    for (int i = 0; i < row.count; ++i)
    {
        const float gx0 = row.x0 + kGW * static_cast<float>(i), gx1 = gx0 + kGW;
        const uint64_t gi = static_cast<uint64_t>(i);
        b.material = MAT_RUST_METAL;
        // Back wall with ribs.
        b.seed = cx.H(510, gi);
        b.Box({gx0, 0, zB - 0.05f}, {gx1, kGH, zB}, F_NY);
        for (float x = gx0 + 0.15f; x < gx1 - 0.08f; x += 0.22f)
            b.Box({x - 0.03f, 0, zB - 0.075f}, {x + 0.03f, kGH - 0.02f, zB - 0.05f}, F_NY | F_PZ);

        // Front frame: posts and lintel.
        b.seed = cx.H(511, gi);
        b.Box({gx0 - 0.06f, 0, zF - 0.08f}, {gx0 + 0.06f, kGH, zF + 0.02f}, F_NY);
        if (i == row.count - 1) b.Box({gx1 - 0.06f, 0, zF - 0.08f}, {gx1 + 0.06f, kGH, zF + 0.02f}, F_NY);
        b.Box({gx0 + 0.06f, 2.12f, zF - 0.06f}, {gx1 - 0.06f, kGH, zF + 0.01f});

        // Two door leaves on hinges at the posts; paint state per garage via seed, one leaf ajar.
        const float dw = (kGW - 0.12f) * 0.5f - 0.01f, dh = 2.08f;
        const float paint = cx.H(512, gi);
        const bool ajar = (i == row.count / 2 - 1);
        for (int leaf = 0; leaf < 2; ++leaf)
        {
            float hingeX = leaf == 0 ? gx0 + 0.06f : gx1 - 0.06f;
            float dir = leaf == 0 ? 1.0f : -1.0f;
            float ang = (ajar && leaf == 1) ? -dir * 24.0f : 0.0f;
            cx.b.xf = Xform::RotY(ang, {hingeX, 0, zF - 0.02f});
            b.seed = Clamp(paint + 0.06f * (cx.H(513, gi, static_cast<uint64_t>(leaf)) - 0.5f), 0.0f, 0.999f);
            float lx0 = dir > 0 ? 0.0f : -dw, lx1 = dir > 0 ? dw : 0.0f;
            b.Box({lx0, 0.04f, -0.02f}, {lx1, 0.04f + dh, 0.02f});
            for (float x = 0.12f; x < dw - 0.05f; x += 0.19f)
            {
                float rx = dir * x;
                b.Box({rx - 0.025f, 0.08f, 0.02f}, {rx + 0.025f, dh, 0.035f}, F_NZ);
            }
            float hx = dir * (dw - 0.12f); // handle / hasp near the meeting edge
            b.Box({hx - 0.02f, 1.0f, 0.02f}, {hx + 0.02f, 1.18f, 0.06f}, F_NZ);
            cx.b.xf = Xform{};
        }
        if (ajar)
        {
            // Something dark inside: a floor slab so the gap does not show the asphalt untouched.
            b.material = MAT_CONCRETE;
            b.seed = cx.H(514, gi);
            b.Box({gx0 + 0.05f, -0.02f, zB + 0.02f}, {gx1 - 0.05f, 0.02f, zF - 0.1f}, F_NY);
            b.material = MAT_RUST_METAL;
        }

        // Sagging roof: grid of quads over a slightly overhanging sheet; flat ceiling underneath.
        const float sag = 0.04f + 0.11f * cx.H(515, gi);
        const int NU = 6, NV = 8;
        const float rz0 = zB - 0.12f, rz1 = zF + 0.14f;
        auto RY = [&](int iu, int iv) {
            float u = static_cast<float>(iu) / NU, v = static_cast<float>(iv) / NV;
            return kGH + 0.05f - sag * std::sin(kPi * u) * std::sin(kPi * v);
        };
        auto RP = [&](int iu, int iv) {
            return V3{LerpF(gx0, gx1, static_cast<float>(iu) / NU), RY(iu, iv), LerpF(rz0, rz1, static_cast<float>(iv) / NV)};
        };
        b.material = MAT_ROOF;
        b.seed = cx.H(516, gi);
        for (int iv = 0; iv < NV; ++iv)
            for (int iu = 0; iu < NU; ++iu)
                b.Quad(RP(iu, iv), RP(iu + 1, iv), RP(iu + 1, iv + 1), RP(iu, iv + 1), kUp);
        b.material = MAT_RUST_METAL;
        b.flags = VF_NO_SNOW;
        b.Rect({gx0, kGH - 0.16f, rz0}, {gx1, kGH - 0.16f, rz1}, {0, -1, 0}); // below the deepest sag
        b.flags = 0;
        // Fascia strips front and back (the roof edge holds a lip of old snow).
        b.Box({gx0, kGH - 0.18f, rz1 - 0.03f}, {gx1, kGH + 0.08f, rz1 + 0.01f});
        b.Box({gx0, kGH - 0.18f, rz0 - 0.01f}, {gx1, kGH + 0.08f, rz0 + 0.03f});
    }
    // Row-end roof edges.
    b.Box({row.x0 - 0.06f, kGH - 0.18f, zB - 0.13f}, {row.x0, kGH + 0.08f, zF + 0.15f});
    b.Box({x1, kGH - 0.18f, zB - 0.13f}, {x1 + 0.06f, kGH + 0.08f, zF + 0.15f});
    cx.Reset();
}

// ---------------------------------------------------------------------------------------------
// Sagging railing fence between posts p[i]. Posts may lean; pickets follow the sagging top rail.
// ---------------------------------------------------------------------------------------------
void BuildFence(Ctx& cx, const std::vector<V3>& posts, uint64_t key)
{
    MeshBuilder& b = cx.b;
    cx.Reset();
    b.material = MAT_RUST_METAL;
    const float H = 1.45f;
    std::vector<V3> tops;
    for (size_t i = 0; i < posts.size(); ++i)
    {
        float lean = (cx.H(600, key, i) - 0.5f) * 0.12f;
        if (i == posts.size() / 2) lean = 0.22f; // one post pushed over by the snow plough
        V3 t = posts[i] + V3{0, H, lean};
        tops.push_back(t);
        b.seed = cx.H(601, key, i);
        b.Pole(posts[i] - kUp * 0.05f, t + kUp * 0.08f, 0.032f, 0.03f, 7, false, true);
    }
    for (size_t i = 0; i + 1 < posts.size(); ++i)
    {
        V3 a = tops[i], c = tops[i + 1];
        float sag = 0.06f + 0.14f * cx.H(602, key, i);
        b.seed = cx.H(603, key, i);
        for (int rail = 0; rail < 3; ++rail)
        {
            float f = rail == 0 ? 1.0f : (rail == 1 ? 0.55f : 0.1f);
            std::vector<V3> pts;
            std::vector<float> rs;
            for (int k = 0; k <= 8; ++k)
            {
                float t = static_cast<float>(k) / 8.0f;
                V3 p = Lerp(posts[i], posts[i + 1], t);
                V3 top = Lerp(a, c, t) - kUp * (sag * 4.0f * t * (1.0f - t));
                pts.push_back(Lerp(p, top, f));
                rs.push_back(rail == 0 ? 0.02f : 0.014f);
            }
            b.Tube(pts, rs, 5, false, false);
        }
        // Pickets.
        float len = HDist(posts[i], posts[i + 1]);
        int n = std::max(2, static_cast<int>(len / 0.16f));
        for (int k = 1; k < n; ++k)
        {
            if (cx.H(604, key, i * 100 + static_cast<uint64_t>(k)) < 0.08f) continue; // missing picket
            float t = static_cast<float>(k) / static_cast<float>(n);
            V3 p = Lerp(posts[i], posts[i + 1], t) + kUp * 0.04f;
            V3 top = Lerp(a, c, t) - kUp * (sag * 4.0f * t * (1.0f - t) - 0.06f);
            if (cx.H(605, key, i * 100 + static_cast<uint64_t>(k)) < 0.06f) // bent picket
            {
                V3 mid = Lerp(p, top, 0.5f) + V3{0, 0, 0.12f};
                b.Tube({p, mid, top}, {0.008f, 0.008f, 0.008f}, 4, false, true);
            }
            else
                b.Pole(p, top, 0.008f, 0.008f, 4, false, true);
        }
    }
    cx.Reset();
}

// ---------------------------------------------------------------------------------------------
// Low earth mound: a smooth polar heightfield that runs out tangent to the ground. Every vertex stays under 45 degrees
// and within kMoundMax of the ground, so the ground snow's bake takes all of it (street_snow.cpp IsGroundVertex) and the
// yard's one sheet of snow runs over it.
// ---------------------------------------------------------------------------------------------
void BuildMound(Ctx& cx, V3 c, float rx, float rz, float h, uint64_t key)
{
    MeshBuilder& b = cx.b;
    cx.Reset();
    b.material = MAT_DIRT;
    b.seed = cx.H(700, key);
    constexpr int S = 60, R = 14;
    float phase[6];
    for (int i = 0; i < 6; ++i) phase[i] = 2.0f * kPi * cx.H(701, key, static_cast<uint64_t>(i));
    auto Ground = [&](float x, float z) { return cx.site.groundAt ? cx.site.groundAt(x, z) : c.y; };
    // Height over the ground at plan offset (dx, dz): a dome with a lobed outline and a shallow metre-scale unevenness.
    auto Rise = [&](float dx, float dz) {
        // The top lies off centre, so one side is long and low; two slide tracks run down that side.
        const float off = 0.28f * std::max(0.0f, 1.0f - (dx * dx) / (rx * rx) - (dz * dz) / (rz * rz));
        const float ex = dx / rx - off * std::cos(phase[4]), ez = dz / rz - off * std::sin(phase[4]), ang = std::atan2(ez, ex);
        const float lobe = 0.86f + 0.08f * std::cos(2.0f * ang + phase[0]) + 0.05f * std::cos(3.0f * ang + phase[1]);
        const float q = std::max(0.0f, 1.0f - (ex * ex + ez * ez) / (lobe * lobe));
        const float uneven = 1.0f + 0.10f * std::sin(2.9f * dx + 1.3f * dz + phase[2]) + 0.07f * std::sin(-2.1f * dx + 4.3f * dz + phase[3]);
        const float dome = q * q * uneven, over = std::max(0.0f, dome - 0.62f);
        const float worn = dome - over * over / (over + 0.25f);   // the top trodden flat
        float slide = 0.0f;
        for (float turn : {-0.35f, 0.45f})
        {
            const float ca = std::cos(phase[4] + kPi + turn), sa = std::sin(phase[4] + kPi + turn);
            const float run = ex * ca + ez * sa, side = (ex * sa - ez * ca) * 0.5f * (rx + rz) / 0.17f;
            const float in = Clamp((run - 0.1f) / 0.2f, 0.0f, 1.0f) * Clamp((0.95f - run) / 0.3f, 0.0f, 1.0f);
            slide = std::max(slide, in * std::exp(-side * side));
        }
        return h * worn * (1.0f - 0.35f * slide);
    };
    auto At = [&](float dx, float dz) { return V3{c.x + dx, Ground(c.x + dx, c.z + dz) - 0.01f + Rise(dx, dz), c.z + dz}; };
    std::vector<V3> pos;
    std::vector<uint32_t> ids;
    auto Vert = [&](float dx, float dz) {
        constexpr float e = 0.02f;
        V3 n = Normalize(Cross(At(dx, dz + e) - At(dx, dz - e), At(dx + e, dz) - At(dx - e, dz)));
        if (n.y < 0) n = n * -1.0f;
        const V3 T = Normalize(V3{1, 0, 0} - n * n.x), p = At(dx, dz);
        pos.push_back(p);
        ids.push_back(b.EmitUV(p, n, T, Cross(n, T), p.x, p.z));
    };
    Vert(0, 0);
    for (int r = 1; r <= R; ++r)
        for (int s = 0; s < S; ++s)
        {
            const float a = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(S), rr = static_cast<float>(r) / static_cast<float>(R);
            Vert(std::cos(a) * rx * rr, std::sin(a) * rz * rr);
        }
    auto Id = [&](int r, int s) { return static_cast<size_t>(r == 0 ? 0 : 1 + (r - 1) * S + s % S); };
    auto Tri = [&](size_t i, size_t j, size_t k) { b.Tri(ids[i], ids[j], ids[k], pos[i], pos[j], pos[k], kUp); };
    for (int s = 0; s < S; ++s)
    {
        Tri(0, Id(1, s), Id(1, s + 1));
        for (int r = 1; r < R; ++r)
        {
            Tri(Id(r, s), Id(r + 1, s), Id(r + 1, s + 1));
            Tri(Id(r, s), Id(r + 1, s + 1), Id(r, s + 1));
        }
    }
    cx.Reset();
    cx.occupied.push_back({c.x - rx, c.z - rz, c.x + rx, c.z + rz});
}

} // namespace

// =============================================================================================
void BuildProps(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene)
{
    const float savedCell = b.maxCell;
    b.maxCell = 0.75f;
    const uint64_t pseed = static_cast<uint64_t>(cfg.Int("scenery", "prop_seed", cfg.Int("scenery", "tree_seed", 7) + 1000));
    Ctx cx{site, b, scene, pseed, {}};
    cx.Reset();

    const V3 play{site.playground.x, site.groundY, site.playground.z};
    cx.occupied.push_back({play.x - 5.6f, play.z - 4.6f, play.x + 5.6f, play.z + 4.8f});

    // Entrances of the main block (nearest footprint 0) get the lamps and benches.
    std::vector<V3> mainEntrances;
    std::vector<V3> entranceOut;
    for (const V3& e : site.entrances)
    {
        size_t fi = 0;
        float bd = 1e30f;
        for (size_t f = 0; f < site.footprints.size(); ++f)
        {
            float d = DistArea(site.footprints[f].area, e.x, e.z);
            if (d < bd)
            {
                bd = d;
                fi = f;
            }
        }
        if (fi == 0)
        {
            mainEntrances.push_back(e);
            entranceOut.push_back(site.footprints.empty() ? V3{0, 0, -1} : site.footprints[0].courtyardDir);
        }
    }
    if (mainEntrances.empty())
        for (const V3& e : site.entrances)
        {
            mainEntrances.push_back(e);
            entranceOut.push_back({0, 0, -1});
        }

    // ---- Garage row along the far -Z edge of the courtyard ----------------------------------
    GarageRow row;
    {
        int n = std::clamp(cfg.Int("scenery", "garage_count", 8), 0, 16);
        const float bias = cfg.Num("scenery", "garage_side", 1.0f); // +1: prefer the row east of the playground
        while (n >= 3 && !row.valid)
        {
            const float len = kGW * static_cast<float>(n);
            row.zB = cfg.Has("scenery", "garage_line_z") ? cfg.Num("scenery", "garage_line_z", 0.0f) : site.courtyard.z0 + 1.5f;
            row.zF = row.zB + kGD;
            float best = 1e30f;
            for (float x0 = site.courtyard.x0 + 2.0f; x0 + len < site.courtyard.x1 - 2.0f; x0 += 0.5f)
            {
                Area a{x0 - 0.3f, row.zB - 0.8f, x0 + len + 0.3f, row.zF + 1.5f};
                bool ok = cx.Free(a, 0.0f);
                for (float x = a.x0; ok && x <= a.x1; x += 0.5f)
                    for (float z = a.z0; ok && z <= a.z1; z += 0.5f)
                        if (SiteBlocked(site, x, z, 0.2f)) ok = false;
                if (!ok) continue;
                float cxr = x0 + 0.5f * len - play.x;
                float score = std::fabs(cxr) + (cxr * bias < 0 ? 20.0f : 0.0f);
                if (score < best)
                {
                    best = score;
                    row.x0 = x0;
                    row.count = n;
                    row.valid = true;
                }
            }
            if (!row.valid) n -= 1;
        }
        if (row.valid)
        {
            BuildGarages(cx, row);
            cx.occupied.push_back({row.x0 - 0.3f, row.zB - 0.3f, row.x0 + kGW * static_cast<float>(row.count) + 0.3f, row.zF + 1.2f});
        }
    }

    // ---- Street lamps -------------------------------------------------------------------------
    const int lampCount = std::max(0, cfg.Int("scenery", "lamps", 4));
    const float lampRange = cfg.Num("scenery", "lamp_range", 22.0f);
    const float lampI = cfg.Num("scenery", "lamp_intensity", 60.0f);
    auto spotOk = [&](float x, float z) {
        return !SiteBlocked(site, x, z, 0.75f) && !InFootprint(site, x, z, 2.5f) && cx.Inside(x, z, 1.0f) &&
               cx.Free({x - 0.3f, z - 0.3f, x + 0.3f, z + 0.3f}, 0.4f);
    };
    auto nearestPath = [&](float x, float z, V3& at) {
        float bestD = 1e30f;
        for (const Area& p : site.paths)
        {
            float d = DistArea(p, x, z);
            if (d < bestD)
            {
                bestD = d;
                at = ClosestOnArea(p, x, z);
            }
        }
        return bestD;
    };
    std::vector<LampSpot> cands;
    {
        // Candidate pole spots: ~1 m beside a path, clear of footprints and other props.
        const float step = 0.5f;
        for (float x = site.courtyard.x0 + 2.0f; x < site.courtyard.x1 - 2.0f; x += step)
            for (float z = site.courtyard.z0 + 2.0f; z < site.courtyard.z1 - 2.0f; z += step)
            {
                if (!spotOk(x, z)) continue;
                V3 at;
                float d = nearestPath(x, z, at);
                if (d < 0.8f || d > 1.3f) continue;
                V3 dir = at - V3{x, 0, z};
                dir.y = 0;
                if (Length(dir) < 1e-3f) continue;
                cands.push_back({{x, site.groundY, z}, Normalize(dir)});
            }
        if (cands.empty())
        {
            // No paths known: fall back to spots 4-9 m in front of the entrances.
            for (size_t e = 0; e < mainEntrances.size(); ++e)
                for (float dz = 4.0f; dz <= 9.0f; dz += 0.5f)
                    for (float dx = -3.0f; dx <= 3.0f; dx += 0.5f)
                    {
                        V3 p = mainEntrances[e] + entranceOut[e] * dz + V3{dx, 0, 0};
                        if (!spotOk(p.x, p.z)) continue;
                        cands.push_back({{p.x, site.groundY, p.z}, {dx < 0 ? 1.0f : -1.0f, 0, 0}});
                    }
        }
    }
    std::vector<LampSpot> lamps;
    auto minDistToLamps = [&](V3 p) {
        float m = 1e30f;
        for (const LampSpot& l : lamps) m = std::min(m, HDist(l.base, p));
        return m;
    };
    auto armTip = [](const LampSpot& s) { return s.base + s.armDir * 1.5f; };
    auto entranceDist = [&](V3 p) {
        float de = 1e30f;
        for (const V3& e : mainEntrances) de = std::min(de, HDist(e, p));
        return de;
    };
    if (lampCount > 0)
    {
        // Lamp 0: its pool dimly reaches the playground (10-14 m), prefer one close to the main entrances.
        int best = -1;
        float bestS = 1e30f;
        for (size_t i = 0; i < cands.size(); ++i)
        {
            float d = HDist(armTip(cands[i]), play);
            if (d < 10.0f || d > 14.0f) continue;
            float s = std::fabs(d - 12.0f) + 0.15f * entranceDist(cands[i].base);
            if (s < bestS)
            {
                bestS = s;
                best = static_cast<int>(i);
            }
        }
        LampSpot first{};
        bool haveFirst = false;
        if (best >= 0)
        {
            first = cands[static_cast<size_t>(best)];
            haveFirst = true;
        }
        else
        {
            // No path that close: a free-standing lamp 12 m from the playground, on the side facing the
            // block, arm reaching toward the nearest path (or toward the playground if none).
            float bs = 1e30f;
            for (int k = 0; k < 72; ++k)
            {
                float a = 2.0f * kPi * static_cast<float>(k) / 72.0f;
                for (float r = 11.0f; r <= 13.01f; r += 0.5f)
                {
                    V3 p = play + V3{std::cos(a) * r, 0, std::sin(a) * r};
                    if (!spotOk(p.x, p.z)) continue;
                    V3 at;
                    float dp = nearestPath(p.x, p.z, at);
                    V3 dir = (site.paths.empty() || dp > 6.0f) ? play - p : at - p;
                    dir.y = 0;
                    if (Length(dir) < 1e-3f) continue;
                    LampSpot s{{p.x, site.groundY, p.z}, Normalize(dir)};
                    float d = HDist(armTip(s), play);
                    if (d < 10.0f || d > 14.0f) continue;
                    float sc = entranceDist(p) + 0.5f * std::fabs(d - 12.0f);
                    if (sc < bs)
                    {
                        bs = sc;
                        first = s;
                        haveFirst = true;
                    }
                }
            }
        }
        if (!haveFirst && !cands.empty())
        {
            first = cands[0];
            haveFirst = true;
        }
        if (haveFirst) lamps.push_back(first);
        // The rest: serve the main entrance farthest from any lamp, ~7 m from it, pools spaced >= 17 m.
        for (float minSpacing : {17.0f, 14.0f, 11.0f, 7.0f})
        {
            while (haveFirst && static_cast<int>(lamps.size()) < lampCount)
            {
                V3 target = play;
                float far = -1.0f;
                for (const V3& e : mainEntrances)
                {
                    float d = minDistToLamps(e);
                    if (d > far)
                    {
                        far = d;
                        target = e;
                    }
                }
                int pick = -1;
                float ps = 1e30f;
                for (size_t i = 0; i < cands.size(); ++i)
                {
                    if (minDistToLamps(cands[i].base) < minSpacing) continue;
                    float s = std::fabs(HDist(cands[i].base, target) - 7.0f) - 0.08f * std::min(minDistToLamps(cands[i].base), 40.0f);
                    if (s < ps)
                    {
                        ps = s;
                        pick = static_cast<int>(i);
                    }
                }
                if (pick < 0) break;
                lamps.push_back(cands[static_cast<size_t>(pick)]);
            }
            if (static_cast<int>(lamps.size()) >= lampCount) break;
        }
        // Sort along x so seeds are stable; the flicker channel goes to the playground lamp.
        const LampSpot playLamp = lamps.empty() ? LampSpot{} : lamps[0];
        std::sort(lamps.begin(), lamps.end(), [](const LampSpot& a, const LampSpot& c) { return a.base.x < c.base.x; });
        bool flickerGiven = false;
        for (size_t i = 0; i < lamps.size(); ++i)
        {
            const LampSpot& l = lamps[i];
            float lean = (cx.H(800, i) - 0.5f) * 0.02f;
            V3 lens = BuildLamp(cx, l, true, lean, cx.H(801, i));
            PointLight pl{};
            // One light description (src/shared/light_desc.h) drives the lens you see, the pool on the ground, the
            // halo in the fog and the bake: a sphere the size of the 0.48 x 0.21 m lens (equal area, r = 0.18 m) just
            // under it, aimed down by the reflector, on the district street circuit.
            pl.pos = {lens.x, lens.y - 0.08f, lens.z};
            pl.range = lampRange;
            pl.color = {1.0f, 0.5f, 0.15f};
            pl.intensity = lampI;
            pl.radius = 0.18f;
            pl.axis = {0.0f, -1.0f, 0.0f};
            pl.coneCos = 0.34f;          // full beam within 70 degrees of straight down
            pl.coneSoft = 0.15f;
            pl.outside = 0.05f;          // flat lens: little light above the horizon
            bool flick = !flickerGiven && HDist(l.base, playLamp.base) < 1e-3f;
            flickerGiven = flickerGiven || flick;
            pl.routing = LightRouting(LIGHT_CHANNEL_STREET, flick ? 1 : -1, !flick);
            scene.lights.push_back(pl);
            cx.occupied.push_back({l.base.x - 0.4f, l.base.z - 0.4f, l.base.x + 0.4f, l.base.z + 0.4f});
        }
        // Broken lamp: dark, leaning, far from the lit ones (prefer near the garages / playground side).
        {
            V3 pref = row.valid ? V3{row.x0 + 0.5f * kGW * static_cast<float>(row.count), 0, row.zF + 4.0f} : play;
            int pick = -1;
            float ps = 1e30f;
            for (size_t i = 0; i < cands.size(); ++i)
            {
                float m = minDistToLamps(cands[i].base);
                if (m < 12.0f) continue;
                if (!cx.Free({cands[i].base.x - 0.3f, cands[i].base.z - 0.3f, cands[i].base.x + 0.3f, cands[i].base.z + 0.3f},
                             0.5f))
                    continue;
                float s = HDist(cands[i].base, pref) - 0.3f * std::min(m, 20.0f);
                if (s < ps)
                {
                    ps = s;
                    pick = static_cast<int>(i);
                }
            }
            LampSpot broken{};
            bool have = pick >= 0;
            if (have) broken = cands[static_cast<size_t>(pick)];
            if (row.valid)
            {
                // Better still: by the garage row's end, arm over the apron.
                const float x1 = row.x0 + kGW * static_cast<float>(row.count);
                for (float dx : {1.6f, 2.2f, 2.8f})
                {
                    V3 p{x1 + dx, site.groundY, row.zF + 1.0f};
                    if (spotOk(p.x, p.z) && minDistToLamps(p) > 12.0f)
                    {
                        broken = {p, Normalize(V3{-1.0f, 0, 0.6f})};
                        have = true;
                        break;
                    }
                }
            }
            if (have)
            {
                BuildLamp(cx, broken, false, 4.5f * kPi / 180.0f, cx.H(802));
                cx.occupied.push_back({broken.base.x - 0.4f, broken.base.z - 0.4f, broken.base.x + 0.4f, broken.base.z + 0.4f});
            }
        }
    }

    // ---- Playground ---------------------------------------------------------------------------
    BuildPlayground(cx, play);

    // ---- Benches near the main entrances: 3-6 m out, beside the path ---------------------------
    {
        const int nb = std::max(0, cfg.Int("scenery", "bench_count", 3));
        const size_t ne = mainEntrances.size();
        int placed = 0;
        std::vector<float> outs;
        for (float d = 3.0f; d <= 6.01f; d += 0.25f) outs.push_back(d);
        for (float d = 2.0f; d <= 2.8f; d += 0.25f) outs.push_back(d);
        for (float d = 6.5f; d <= 12.01f; d += 0.5f) outs.push_back(d);
        std::vector<int> used(ne, 0);
        for (int i = 0; i < nb && ne > 0; ++i)
        {
            const size_t ui = static_cast<size_t>(i), unb = static_cast<size_t>(nb);
            const size_t pe = unb <= ne ? std::min(ne - 1, (ui * ne + ne / 2) / unb) : ui % ne;
            // Preferred entrance first, then the others by distance in the row (unused before used).
            std::vector<size_t> order;
            for (size_t k = 0; k < ne; ++k) order.push_back(k);
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t c) {
                auto key = [&](size_t k) { return used[k] * 100 + static_cast<int>(k > pe ? k - pe : pe - k); };
                return key(a) < key(c);
            });
            const float pref = (cx.H(410, ui) < 0.5f) ? -1.0f : 1.0f;
            auto tryEntrance = [&](size_t ei) {
                const V3 e = mainEntrances[ei], out = entranceOut[ei];
                const V3 lat = Normalize(Cross(kUp, out));
                for (float dOut : outs)
                    for (int orient = 0; orient < 2; ++orient)
                        for (float s = 1.4f; s <= 4.5f; s += 0.2f)
                            for (int sgn = -1; sgn <= 1; sgn += 2)
                            {
                                const float side = static_cast<float>(sgn) * pref;
                                const V3 p = e + out * dOut + lat * (side * s);
                                // orient 0: long axis along the path, seat facing it; 1: facing the courtyard.
                                const V3 facing = orient == 0 ? lat * (-side) : out;
                                const V3 longW{-facing.z, 0, facing.x};
                                bool ok = true;
                                for (float a = -1.0f; a <= 1.01f && ok; a += 0.25f)
                                    for (float zl = -0.3f; zl <= 0.41f && ok; zl += 0.175f)
                                    {
                                        V3 q = p + longW * a - facing * zl;
                                        if (SiteBlocked(site, q.x, q.z, 0.25f) || InFootprint(site, q.x, q.z, 1.0f) ||
                                            !cx.Inside(q.x, q.z, 1.0f))
                                            ok = false;
                                    }
                                const Area ar{p.x - 1.1f, p.z - 1.1f, p.x + 1.1f, p.z + 1.1f};
                                if (!ok || !cx.Free(ar, 0.0f)) continue;
                                BuildBench(cx, {p.x, site.groundY, p.z}, facing, i, placed == 1);
                                cx.occupied.push_back(ar);
                                ++placed;
                                ++used[ei];
                                return true;
                            }
                return false;
            };
            for (size_t ei : order)
                if (tryEntrance(ei)) break;
        }
    }

    // ---- Fence: continues the garage row's back line, sagging, broken where paths cross ---------
    if (row.valid)
    {
        const float x1 = row.x0 + kGW * static_cast<float>(row.count);
        for (int side = 0; side < 2; ++side)
        {
            std::vector<V3> posts;
            float z = row.zB - 0.4f;
            for (int k = 0; k < 7; ++k)
            {
                float x = side == 0 ? x1 + 0.6f + 2.4f * static_cast<float>(k) : row.x0 - 0.6f - 2.4f * static_cast<float>(k);
                bool ok = !SiteBlocked(site, x, z, 0.3f) && cx.Inside(x, z, 0.3f) && !InFootprint(site, x, z, 0.5f);
                if (ok && k > 0) ok = cx.Free({std::min(x, posts.back().x), z - 0.3f, std::max(x, posts.back().x), z + 0.3f}, 0.0f);
                if (!ok) break;
                posts.push_back({x, site.groundY, z});
            }
            if (side == 1 && posts.size() > 4) posts.resize(4);
            if (posts.size() >= 2)
            {
                BuildFence(cx, posts, static_cast<uint64_t>(side));
                float xa = std::min(posts.front().x, posts.back().x), xb = std::max(posts.front().x, posts.back().x);
                cx.occupied.push_back({xa, z - 0.4f, xb, z + 0.4f});
            }
        }
    }

    // ---- Mounds where old snow piled up --------------------------------------------------------
    {
        struct MC { V3 c; float rx, rz, h; };
        std::vector<MC> want;
        if (row.valid)
        {
            const float x1 = row.x0 + kGW * static_cast<float>(row.count);
            want.push_back({{row.x0 - 1.6f, 0, row.zF - 0.5f}, 1.4f, 2.2f, 0.45f});
            want.push_back({{x1 + 1.8f, 0, row.zF - 1.6f}, 1.3f, 1.7f, 0.38f});
            want.push_back({{row.x0 + 1.5f * kGW, 0, row.zF + 2.6f}, 1.3f, 0.9f, 0.3f}); // drift before a door nobody opens
        }
        want.push_back({play + V3{-7.4f, 0, -3.0f}, 1.5f, 1.1f, 0.4f});
        want.push_back({play + V3{7.1f, 0, 3.0f}, 1.2f, 1.6f, 0.35f});
        for (size_t e = 0; e < mainEntrances.size() && e < 4; ++e)
        {
            float sgn = (e % 2) ? 1.0f : -1.0f;
            want.push_back({mainEntrances[e] + V3{sgn * 4.2f, 0, -2.2f}, 1.1f, 0.6f, 0.28f});
            want.push_back({mainEntrances[e] + V3{-sgn * 5.0f, 0, -11.6f - 1.5f * cx.H(720, e)}, 1.3f, 0.9f, 0.32f});
        }
        size_t k = 0;
        for (const MC& m : want)
        {
            ++k;
            V3 c = m.c;
            c.y = site.groundY;
            float r = std::max(m.rx, m.rz);
            if (!cx.Inside(c.x, c.z, r)) continue;
            if (SiteBlocked(site, c.x, c.z, r + 0.1f) || InFootprint(site, c.x, c.z, r + 0.5f)) continue;
            if (!cx.Free({c.x - m.rx, c.z - m.rz, c.x + m.rx, c.z + m.rz}, 0.1f)) continue;
            BuildMound(cx, c, m.rx, m.rz, m.h, k);
        }
    }

    cx.Reset();
    b.material = MAT_CONCRETE;
    b.seed = 0;
    b.maxCell = savedCell;
}

} // namespace sw::geo

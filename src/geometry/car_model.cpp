// car_model.cpp - parked Soviet cars as real geometry (street track). See car_model.h and docs/agent-reports/street.md
// "Parked cars" for the sources (C1-C9) behind every figure below.
//
// Body frame: origin on the ground plane at the middle of the wheelbase, +X forward, +Y up, +Z to the car's left
// (scenery_life.cpp's Frame convention: X, Y, Z right-handed in the maths sense, so Z x X = Y).
#include "geometry/car_model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sw::geo {
namespace {

constexpr float kDeg = kPi / 180.0f;
float Sat(float v) { return Clamp(v, 0.0f, 1.0f); }
float Smooth(float a, float b, float x)
{
    float t = Sat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// ------------------------------------------------------------------ references (street.md C1-C6)
const CarReference kRefs[] = {
    // VAZ-2101 (C1 ru.wikipedia; tyre 6.15-13 / 155-13, C4 C5): 155 mm x 82 % on a 13" seat.
    {"VAZ-2101", 4.073f, 1.611f, 1.382f, 2.424f, 1.349f, 1.305f, 0.1651f + 0.82f * 0.155f, 0.155f, 0.1651f, "6.15-13 (155-13)"},
    // Moskvich-412 (C2 ru.wikipedia; tyre 6.45-13 = 165/80R13, C6).
    {"Moskvich-412", 4.250f, 1.550f, 1.480f, 2.400f, 1.270f, 1.270f, 0.1651f + 0.80f * 0.165f, 0.165f, 0.1651f, "6.45-13 (165/80R13)"},
    // GAZ-24 Volga (C3 ru.wikipedia; tyre 7.35-14 = 185/80R14, C5).
    {"GAZ-24", 4.735f, 1.800f, 1.490f, 2.800f, 1.470f, 1.420f, 0.1778f + 0.80f * 0.185f, 0.185f, 0.1778f, "7.35-14 (185/80R14)"},
};

// ------------------------------------------------------------------ shape of each model (body frame, metres)
struct Shape
{
    CarModelId id;
    const CarReference* ref;
    float ohF;                  // front axle to the front bumper face
    float bumperOut;            // bumper face ahead of / behind the body ends
    float underY, apronF, apronR, sillTop, shoulderY, beltY;
    float bonnetFrontY, deckY, tailTopY, crown;
    float tumbleIn, beltIn, cornerF, cornerR;
    float xCowl, xRoofF, xRoofR, xDeck;        // windscreen base, roof front, roof rear, rear screen base (centreline)
    float ghBaseIn, railHalf, rcB, rcT, bowF, bowR, roofCrown;
    float xB, bW, aSide, cW0, cW1, vent;       // B pillar centre and width, A pillar side strip, C pillar side widths, vent bar
    float xDoorB1, xDoorB2, xDoorR;            // front door rear edge, rear door front edge, rear door rear edge
    float bonnetRearIn, bootFrontIn, bootRearIn; // bonnet rear cut behind... (distances from features, see Setup)
    float seamIn, archGap;
    int headlamps;   // 1 one round per side, 2 two round per side, 3 rectangular
    int grille;      // 0 bars (VAZ: 9 vertical bars, C1), 1 egg-crate with wide low cells (C2), 2 "baleen" plates (C3)
    int tail;        // 0 corner clusters, 1 horizontal with triangular turn lamps on fins (C2), 2 vertical (C3)
    float moulding;  // y of the side moulding (0: along the sill)
    float finRise;   // rear wing fins (Moskvich-412, C2)
    float hubcapR;   // chrome hubcap radius
    float lampY, bumperY, bumperH;
    float clearance; // published ground clearance (C1-C3): the lowest point, the rear axle's differential
    // derived
    float L, W, H, WB, tF, tR, R, tw, rimR;
    float bodyF, bodyR, railY, zIn, zGHb, yFloor, xTubF, xTubR, xBonnetR, xBonF, xBootF, xBootR, xDoorF;
};

Shape MakeShape(CarModelId id)
{
    Shape s{};
    s.id = id;
    s.ref = &kRefs[static_cast<int>(id)];
    switch (id)
    {
    case CarModelId::Vaz2101:
        s.ohF = 0.80f; s.bumperOut = 0.075f;
        s.underY = 0.235f; s.apronF = 0.33f; s.apronR = 0.34f; s.sillTop = 0.31f; s.shoulderY = 0.68f; s.beltY = 0.92f;
        s.bonnetFrontY = 0.80f; s.deckY = 0.905f; s.tailTopY = 0.86f; s.crown = 0.028f;
        s.tumbleIn = 0.035f; s.beltIn = 0.032f; s.cornerF = 0.12f; s.cornerR = 0.13f;
        s.xCowl = 0.80f; s.xRoofF = 0.31f; s.xRoofR = -1.02f; s.xDeck = -1.36f;
        s.ghBaseIn = 0.045f; s.railHalf = 0.625f; s.rcB = 0.18f; s.rcT = 0.12f; s.bowF = 0.045f; s.bowR = 0.03f; s.roofCrown = 0.035f;
        s.xB = -0.335f; s.bW = 0.07f; s.aSide = 0.025f; s.cW0 = 0.18f; s.cW1 = 0.10f; s.vent = 0.21f;
        s.xDoorB1 = -0.300f; s.xDoorB2 = -0.330f; s.xDoorR = -1.06f;
        s.seamIn = 0.055f; s.archGap = 0.072f;
        s.headlamps = 1; s.grille = 0; s.tail = 0; s.moulding = 0.0f; s.finRise = 0.0f; s.hubcapR = 0.075f;
        s.lampY = 0.655f; s.bumperY = 0.44f; s.bumperH = 0.085f; s.clearance = 0.170f;
        break;
    case CarModelId::Moskvich412:
        s.ohF = 0.86f; s.bumperOut = 0.08f;
        s.underY = 0.245f; s.apronF = 0.34f; s.apronR = 0.36f; s.sillTop = 0.32f; s.shoulderY = 0.70f; s.beltY = 0.95f;
        s.bonnetFrontY = 0.80f; s.deckY = 0.935f; s.tailTopY = 0.89f; s.crown = 0.03f;
        s.tumbleIn = 0.03f; s.beltIn = 0.03f; s.cornerF = 0.11f; s.cornerR = 0.10f;
        s.xCowl = 0.76f; s.xRoofF = 0.25f; s.xRoofR = -1.00f; s.xDeck = -1.40f;
        s.ghBaseIn = 0.045f; s.railHalf = 0.595f; s.rcB = 0.17f; s.rcT = 0.11f; s.bowF = 0.04f; s.bowR = 0.03f; s.roofCrown = 0.035f;
        s.xB = -0.34f; s.bW = 0.07f; s.aSide = 0.025f; s.cW0 = 0.17f; s.cW1 = 0.09f; s.vent = 0.20f;
        s.xDoorB1 = -0.305f; s.xDoorB2 = -0.335f; s.xDoorR = -1.08f;
        s.seamIn = 0.055f; s.archGap = 0.070f;
        s.headlamps = 3; s.grille = 1; s.tail = 1; s.moulding = 0.72f; s.finRise = 0.025f; s.hubcapR = 0.10f;
        s.lampY = 0.665f; s.bumperY = 0.45f; s.bumperH = 0.09f; s.clearance = 0.173f;
        break;
    default: // GAZ-24
        s.ohF = 0.88f; s.bumperOut = 0.09f;
        s.underY = 0.255f; s.apronF = 0.35f; s.apronR = 0.37f; s.sillTop = 0.335f; s.shoulderY = 0.745f; s.beltY = 0.965f;
        s.bonnetFrontY = 0.84f; s.deckY = 0.95f; s.tailTopY = 0.915f; s.crown = 0.034f;
        s.tumbleIn = 0.04f; s.beltIn = 0.035f; s.cornerF = 0.14f; s.cornerR = 0.14f;
        s.xCowl = 0.90f; s.xRoofF = 0.35f; s.xRoofR = -1.12f; s.xDeck = -1.58f;
        s.ghBaseIn = 0.05f; s.railHalf = 0.70f; s.rcB = 0.20f; s.rcT = 0.13f; s.bowF = 0.05f; s.bowR = 0.035f; s.roofCrown = 0.04f;
        s.xB = -0.30f; s.bW = 0.075f; s.aSide = 0.03f; s.cW0 = 0.22f; s.cW1 = 0.12f; s.vent = 0.23f;
        s.xDoorB1 = -0.262f; s.xDoorB2 = -0.295f; s.xDoorR = -1.18f;
        s.seamIn = 0.06f; s.archGap = 0.075f;
        s.headlamps = 2; s.grille = 2; s.tail = 2; s.moulding = 0.755f; s.finRise = 0.0f; s.hubcapR = 0.165f;
        s.lampY = 0.69f; s.bumperY = 0.45f; s.bumperH = 0.10f; s.clearance = 0.180f;
        break;
    }
    const CarReference& r = *s.ref;
    s.L = r.length; s.W = r.width; s.H = r.height; s.WB = r.wheelbase; s.tF = r.trackFront; s.tR = r.trackRear;
    s.R = r.tyreRadius; s.tw = r.tyreWidth; s.rimR = r.rimRadius;
    const float front = 0.5f * s.WB + s.ohF;
    s.bodyF = front - s.bumperOut;
    s.bodyR = front - s.L + s.bumperOut;
    s.railY = s.H - s.roofCrown;
    s.zGHb = 0.5f * s.W - s.beltIn - s.ghBaseIn;
    s.zIn = s.zGHb - 0.04f;
    s.yFloor = s.underY + 0.075f;
    s.xTubF = s.xCowl - 0.33f;
    s.xTubR = s.xDeck + 0.24f;
    s.xBonnetR = s.xCowl + 0.07f;
    s.xBonF = s.bodyF - 0.03f;
    s.xBootF = s.xDeck - 0.05f;
    s.xBootR = s.bodyR + 0.07f;
    s.xDoorF = s.xCowl - s.bowF - s.rcB + 0.005f;
    return s;
}

// ------------------------------------------------------------------ frame
struct Frame
{
    V3 o, ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1};
    V3 P(V3 p) const { return o + ax * p.x + ay * p.y + az * p.z; }
    V3 D(V3 d) const { return ax * d.x + ay * d.y + az * d.z; }
    V3 Inv(V3 p) const
    {
        V3 d = p - o;
        return {Dot(d, ax), Dot(d, ay), Dot(d, az)};
    }
    V3 InvD(V3 d) const { return {Dot(d, ax), Dot(d, ay), Dot(d, az)}; }
};

// ------------------------------------------------------------------ smooth grid emitter
// Points p[i * nv + j] in frame coordinates. Cells (i, j) span lines i..i+1 and j..j+1 (wrapping when asked).
// Normals are averaged over the cells around a point that share its material and are not across a crease line,
// so curved panels are smooth and creases, grooves and material borders stay hard. Zero-area triangles are dropped.
struct Grid
{
    int nu = 0, nv = 0;
    bool wrapU = false, wrapV = false, flip = false;
    std::vector<V3> p;
    std::vector<uint8_t> creaseU, creaseV;   // per line
    std::vector<int> mat;                    // per cell, -1 = skip
    void Init(int u, int v, bool wu, bool wv)
    {
        nu = u; nv = v; wrapU = wu; wrapV = wv;
        p.assign(static_cast<size_t>(u) * static_cast<size_t>(v), V3{});
        creaseU.assign(static_cast<size_t>(u), 0);
        creaseV.assign(static_cast<size_t>(v), 0);
        mat.assign(static_cast<size_t>(CellsU()) * static_cast<size_t>(CellsV()), -1);
    }
    int CellsU() const { return wrapU ? nu : nu - 1; }
    int CellsV() const { return wrapV ? nv : nv - 1; }
    V3& At(int i, int j) { return p[static_cast<size_t>(i) * static_cast<size_t>(nv) + static_cast<size_t>(j)]; }
    const V3& At(int i, int j) const { return p[static_cast<size_t>(i) * static_cast<size_t>(nv) + static_cast<size_t>(j)]; }
    int& Mat(int ci, int cj) { return mat[static_cast<size_t>(ci) * static_cast<size_t>(CellsV()) + static_cast<size_t>(cj)]; }
    int MatAt(int ci, int cj) const
    {
        if (wrapU) ci = (ci % CellsU() + CellsU()) % CellsU();
        if (wrapV) cj = (cj % CellsV() + CellsV()) % CellsV();
        if (ci < 0 || cj < 0 || ci >= CellsU() || cj >= CellsV()) return -1;
        return mat[static_cast<size_t>(ci) * static_cast<size_t>(CellsV()) + static_cast<size_t>(cj)];
    }
};

struct Emitter
{
    MeshBuilder& b;
    const Frame& F;
    std::function<void(uint32_t material)> onMaterial;   // sets b.material / b.flags / b.seed per material

    void SetMat(uint32_t m)
    {
        b.material = m;
        if (onMaterial) onMaterial(m);
    }

    // Pushes a triangle wound to face wn, and guarantees every corner's shading normal lies on the triangle's front
    // side: a corner whose smoothed normal does not (a sliver in a 1 mm step, a squashed tyre patch) gets its own
    // vertex with the face normal, so no smoothing ever shows a back face.
    void SafeTri(uint32_t ia, uint32_t ib, uint32_t ic, V3 pa, V3 pb, V3 pc, V3 wn)
    {
        V3 cr = Cross(pb - pa, pc - pa);
        if (Dot(cr, wn) < 0)
        {
            std::swap(ib, ic);
            std::swap(pb, pc);
            cr = -cr;
        }
        const float len = Length(cr);
        if (len < 2e-9f) return;
        const V3 fn = cr * (1.0f / len);
        auto& Vs = b.mesh().vertices;
        auto Fix = [&](uint32_t& i) {
            Vertex v = Vs[i];
            if (Dot(V3{v.normal.x, v.normal.y, v.normal.z}, fn) > 0.02f) return;
            V3 t{v.tangent.x, v.tangent.y, v.tangent.z};
            t = t - fn * Dot(t, fn);
            t = Dot(t, t) > 1e-12f ? Normalize(t) : AnyPerp(fn);
            const V3 bt = Cross(fn, t);
            v.normal = {fn.x, fn.y, fn.z};
            v.tangent = {t.x, t.y, t.z};
            v.bitangent = {bt.x, bt.y, bt.z};
            i = static_cast<uint32_t>(Vs.size());
            Vs.push_back(v);
        };
        Fix(ia);
        Fix(ib);
        Fix(ic);
        b.Tri(ia, ib, ic, pa, pb, pc, fn);
    }

    V3 CellNormal(const Grid& g, int ci, int cj) const
    {
        const int i1 = (ci + 1) % g.nu, j1 = (cj + 1) % g.nv;
        V3 a = g.At(ci, cj), bq = g.At(i1, cj), c = g.At(i1, j1), d = g.At(ci, j1);
        V3 n = Cross(c - a, d - bq);
        return g.flip ? -n : n;
    }

    void Emit(const Grid& g)
    {
        const int cu = g.CellsU(), cv = g.CellsV();
        std::vector<V3> cn(static_cast<size_t>(cu) * static_cast<size_t>(cv));
        for (int ci = 0; ci < cu; ++ci)
            for (int cj = 0; cj < cv; ++cj) cn[static_cast<size_t>(ci) * static_cast<size_t>(cv) + static_cast<size_t>(cj)] = CellNormal(g, ci, cj);
        auto Cn = [&](int ci, int cj) {
            if (g.wrapU) ci = (ci % cu + cu) % cu;
            if (g.wrapV) cj = (cj % cv + cv) % cv;
            return cn[static_cast<size_t>(ci) * static_cast<size_t>(cv) + static_cast<size_t>(cj)];
        };
        // Arc lengths for uv (metres): along u at each j, along v at each i.
        std::vector<float> U(g.p.size(), 0.0f), Vv(g.p.size(), 0.0f);
        for (int j = 0; j < g.nv; ++j)
            for (int i = 1; i < g.nu; ++i)
                U[static_cast<size_t>(i) * g.nv + j] = U[static_cast<size_t>(i - 1) * g.nv + j] + Length(g.At(i, j) - g.At(i - 1, j));
        for (int i = 0; i < g.nu; ++i)
            for (int j = 1; j < g.nv; ++j)
                Vv[static_cast<size_t>(i) * g.nv + j] = Vv[static_cast<size_t>(i) * g.nv + j - 1] + Length(g.At(i, j) - g.At(i, j - 1));
        struct Slot { V3 n; int mat; int wrapKey; uint32_t idx; };
        std::vector<std::vector<Slot>> cache(g.p.size());

        // Vertex for corner (li, lj) of cell (ci, cj). li/lj may equal nu/nv on the wrap seam.
        auto Vertex = [&](int ci, int cj, int li, int lj, int m) -> uint32_t {
            const int pi = li % g.nu, pj = lj % g.nv;
            const int wrapKey = (li == g.nu ? 1 : 0) | (lj == g.nv ? 2 : 0);
            V3 n{};
            for (int di = -1; di <= 0; ++di)
                for (int dj = -1; dj <= 0; ++dj)
                {
                    const int ni = li + di, nj = lj + dj;   // neighbour cell around the corner
                    if (g.MatAt(ni, nj) != m) continue;
                    if (ni != ci && g.creaseU[static_cast<size_t>(pi)]) continue;
                    if (nj != cj && g.creaseV[static_cast<size_t>(pj)]) continue;
                    if (!g.wrapU && (ni < 0 || ni >= cu)) continue;
                    if (!g.wrapV && (nj < 0 || nj >= cv)) continue;
                    n += Cn(ni, nj);
                }
            if (Dot(n, n) < 1e-24f) n = Cn(ci, cj);
            n = Normalize(n);
            const size_t key = static_cast<size_t>(pi) * g.nv + pj;
            for (const Slot& s : cache[key])
                if (s.mat == m && s.wrapKey == wrapKey && Dot(s.n, n) > 0.9999f) return s.idx;
            // Tangent along u (central difference), bitangent across.
            const int ia = std::max(0, pi - 1), ib = std::min(g.nu - 1, pi + 1);
            V3 t = g.At(ib, pj) - g.At(ia, pj);
            if (Dot(t, t) < 1e-14f)
            {
                const int ja = std::max(0, pj - 1), jb = std::min(g.nv - 1, pj + 1);
                t = g.At(pi, jb) - g.At(pi, ja);
            }
            t = t - n * Dot(t, n);
            t = Dot(t, t) > 1e-14f ? Normalize(t) : AnyPerp(n);
            V3 bt = Cross(n, t);
            float u = U[key], v = Vv[key];
            if (wrapKey & 1) u = U[static_cast<size_t>(g.nu - 1) * g.nv + pj] + Length(g.At(g.nu - 1, pj) - g.At(0, pj));
            if (wrapKey & 2) v = Vv[static_cast<size_t>(pi) * g.nv + g.nv - 1] + Length(g.At(pi, g.nv - 1) - g.At(pi, 0));
            const uint32_t idx = b.EmitUV(F.P(g.At(pi, pj)), F.D(n), F.D(t), F.D(bt), u, v);
            cache[key].push_back({n, m, wrapKey, idx});
            return idx;
        };

        int lastMat = -2;
        for (int ci = 0; ci < cu; ++ci)
            for (int cj = 0; cj < cv; ++cj)
            {
                const int m = g.mat[static_cast<size_t>(ci) * static_cast<size_t>(cv) + static_cast<size_t>(cj)];
                if (m < 0) continue;
                const V3 n = Cn(ci, cj);
                if (Dot(n, n) < 1e-20f) continue;
                if (m != lastMat)
                {
                    SetMat(static_cast<uint32_t>(m));
                    lastMat = m;
                }
                const int i1 = ci + 1, j1 = cj + 1;
                const V3 P00 = g.At(ci, cj), P10 = g.At(i1 % g.nu, cj), P11 = g.At(i1 % g.nu, j1 % g.nv), P01 = g.At(ci, j1 % g.nv);
                const V3 wn = F.D(n);
                auto Tri = [&](V3 a, V3 bb, V3 c, int la_i, int la_j, int lb_i, int lb_j, int lc_i, int lc_j) {
                    if (Length(Cross(bb - a, c - a)) < 2e-9f) return;
                    const uint32_t ia = Vertex(ci, cj, la_i, la_j, m), ib = Vertex(ci, cj, lb_i, lb_j, m), ic = Vertex(ci, cj, lc_i, lc_j, m);
                    SafeTri(ia, ib, ic, F.P(a), F.P(bb), F.P(c), wn);
                };
                // Split along the shorter diagonal.
                if (Length(P11 - P00) <= Length(P10 - P01))
                {
                    Tri(P00, P10, P11, ci, cj, i1, cj, i1, j1);
                    Tri(P00, P11, P01, ci, cj, i1, j1, ci, j1);
                }
                else
                {
                    Tri(P00, P10, P01, ci, cj, i1, cj, ci, j1);
                    Tri(P10, P11, P01, i1, cj, i1, j1, ci, j1);
                }
            }
    }

    // Flat polygon fan (convex-ish, frame points), normal n (frame).
    void Fan(const std::vector<V3>& poly, V3 n, uint32_t m)
    {
        SetMat(m);
        V3 c{};
        for (const V3& q : poly) c += q;
        c = c * (1.0f / static_cast<float>(poly.size()));
        const V3 wn = Normalize(F.D(n));
        const V3 T = AnyPerp(wn), B = Cross(wn, T);
        // vertices are emitted only for corners of non-degenerate triangles (no unused vertices)
        uint32_t ic = UINT32_MAX;
        std::vector<uint32_t> ids(poly.size(), UINT32_MAX);
        for (size_t k = 0; k < poly.size(); ++k)
        {
            const size_t k1 = (k + 1) % poly.size();
            if (Length(Cross(poly[k] - c, poly[k1] - c)) < 2e-9f) continue;
            if (ic == UINT32_MAX) ic = b.Emit(F.P(c), wn, T, B);
            if (ids[k] == UINT32_MAX) ids[k] = b.Emit(F.P(poly[k]), wn, T, B);
            if (ids[k1] == UINT32_MAX) ids[k1] = b.Emit(F.P(poly[k1]), wn, T, B);
            SafeTri(ic, ids[k], ids[k1], F.P(c), F.P(poly[k]), F.P(poly[k1]), wn);
        }
    }

    // Surface of revolution about the local axis `ax` through c: profile (r, w) points, w along ax, r along the
    // radial direction; seg segments around. deform(p, angle, k) may move points (tyre flattening).
    template <class Deform>
    void Revolve(V3 c, V3 axis, V3 up, const std::vector<std::pair<float, float>>& prof, int seg, const std::vector<int>& mats,
                 const std::vector<uint8_t>& creases, bool flip, Deform deform)
    {
        Grid g;
        g.Init(seg, static_cast<int>(prof.size()), true, false);
        g.flip = flip;
        const V3 a = Normalize(axis);
        const V3 u0 = Normalize(up - a * Dot(up, a));
        const V3 u1 = Cross(a, u0);
        for (int i = 0; i < seg; ++i)
        {
            const float ang = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            const V3 rad = u0 * std::cos(ang) + u1 * std::sin(ang);
            for (int j = 0; j < g.nv; ++j)
                g.At(i, j) = deform(c + rad * prof[static_cast<size_t>(j)].first + a * prof[static_cast<size_t>(j)].second, ang, j);
        }
        for (int j = 0; j < g.nv && j < static_cast<int>(creases.size()); ++j) g.creaseV[static_cast<size_t>(j)] = creases[static_cast<size_t>(j)];
        for (int ci = 0; ci < g.CellsU(); ++ci)
            for (int cj = 0; cj < g.CellsV(); ++cj) g.Mat(ci, cj) = mats[std::min(static_cast<size_t>(cj), mats.size() - 1)];
        Emit(g);
    }
    void Revolve(V3 c, V3 axis, V3 up, const std::vector<std::pair<float, float>>& prof, int seg, uint32_t m, bool flip = false)
    {
        Revolve(c, axis, up, prof, seg, {static_cast<int>(m)}, {}, flip, [](V3 q, float, int) { return q; });
    }

    // Rounded box (superellipsoid) centred at c with axes (unit, frame) and half extents; e = squareness (0.1 boxy).
    void Blob(V3 c, V3 a0, V3 a1, V3 a2, V3 half, float e, uint32_t m, int nu = 12, int nv = 8)
    {
        Grid g;
        g.Init(nu, nv + 1, true, false);
        auto sp = [&](float v, float ex) { return (v < 0 ? -1.0f : 1.0f) * std::pow(std::fabs(v), ex); };
        for (int i = 0; i < nu; ++i)
        {
            const float lon = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(nu) + kPi / static_cast<float>(nu);
            for (int j = 0; j <= nv; ++j)
            {
                const float lat = -0.5f * kPi + kPi * static_cast<float>(j) / static_cast<float>(nv);
                const float cl = (j == 0 || j == nv) ? 0.0f : sp(std::cos(lat), e), sl = sp(std::sin(lat), e);   // exact poles
                const float x = cl * sp(std::cos(lon), e), z = cl * sp(std::sin(lon), e);
                g.At(i, j) = c + a0 * (x * half.x) + a1 * (sl * half.y) + a2 * (z * half.z);
            }
        }
        // Orientation: lon runs a0 -> a2, lat runs -a1 -> +a1; cross(d lon, d lat) points inward for a right-handed
        // (a0, a1, a2), so flip.
        g.flip = Dot(Cross(a0, a1), a2) > 0;
        for (int ci = 0; ci < g.CellsU(); ++ci)
            for (int cj = 0; cj < g.CellsV(); ++cj) g.Mat(ci, cj) = static_cast<int>(m);
        Emit(g);
    }

    // Closed tube along a polyline (frame points), square-ish profile of half sizes (hw across, hh up), facets.
    void Sweep(const std::vector<V3>& path, V3 upHint, const std::vector<std::pair<float, float>>& prof, uint32_t m, bool caps)
    {
        Grid g;
        const int n = static_cast<int>(path.size());
        g.Init(n, static_cast<int>(prof.size()), false, true);
        const bool loop = n > 3 && Length(path.front() - path.back()) < 1e-6f;
        for (int i = 0; i < n; ++i)
        {
            int ia = std::max(0, i - 1), ib = std::min(n - 1, i + 1);
            if (loop && (i == 0 || i == n - 1)) { ia = n - 2; ib = 1; }
            V3 t = path[static_cast<size_t>(ib)] - path[static_cast<size_t>(ia)];
            t = Normalize(t);
            V3 side = Normalize(Cross(upHint, t));   // left of travel
            V3 up = Cross(t, side);
            for (int j = 0; j < g.nv; ++j)
                g.At(i, j) = path[static_cast<size_t>(i)] + side * prof[static_cast<size_t>(j)].first + up * prof[static_cast<size_t>(j)].second;
        }
        // Profile is given counter-clockwise seen looking along +t (side = x, up = y): cross(t, d prof) points out.
        g.flip = false;
        {
            // Check with the first cell and flip if it points inward.
            V3 cen{};
            for (int j = 0; j < g.nv; ++j) cen += g.At(0, j);
            cen = cen * (1.0f / static_cast<float>(g.nv));
            V3 nn = CellNormal(g, 0, 0);
            V3 mid = (g.At(0, 0) + g.At(1, 0) + g.At(1, 1) + g.At(0, 1)) * 0.25f;
            V3 cen1{};
            for (int j = 0; j < g.nv; ++j) cen1 += g.At(1, j);
            cen1 = cen1 * (1.0f / static_cast<float>(g.nv));
            if (Dot(nn, mid - (cen + cen1) * 0.5f) < 0) g.flip = true;
        }
        for (int j = 0; j < g.nv; ++j) g.creaseV[static_cast<size_t>(j)] = 0;
        for (int ci = 0; ci < g.CellsU(); ++ci)
            for (int cj = 0; cj < g.CellsV(); ++cj) g.Mat(ci, cj) = static_cast<int>(m);
        Emit(g);
        if (caps)
        {
            std::vector<V3> a, z;
            for (int j = 0; j < g.nv; ++j)
            {
                a.push_back(g.At(0, j));
                z.push_back(g.At(n - 1, j));
            }
            Fan(a, Normalize(path[0] - path[1]), m);
            Fan(z, Normalize(path[static_cast<size_t>(n - 1)] - path[static_cast<size_t>(n - 2)]), m);
        }
    }

    // Round rod between two frame points (closed).
    void Rod(V3 a, V3 bb, float r, uint32_t m, int sides = 6)
    {
        std::vector<std::pair<float, float>> prof;
        for (int k = 0; k < sides; ++k)
        {
            const float t = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(sides);
            prof.push_back({r * std::cos(t), r * std::sin(t)});
        }
        V3 d = Normalize(bb - a);
        V3 up = std::fabs(d.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0};
        Sweep({a, bb}, up, prof, m, true);
    }

    // Oriented box in frame coordinates.
    void Box(V3 c, V3 a0, V3 a1, V3 a2, V3 half, uint32_t m)
    {
        SetMat(m);
        b.OBox(F.P(c), F.D(a0), F.D(a1), F.D(a2), half);
    }
};

// ------------------------------------------------------------------ body profile functions
float WMax(const Shape& s, float x)
{
    float w = 0.5f * s.W;
    const float eF = s.bodyF - x, eR = x - s.bodyR;
    if (eF < s.cornerF) w -= s.cornerF - std::sqrt(std::max(0.0f, s.cornerF * s.cornerF - (s.cornerF - eF) * (s.cornerF - eF)));
    if (eR < s.cornerR) w -= s.cornerR - std::sqrt(std::max(0.0f, s.cornerR * s.cornerR - (s.cornerR - eR) * (s.cornerR - eR)));
    return w;
}
float WheelY(const Shape& s) { return s.R - 0.015f; }   // nominal static deflection 15 mm
float ArchR(const Shape& s) { return s.R + s.archGap; }
float ArchCY(const Shape& s) { return WheelY(s) + 0.012f; }
float YUnder(const Shape& s, float x)
{
    const float xf = 0.5f * s.WB + ArchR(s), xr = -0.5f * s.WB - ArchR(s);
    if (x > xf) return LerpF(s.underY + 0.04f, s.apronF, Sat((x - xf) / std::max(0.05f, s.bodyF - xf)));
    if (x < xr) return LerpF(s.underY + 0.05f, s.apronR, Sat((xr - x) / std::max(0.05f, xr - s.bodyR)));
    // between the arches: the sill, rising a little toward the arches' outer sides
    const float xa = 0.5f * s.WB - ArchR(s), xb = -0.5f * s.WB + ArchR(s);
    if (x > xa) return s.underY + 0.04f * Sat((x - xa) / 0.02f);
    if (x < xb) return s.underY + 0.05f * Sat((xb - x) / 0.02f);
    return s.underY;
}
// Arch height at x; inside = within an arch's span (the lip). side: true = the arch reaches this x.
float YArch(const Shape& s, float x, float yU, bool inside)
{
    if (!inside) return yU;
    const float Ra = ArchR(s), yc = ArchCY(s);
    float best = yU;
    for (float xa : {0.5f * s.WB, -0.5f * s.WB})
    {
        const float d = x - xa;
        if (std::fabs(d) <= Ra) best = std::max(best, yc + std::sqrt(std::max(0.0f, Ra * Ra - d * d)));
    }
    return best;
}
// The rear seat pan: the tub floor steps up over the rear wheelhouses (from just ahead of the arch), as the
// rear seat of a real saloon sits on the wheelhouse tops.
float PanX(const Shape& s) { return -0.5f * s.WB + s.R + s.archGap + 0.03f; }
float PanY(const Shape& s) { return WheelY(s) + 0.012f + s.R + s.archGap + 0.02f; }
bool InArch(const Shape& s, float x)
{
    const float Ra = ArchR(s);
    return std::fabs(x - 0.5f * s.WB) < Ra || std::fabs(x + 0.5f * s.WB) < Ra;
}
// Top-edge height along the body.
float YTop(const Shape& s, float x)
{
    if (x >= s.xCowl + 0.06f) return LerpF(s.beltY, s.bonnetFrontY, Smooth(0.0f, 1.0f, (x - (s.xCowl + 0.06f)) / (s.bodyF - s.xCowl - 0.06f)) * 0.85f +
                                           0.15f * Sat((x - (s.xCowl + 0.06f)) / (s.bodyF - s.xCowl - 0.06f)));
    // The boot lid: flat at the belt for its first few centimetres (its front gap sits there), then falling gently
    // to the deck height and rounding over to the tail panel.
    const float xFlat = s.xBootF - 0.03f, xTail = s.bodyR + 0.30f;
    if (x >= xFlat) return s.beltY;
    if (x >= xTail) return LerpF(s.deckY, s.beltY, Smooth(0.0f, 1.0f, (x - xTail) / (xFlat - xTail)) * 0.5f + 0.5f * (x - xTail) / (xFlat - xTail));
    return LerpF(s.tailTopY, s.deckY, std::sqrt(Sat((x - s.bodyR) / (xTail - s.bodyR))));
}
float ZSide(const Shape& s, float wmax, float y)
{
    if (y < s.shoulderY)
    {
        const float t = Sat((s.shoulderY - y) / (s.shoulderY - s.underY));
        return wmax - s.tumbleIn * t * t;
    }
    const float t = Sat((y - s.shoulderY) / (s.beltY - s.shoulderY));
    return wmax - s.beltIn * std::pow(t, 1.5f);
}

// ------------------------------------------------------------------ body ring (half section, z >= 0)
struct RP
{
    float z = 0, y = 0;
    float depth = 0;        // current inset (groove floor)
    float nz = 0, ny = 0;   // inward normal in the section plane
};
// Indices of the half ring (fixed topology).
enum : int
{
    R_B0 = 0, R_B1, R_B2, R_B3, R_B4,        // underside centre, wheelhouse wall bottom/top, lip return, lip
    R_S0,                                    // sill bottom rounding
    R_DS,                                    // door-bottom slot (4 points)
    R_S1 = R_DS + 4, R_S2, R_SH, R_S3, R_S4, R_S5, R_T0, R_T1, // side up to the top edge rounding; R_SH shoulder crease
    R_TE,                                    // top outer edge
    R_FS,                                    // fender seam slot (4)
    R_T3 = R_FS + 4, R_T4, R_T5, R_T6,       // ledge inner / tub wall bottom / floor / centre
    R_COUNT
};

struct Station
{
    float x = 0;
    int insetA = -1, insetB = -1;   // transverse groove: half-ring range inset to the groove depth
    bool tub = false;
    bool pan = false;               // tub floor raised over the rear wheelhouses (the rear seat pan)
    bool crease = false;
    bool archIn = true;             // false: the outer face of an arch end (vertical wall start)
    int panelCut = -1;
};

struct BodyBuild
{
    Grid g;
    std::vector<Station> st;
    int half = 0;   // points per half ring
};

void HalfRing(const Shape& s, const Station& stn, float grooveW, float grooveD, std::array<RP, R_COUNT>& h)
{
    const float x = stn.x;
    const float wmax = WMax(s, x);
    const float yU = YUnder(s, x);
    const bool inArch = InArch(s, x) && stn.archIn;
    const float yA = YArch(s, x, yU, inArch);
    const float yT = YTop(s, x) + (s.finRise > 0 ? s.finRise * Sat((s.bodyR + 0.55f - x) / 0.55f) : 0.0f);
    const bool front = x > 0;
    const float zWh = 0.5f * (front ? s.tF : s.tR) - 0.5f * s.tw - 0.035f;
    const float eps = 0.0004f;
    auto Zs = [&](float y) { return ZSide(s, wmax, y); };
    h[R_B0] = {0, yU};
    h[R_B1] = {std::min(zWh, Zs(yU) - 0.03f), yU};
    h[R_B2] = {h[R_B1].z, yA};
    h[R_B3] = {Zs(yA) - 0.014f, yA};
    h[R_B4] = {Zs(yA), yA};
    // Side levels above the arch / sill, collapsed onto the lip where the arch is higher.
    const float yTopSide = yT - 0.022f;
    const float lv[] = {yU + 0.018f, s.sillTop, 0.5f * (s.sillTop + s.shoulderY), s.shoulderY - 0.035f, s.shoulderY,
                        s.shoulderY + 0.04f, 0.5f * (s.shoulderY + s.beltY), yTopSide - 0.012f, yTopSide};
    float ys[9];
    float lo = yA;
    for (int k = 0; k < 9; ++k)
    {
        lo = std::max(lo + eps, lv[k]);
        ys[k] = std::min(lo, yTopSide - static_cast<float>(8 - k) * eps);
        lo = ys[k];
    }
    h[R_S0] = {Zs(ys[0]), ys[0]};
    for (int q = 0; q < 4; ++q) h[R_DS + q] = {Zs(ys[1]), ys[1]};
    h[R_S1] = {Zs(ys[2]), ys[2]};
    h[R_S2] = {Zs(ys[3]), ys[3]};
    h[R_SH] = {Zs(ys[4]), ys[4]};
    h[R_S3] = {Zs(ys[5]), ys[5]};
    h[R_S4] = {Zs(ys[6]), ys[6]};
    h[R_S5] = {Zs(ys[7]), ys[7]};
    h[R_T0] = {Zs(ys[8]), ys[8]};
    const float zEdge = Zs(yT) - 0.004f;
    h[R_T1] = {zEdge - 0.0045f, yT - 0.0065f};
    h[R_TE] = {zEdge - 0.016f, yT};
    const float zTop = h[R_TE].z;
    auto TopY = [&](float z) { return yT + s.crown * (1.0f - (z / zTop) * (z / zTop)); };
    h[R_TE].y = TopY(h[R_TE].z);
    const float zSeam = zTop - s.seamIn;
    for (int q = 0; q < 4; ++q) h[R_FS + q] = {zSeam, TopY(zSeam)};
    const float zIn = std::min(s.zIn, zSeam - 0.02f);
    h[R_T3] = {zIn, TopY(zIn)};
    if (stn.tub)
    {
        const float yF = stn.pan ? PanY(s) : s.yFloor;
        h[R_T4] = {zIn, yF};
        h[R_T5] = {zIn * 0.5f, yF + (stn.pan ? 0.0f : 0.01f)};
        h[R_T6] = {0, yF + (stn.pan ? 0.0f : 0.03f)};   // the transmission tunnel's crown
    }
    else
    {
        h[R_T4] = {zIn - 0.0005f, TopY(zIn - 0.0005f)};
        h[R_T5] = {zIn * 0.5f, TopY(zIn * 0.5f)};
        h[R_T6] = {0, TopY(0)};
    }
    // Inward normals (counter-clockwise ring in (z, y): the left normal of the tangent).
    for (int k = 0; k < R_COUNT; ++k)
    {
        int a = k, c = k;
        while (a > 0 && std::fabs(h[a].z - h[k].z) + std::fabs(h[a].y - h[k].y) < 1e-4f) --a;
        while (c < R_COUNT - 1 && std::fabs(h[c].z - h[k].z) + std::fabs(h[c].y - h[k].y) < 1e-4f) ++c;
        float tz = h[c].z - h[a].z, ty = h[c].y - h[a].y;
        const float l = std::sqrt(tz * tz + ty * ty);
        if (l < 1e-6f) { tz = 0; ty = 1; } else { tz /= l; ty /= l; }
        h[k].nz = -ty;
        h[k].ny = tz;
    }
    // Longitudinal slots: door bottom and fender seam.
    auto OpenSlot = [&](int k0, float w, float d) {
        const RP base = h[k0];
        const float tz = base.ny, ty = -base.nz;   // tangent (ring direction)
        h[k0 + 0] = base; h[k0 + 0].z -= tz * w * 0.5f; h[k0 + 0].y -= ty * w * 0.5f;
        h[k0 + 3] = base; h[k0 + 3].z += tz * w * 0.5f; h[k0 + 3].y += ty * w * 0.5f;
        h[k0 + 1] = h[k0 + 0]; h[k0 + 1].z += base.nz * d; h[k0 + 1].y += base.ny * d; h[k0 + 1].depth = d;
        h[k0 + 2] = h[k0 + 3]; h[k0 + 2].z += base.nz * d; h[k0 + 2].y += base.ny * d; h[k0 + 2].depth = d;
    };
    const bool doorSpan = x < s.xDoorF && x > s.xDoorR && ys[1] < s.sillTop + 0.004f && ys[1] - yA > 0.01f;
    if (doorSpan) OpenSlot(R_DS, grooveW, grooveD);
    const bool bonnetSpan = x > s.xBonnetR && x < s.xBonF;
    const bool bootSpan = x < s.xBootF && x > s.xBootR;
    if (bonnetSpan || bootSpan) OpenSlot(R_FS, grooveW, grooveD);
    // Transverse groove: inset the range to the groove depth.
    if (stn.insetA >= 0)
        for (int k = stn.insetA; k <= stn.insetB; ++k)
        {
            const float add = grooveD - h[k].depth;
            if (add <= 0) continue;
            h[k].z += h[k].nz * add;
            h[k].y += h[k].ny * add;
            h[k].depth = grooveD;
        }
}

// ------------------------------------------------------------------ rust exposure and panel id (body frame)
float RustExposure(const Shape& s, V3 p, V3 n)
{
    float e = 0.0f;
    const float side = std::fabs(p.z) / (0.5f * s.W);
    // sills and the lowest band of the body
    e = std::max(e, 1.0f - Sat((p.y - s.underY) / (s.sillTop + 0.05f - s.underY)));
    // wheel-arch lips (outer skin)
    for (float xa : {0.5f * s.WB, -0.5f * s.WB})
    {
        const float dx = p.x - xa, dy = p.y - ArchCY(s);
        const float d = std::sqrt(dx * dx + dy * dy) - ArchR(s);
        if (d > -0.005f && side > 0.85f) e = std::max(e, 1.0f - Sat(d / 0.09f));
    }
    // door bottoms
    if (p.x < s.xDoorF && p.x > s.xDoorR && side > 0.85f) e = std::max(e, 0.85f * (1.0f - Sat((p.y - s.sillTop) / 0.07f)));
    // front apron and rear valance
    if (p.x > s.bodyF - 0.25f || p.x < s.bodyR + 0.25f) e = std::max(e, 0.8f * (1.0f - Sat((p.y - s.apronF) / 0.08f)));
    // windscreen and rear screen corners, boot lid trailing edge, bonnet front edge
    const float dw = std::sqrt((p.x - s.xCowl) * (p.x - s.xCowl) + (p.y - s.beltY) * (p.y - s.beltY));
    e = std::max(e, 0.55f * (1.0f - Sat(dw / 0.12f)) * Sat((side - 0.5f) / 0.3f));
    if (p.x < s.xBootR + 0.04f && n.y > 0.3f) e = std::max(e, 0.5f);
    return Sat(e);
}
int PanelAt(const Shape& s, V3 p, V3 n)
{
    const float side = std::fabs(p.z) / (0.5f * s.W);
    if (p.y > s.beltY + 0.25f) return PANEL_ROOF;
    if (n.y > 0.5f && p.y > s.beltY - 0.15f && side < 0.92f)
    {
        if (p.x > s.xBonnetR && p.x < s.xBonF) return PANEL_BONNET;
        if (p.x < s.xBootF && p.x > s.xBootR) return PANEL_BOOT;
    }
    if (side > 0.8f && p.y > s.sillTop - 0.003f && p.y < s.beltY + 0.06f)
    {
        const bool left = p.z > 0;
        if (p.x < s.xDoorF && p.x > s.xDoorB1) return left ? PANEL_DOOR_FL : PANEL_DOOR_FR;
        if (p.x < s.xDoorB2 && p.x > s.xDoorR && !(InArch(s, p.x) && p.y < YArch(s, p.x, 0, true) + 0.01f))
            return left ? PANEL_DOOR_RL : PANEL_DOOR_RR;
    }
    return PANEL_BODY;
}

// Road spray (0..1) on the body: where slush thrown by the car's own tyres and by passing traffic dries into the
// grey salt-and-sand crust of a Soviet winter (sand-salt mix on city streets). A tyre rolling forward sheds slush off
// the top-rear of its tread, so the plume starts inside the wheelhouse and runs back along the lower body behind each
// wheel, thinning with height and distance; the sills carry a band along the whole length; the low-pressure wake
// behind the car dusts the rear valance. The shader (street_mat.hlsli ShadeCarPaint) turns it into the crust.
float RoadSpray(const Shape& s, V3 p, V3 n)
{
    const float side = std::fabs(p.z) / (0.5f * s.W);
    const float outer = std::max(Sat((side - 0.62f) / 0.3f), Sat(-n.y * 2.0f - 0.4f));   // sides and undersides
    float e = 0.0f;
    for (float xa : {0.5f * s.WB, -0.5f * s.WB})
    {
        const float behind = xa - p.x;                     // > 0: behind the wheel centre
        const float along = behind > -0.6f * ArchR(s) ? std::exp(-std::max(behind - ArchR(s), 0.0f) / 0.85f) : 0.0f;
        const float lift = 1.0f - Smooth(0.18f, 0.66f, p.y);
        e = std::max(e, along * lift * outer);
        // inside the wheelhouse: everything the tread can see
        const float dx = p.x - xa, dy = p.y - ArchCY(s);
        if (std::sqrt(dx * dx + dy * dy) < ArchR(s) + 0.02f && side > 0.55f && std::fabs(n.z) < 0.6f) e = std::max(e, 0.9f);
    }
    e = std::max(e, 0.65f * (1.0f - Smooth(0.10f, 0.42f, p.y)) * outer);           // sill band
    if (n.x < -0.4f) e = std::max(e, 0.75f * (1.0f - Smooth(0.22f, 0.80f, p.y))); // rear valance and lamps (wake)
    if (n.x > 0.4f) e = std::max(e, 0.40f * (1.0f - Smooth(0.15f, 0.45f, p.y)));  // front apron
    return Sat(e);
}

// ------------------------------------------------------------------ materials of the car
enum CarMat : int
{
    CM_PAINT = 0, CM_TRIM, CM_SEAT, CM_DARK, CM_RUBBER, CM_CHROME, CM_GLASS, CM_LENS_RED, CM_LENS_AMBER, CM_LENS_WHITE,
    CM_REFLECTOR, CM_RIM, CM_RUST, CM_PLATE, CM_PLATE_RIM, CM_HEADLINER, CM_SNOW, CM_CLOTH, CM_TYRE, CM_COUNT
};
uint32_t MatId(int cm)
{
    switch (cm)
    {
    case CM_PAINT: case CM_RIM: case CM_PLATE: case CM_PLATE_RIM: return MAT_PAINTED_METAL;
    case CM_CHROME: case CM_REFLECTOR: return MAT_METAL;
    case CM_GLASS: return MAT_GLASS;
    case CM_RUST: return MAT_RUST_METAL;
    case CM_SNOW: return MAT_SNOW;
    case CM_TYRE: return MAT_PLASTIC;
    case CM_CLOTH: return MAT_CLOTH;
    default: return MAT_PLASTIC;
    }
}

// Grid cells carry CarMat ids; the emitter maps them to MAT_* and per-vertex data.
struct Ctx
{
    MeshBuilder& b;
    const Shape& s;
    const CarParams& prm;
    Frame F;
    CarBuild& out;
    std::vector<std::array<float, 4>> colours;   // per CarMat: rgb, roughness
    float seedPlastic = 0.03f;                   // pattern slot 0 of the interior materials, distinct per car
    float spray = 1.0f;                          // how much this car has been driven through slush lately (0..1)
    int curCm = 0;
    uint32_t vPartStart = 0, iPartStart = 0;
    std::string partName;

    Ctx(MeshBuilder& bb, const Shape& ss, const CarParams& pp, CarBuild& oo) : b(bb), s(ss), prm(pp), out(oo) {}

    void BeginPart(const std::string& name)
    {
        partName = name;
        vPartStart = static_cast<uint32_t>(b.mesh().vertices.size());
        iPartStart = static_cast<uint32_t>(b.mesh().indices.size());
    }
    void EndPart(bool closed)
    {
        CarPart p;
        p.name = partName;
        p.firstVertex = vPartStart;
        p.vertexCount = static_cast<uint32_t>(b.mesh().vertices.size()) - vPartStart;
        p.firstIndex = iPartStart;
        p.indexCount = static_cast<uint32_t>(b.mesh().indices.size()) - iPartStart;
        p.material = p.vertexCount ? b.mesh().vertices[vPartStart].material : 0u;
        p.closed = closed;
        if (p.indexCount) out.parts.push_back(p);
    }
};

// Sets per-vertex data for the vertices [v0, v1) by their CarMat (stored temporarily in vertex.flags' high bits).
constexpr uint32_t kCmShift = 24u;
constexpr uint32_t kPending = 0x80000000u;   // vertex still needs FinishVertices
// panelSize.x = panel id + kSprayScale * road spray: the shader decodes id = floor(x), spray = frac(x) / kSprayScale.
constexpr float kSprayScale = 0.9f;
void FinishVertices(Ctx& c, uint32_t v0, uint32_t v1)
{
    auto& V = c.b.mesh().vertices;
    for (uint32_t i = v0; i < v1; ++i)
    {
        Vertex& v = V[i];
        if ((v.flags & kPending) == 0u) continue;
        const int cm = static_cast<int>((v.flags >> kCmShift) & 0x7Fu);
        v.flags &= (1u << kCmShift) - 1u;
        v.flags |= VF_NO_SNOW | VF_VEHICLE;   // VF_VEHICLE: its glass is no building window (geomtest, layoutcheck)
        const V3 lp = c.F.Inv({v.pos.x, v.pos.y, v.pos.z});
        const V3 ln = c.F.InvD({v.normal.x, v.normal.y, v.normal.z});
        const auto& col = c.colours[static_cast<size_t>(cm)];
        v.windowRect = {col[0], col[1], col[2], col[3]};
        switch (cm)
        {
        case CM_GLASS:
            v.seed = c.prm.seed;
            if (c.prm.clearGlass)
                v.flags |= VF_REAL_INTERIOR;
            else
            {   // dark, glossy glazing (lamp lenses: pale, glossy, the reflector hidden)
                const bool lens = col[0] < 0.0f;
                v.material = lens ? MAT_PLASTIC : MAT_SEALANT;
                v.flags |= VF_ALBEDO_OVERRIDE;
                v.windowRect = lens ? float4{0.42f, 0.42f, 0.40f, 0.06f} : float4{0.012f, 0.013f, 0.015f, 0.04f};
                if (lens) v.seed = c.seedPlastic;
            }
            break;
        case CM_SNOW:
            v.extra.y = 4.0f;
            v.seed = c.prm.seed;
            v.windowRect = {0, 0, 0, 0};
            break;
        case CM_CLOTH:
            v.seed = c.prm.seed;
            v.windowRect = {0, 0, 0, 0};
            break;
        case CM_RUST:
            v.seed = c.prm.seed;
            v.windowRect = {0, 0, 0, 0};
            break;
        case CM_PAINT: {
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.seed = c.prm.seed;
            const int panel = PanelAt(c.s, lp, ln);
            if (panel == c.prm.replacedPanel)
            {   // resprayed later: a touch lighter and glossier than the rest of the faded paint
                v.windowRect.x *= 1.12f; v.windowRect.y *= 1.10f; v.windowRect.z *= 1.06f;
                v.windowRect.w = std::max(0.12f, v.windowRect.w - 0.12f);
            }
            v.panelPos = {RustExposure(c.s, lp, ln), c.prm.age};
            v.panelSize = {static_cast<float>(panel) + kSprayScale * c.spray * RoadSpray(c.s, lp, ln), 1.0f};
            break;
        }
        case CM_TYRE: {
            // Rubber under a film of dried slush: the tread carries most (it rolls through it), the sidewalls less,
            // the lowest band the most (slush and snow at the contact). Colour of the dried sand-salt crust.
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.seed = c.seedPlastic;
            const float tread = 1.0f - std::fabs(ln.z);
            const float dirt = Sat(c.spray * (0.18f + 0.45f * tread + 0.35f * (1.0f - Smooth(0.0f, 0.12f, lp.y))));
            const float3 slush{0.20f, 0.19f, 0.17f};
            v.windowRect = {LerpF(col[0], slush.x, dirt), LerpF(col[1], slush.y, dirt), LerpF(col[2], slush.z, dirt), LerpF(col[3], 0.92f, dirt)};
            break;
        }
        case CM_RIM: case CM_PLATE: case CM_PLATE_RIM:
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.seed = c.prm.seed;
            v.panelPos = {cm == CM_RIM ? 0.25f : 0.0f, c.prm.age};
            v.panelSize = {-1.0f + (cm == CM_RIM ? kSprayScale * c.spray * 0.8f : 0.0f), 1.0f};
            break;
        default:
            v.flags |= VF_ALBEDO_OVERRIDE;
            v.seed = c.seedPlastic;   // interior materials: pattern slot 0
            break;
        }
    }
}

// Emits a grid whose cells hold CarMat ids (the grid's mat array), mapping them to MAT_* ids.
void EmitCm(Ctx& c, Grid g)
{
    // Encode CarMat into the material id passed to the emitter: MAT id * 64 + CarMat, decoded in onMaterial.
    for (int& m : g.mat)
        if (m >= 0) m = static_cast<int>(MatId(m)) * 64 + m;
    Emitter e{c.b, c.F, {}};
    e.onMaterial = [&c](uint32_t m) {
        c.curCm = static_cast<int>(m % 64u);
        c.b.material = m / 64u;
        c.b.flags = kPending | (static_cast<uint32_t>(c.curCm) << kCmShift);
    };
    e.Emit(g);
}
// The same for the helper shapes: one CarMat for the call.
struct CmScope
{
    Ctx& c;
    Emitter e;
    CmScope(Ctx& cc, int cm) : c(cc), e{cc.b, cc.F, {}}
    {
        c.curCm = cm;
        const uint32_t mat = MatId(cm);
        e.onMaterial = [this, mat, cm](uint32_t) {
            c.b.material = mat;
            c.b.flags = kPending | (static_cast<uint32_t>(cm) << kCmShift);
        };
    }
};

// ------------------------------------------------------------------ body shell
void BuildBodyShell(Ctx& c)
{
    const Shape& s = c.s;
    const float gw = 0.004f, gd = 0.012f;   // panel gap width and depth
    std::vector<Station> st;
    auto add = [&](float x, bool crease = false) {
        Station t;
        t.x = x;
        t.crease = crease;
        st.push_back(t);
    };
    add(s.bodyR, true);
    add(s.bodyR + 0.012f);
    add(s.bodyR + 0.035f);
    add(s.bodyF - 0.035f);
    add(s.bodyF - 0.012f);
    add(s.bodyF, true);
    const float stepX = (s.bodyF - s.bodyR) / 28.0f;   // ~0.14-0.16 m: the body's long curves are gentle
    for (float x = s.bodyR + 0.08f; x < s.bodyF - 0.06f; x += stepX) add(x);
    for (float xa : {0.5f * s.WB, -0.5f * s.WB})
        for (int k = 1; k < 12; ++k) add(xa + ArchR(s) * std::cos(kPi * static_cast<float>(k) / 12.0f));
    // Fin rise and boot / deck kinks.
    for (float x : {s.xCowl + 0.06f, s.xBootF - 0.03f, s.bodyR + 0.30f, s.bodyR + 0.55f}) add(x);
    std::sort(st.begin(), st.end(), [](const Station& a, const Station& b2) { return a.x < b2.x; });
    std::vector<Station> u;
    for (const Station& t : st)
        if (u.empty() || t.x - u.back().x > 0.006f) u.push_back(t);
        else if (t.crease) u.back() = t;
    st.swap(u);
    // Arch ends: a vertical wall from the sill to the arch centre height.
    for (float xa : {0.5f * s.WB, -0.5f * s.WB})
        for (float sg : {-1.0f, 1.0f})
        {
            // The pair stands 1 mm apart (outer face farther from the axle) so the step is a real face, not a crack.
            const float xe = xa + sg * ArchR(s) * 0.9999f;
            Station o, in;
            o.x = xe + sg * 0.0005f;
            in.x = xe - sg * 0.0005f;
            o.archIn = false;
            o.crease = in.crease = true;
            st.push_back(sg < 0 ? o : in);
            st.push_back(sg < 0 ? in : o);
        }
    std::stable_sort(st.begin(), st.end(), [](const Station& a, const Station& b2) { return a.x < b2.x; });
    // Tub (cabin opening): duplicated stations at both ends.
    for (Station& t : st)
    {
        t.tub = t.x > s.xTubR && t.x < s.xTubF;
        t.pan = t.x < PanX(s);
    }
    for (float xe : {s.xTubR, s.xTubF})
    {
        Station a, bq;
        a.x = bq.x = xe;
        a.crease = bq.crease = true;
        a.tub = xe == s.xTubF;   // the station nearer the cabin is tub
        bq.tub = !a.tub;
        a.pan = bq.pan = xe < PanX(s);
        st.push_back(a);
        st.push_back(bq);
    }
    {   // the pan's front face: two tub stations at the same x, raised floor behind, low floor in front
        Station a, bq;
        a.x = PanX(s) - 0.001f;   // 2 mm apart: the pan's front face is a real (near-vertical) face
        bq.x = PanX(s) + 0.001f;
        a.crease = bq.crease = true;
        a.tub = bq.tub = true;
        a.pan = true;
        bq.pan = false;
        st.erase(std::remove_if(st.begin(), st.end(), [&](const Station& t) { return std::fabs(t.x - a.x) < 0.006f && !t.crease; }), st.end());
        st.push_back(a);
        st.push_back(bq);
    }
    std::stable_sort(st.begin(), st.end(), [](const Station& a, const Station& b2) { return a.x < b2.x; });
    // Transverse grooves (panel gaps): 4 stations each.
    struct Cut { float x; int a, b; const char* name; };
    const Cut cuts[] = {
        {s.xBonnetR, R_FS + 2, R_T6, "bonnet_rear"}, {s.xBonF, R_FS + 2, R_T6, "bonnet_front"},
        {s.xBootF, R_FS + 2, R_T6, "boot_front"}, {s.xBootR, R_FS + 2, R_T6, "boot_rear"},
        {s.xDoorF, R_DS + 1, R_T3, "front_door_front"}, {s.xDoorB1, R_DS + 1, R_T3, "front_door_rear"},
        {s.xDoorB2, R_DS + 1, R_T3, "rear_door_front"}, {s.xDoorR, R_DS + 1, R_T3, "rear_door_rear"},
    };
    for (const Cut& k : cuts)
    {
        st.erase(std::remove_if(st.begin(), st.end(), [&](const Station& t) { return std::fabs(t.x - k.x) < 0.5f * gw + 0.003f && !t.crease; }), st.end());
        const bool tub = k.x > s.xTubR && k.x < s.xTubF;
        Station t;
        t.tub = tub;
        t.pan = k.x < PanX(s);
        t.crease = true;
        t.x = k.x - 0.5f * gw; st.push_back(t);
        t.insetA = k.a; t.insetB = k.b; st.push_back(t);
        t.x = k.x + 0.5f * gw; st.push_back(t);
        t.insetA = t.insetB = -1; st.push_back(t);
        c.out.gaps.push_back({k.name, gw, gd, k.x});
    }
    std::stable_sort(st.begin(), st.end(), [](const Station& a, const Station& b2) { return a.x < b2.x; });
    c.out.gaps.push_back({"door_bottoms", gw, gd, 0.0f});
    c.out.gaps.push_back({"bonnet_and_boot_sides", gw, gd, 0.0f});

    // Rings.
    const int H = R_COUNT;            // half points including both centre points
    const int N = 2 * H - 2;          // full ring
    Grid g;
    g.Init(static_cast<int>(st.size()), N, false, true);
    std::array<RP, R_COUNT> h;
    for (size_t i = 0; i < st.size(); ++i)
    {
        HalfRing(s, st[i], gw, gd, h);
        for (int k = 0; k < H; ++k) g.At(static_cast<int>(i), k) = {st[i].x, h[k].y, h[k].z};
        for (int k = H - 2; k >= 1; --k) g.At(static_cast<int>(i), H + (H - 2 - k)) = {st[i].x, h[k].y, -h[k].z};
        g.creaseU[i] = st[i].crease ? 1 : 0;
    }
    auto creaseHalf = [&](int k) {
        g.creaseV[static_cast<size_t>(k)] = 1;
        if (k > 0 && k < H - 1) g.creaseV[static_cast<size_t>(H + (H - 2 - k))] = 1;
    };
    for (int k : std::array<int, 15>{R_B1, R_B2, R_B3, R_B4, R_SH, R_T3, R_T4, R_DS, R_DS + 1, R_DS + 2, R_DS + 3, R_FS, R_FS + 1, R_FS + 2, R_FS + 3})
        creaseHalf(k);
    auto HalfIndex = [&](int j) { return j < H ? j : H - 2 - (j - H); };
    for (int ci = 0; ci < g.CellsU(); ++ci)
        for (int cj = 0; cj < g.CellsV(); ++cj)
        {
            const int k0 = HalfIndex(cj), k1 = HalfIndex((cj + 1) % N);
            const int lo = std::min(k0, k1);
            int m = CM_PAINT;
            const float xm = 0.5f * (st[static_cast<size_t>(ci)].x + st[static_cast<size_t>(ci) + 1].x);
            const bool cabin = xm > s.xDeck + 0.03f && xm < s.xCowl - 0.08f;
            if (lo >= R_T3 && cabin) m = CM_TRIM;
            if (lo >= R_T4 && (st[static_cast<size_t>(ci)].tub || st[static_cast<size_t>(ci) + 1].tub)) m = CM_TRIM;
            if (lo < R_B3) m = CM_DARK;            // underside and wheelhouses: undercoat
            g.Mat(ci, cj) = m;
        }
    // The tub's floor is darker (rubber mats).
    for (int ci = 0; ci < g.CellsU(); ++ci)
        for (int cj = 0; cj < g.CellsV(); ++cj)
        {
            const int k0 = HalfIndex(cj), k1 = HalfIndex((cj + 1) % N);
            if (std::min(k0, k1) >= R_T4 && st[static_cast<size_t>(ci)].tub && st[static_cast<size_t>(ci) + 1].tub) g.Mat(ci, cj) = CM_RUBBER;
        }
    c.BeginPart("body_shell");
    EmitCm(c, g);
    // End caps (front and rear faces).
    {
        CmScope sc(c, CM_PAINT);
        std::vector<V3> ring;
        for (int j = 0; j < N; ++j) ring.push_back(g.At(0, j));
        sc.e.Fan(ring, {-1, 0, 0}, MAT_PAINTED_METAL);
        ring.clear();
        for (int j = 0; j < N; ++j) ring.push_back(g.At(g.nu - 1, j));
        sc.e.Fan(ring, {1, 0, 0}, MAT_PAINTED_METAL);
    }
    c.EndPart(true);
}

// ------------------------------------------------------------------ glasshouse
enum Win : int { W_NONE = -1, W_WS = 0, W_FL, W_RL, W_RS, W_FR, W_RR, W_COUNT };
void BuildGlasshouse(Ctx& c, bool brokenWindow)
{
    const Shape& s = c.s;
    const float levels[] = {0.0f, 0.045f, 0.2f, 0.4f, 0.6f, 0.8f, 0.95f, 1.0f};
    const int NL = 8, jWin0 = 1, jWin1 = 6;   // window cells j in [1, 6)
    const int HP = 16;                        // right-half loop points
    const int NP = 2 * HP - 2;
    const float zt0 = ZSide(s, 0.5f * s.W, s.beltY) - 0.02f;   // deck edge
    auto Deck = [&](float z) { return s.beltY + s.crown * (1.0f - (z / zt0) * (z / zt0)); };
    auto Loop = [&](float v, float inset, std::array<V3, 2 * 16 - 2>& out, float& yRail) {
        const float bulge = 4.0f * v * (1.0f - v);
        const float xF = LerpF(s.xCowl, s.xRoofF, v) + 0.02f * bulge - inset;
        const float xR = LerpF(s.xDeck, s.xRoofR, v) - 0.015f * bulge + inset;
        const float b = LerpF(s.zGHb, s.railHalf, std::pow(v, 1.15f)) - inset;
        const float rc = std::max(0.03f, LerpF(s.rcB, s.rcT, v) - inset);
        const float be = b - rc;
        yRail = s.railY;
        std::array<V3, 16> r{};
        auto P = [&](float x, float z) { return V3{x, 0, z}; };
        r[0] = P(xF, 0);
        r[1] = P(xF - s.bowF * 0.25f, 0.5f * be);
        r[2] = P(xF - s.bowF, be);
        const V3 cf{xF - s.bowF - rc, 0, be};
        for (int k = 1; k <= 3; ++k)
        {
            const float a = 30.0f * static_cast<float>(k) * kDeg;
            r[2 + k] = cf + V3{rc * std::cos(a), 0, rc * std::sin(a)};
        }
        const float cxF = cf.x;
        const V3 cr{xR + s.bowR + rc, 0, be};
        const float cW = LerpF(s.cW0, s.cW1, v);
        r[6] = P(cxF - s.aSide, b);
        r[7] = P(std::min(s.xB + 0.5f * s.bW, cxF - s.aSide - 0.02f), b);
        r[8] = P(std::min(s.xB - 0.5f * s.bW, r[7].x - 0.02f), b);
        r[9] = P(std::min(cr.x + cW, r[8].x - 0.02f), b);
        for (int k = 0; k <= 3; ++k)
        {
            const float a = (90.0f + 30.0f * static_cast<float>(k)) * kDeg;
            r[10 + k] = cr + V3{rc * std::cos(a), 0, rc * std::sin(a)};
        }
        r[14] = P(xR + s.bowR * 0.25f, 0.5f * be);
        r[15] = P(xR, 0);
        for (int k = 0; k < 16; ++k) out[static_cast<size_t>(k)] = r[static_cast<size_t>(k)];
        for (int k = 14; k >= 1; --k) out[static_cast<size_t>(16 + (14 - k))] = V3{r[static_cast<size_t>(k)].x, 0, -r[static_cast<size_t>(k)].z};
    };
    // Segment classes, right half (k = segment from point k to k+1).
    auto SegWin = [&](int seg) -> int {
        // map left-half segments to the right-half index
        bool left = true;
        int k = seg;
        if (seg >= HP - 1)
        {
            left = false;
            k = (NP - 1) - seg;   // segment between mirrored points
        }
        int w = W_NONE;
        if (k <= 3) w = W_WS;
        else if (k == 6) w = left ? W_FL : W_FR;
        else if (k == 8) w = left ? W_RL : W_RR;
        else if (k >= 11) w = W_RS;
        return w;
    };
    Grid outer, inner;
    outer.Init(NL, NP, false, true);
    inner.Init(NL, NP, false, true);
    inner.flip = true;
    std::array<V3, 30> lp{};
    for (int j = 0; j < NL; ++j)
    {
        float yRail = 0;
        Loop(levels[j], 0.0f, lp, yRail);
        for (int k = 0; k < NP; ++k)
        {
            V3 q = lp[static_cast<size_t>(k)];
            q.y = LerpF(Deck(q.z), s.railY, levels[j]) - (j == 0 ? 0.002f : 0.0f);
            outer.At(j, k) = q;
        }
        Loop(levels[j], 0.035f, lp, yRail);
        for (int k = 0; k < NP; ++k)
        {
            V3 q = lp[static_cast<size_t>(k)];
            q.y = LerpF(Deck(q.z), s.railY - 0.035f, levels[j]) - (j == 0 ? 0.002f : 0.0f);
            inner.At(j, k) = q;
        }
    }
    auto CellWin = [&](int j, int k) { return (j >= jWin0 && j < jWin1) ? SegWin(k) : W_NONE; };
    for (int j = 0; j < NL - 1; ++j)
        for (int k = 0; k < NP; ++k)
        {
            const bool win = CellWin(j, k) != W_NONE;
            outer.Mat(j, k) = win ? -1 : CM_PAINT;
            inner.Mat(j, k) = win ? -1 : CM_HEADLINER;
        }
    // Creases at the A and C pillar edges and at the window band limits.
    for (int k : {6, 7, 8, 9, 3, 11})
    {
        outer.creaseV[static_cast<size_t>(k)] = 1;
        outer.creaseV[static_cast<size_t>(NP - k)] = 1;
    }
    outer.creaseU[static_cast<size_t>(jWin0)] = outer.creaseU[static_cast<size_t>(jWin1)] = 1;
    c.BeginPart("glasshouse");
    EmitCm(c, outer);
    EmitCm(c, inner);
    // Roof: outer cap and headliner, rings shrinking to the centre with the crown.
    {
        const int NS = 6;
        Grid ro, ri;
        ro.Init(NS, NP, false, true);
        ri.Init(NS, NP, false, true);
        ri.flip = true;
        V3 cen{}, cenI{};
        for (int k = 0; k < NP; ++k)
        {
            cen += outer.At(NL - 1, k);
            cenI += inner.At(NL - 1, k);
        }
        cen = cen * (1.0f / NP);
        cenI = cenI * (1.0f / NP);
        const float sc[NS] = {1.0f, 0.93f, 0.78f, 0.55f, 0.28f, 0.0f};
        for (int i = 0; i < NS; ++i)
            for (int k = 0; k < NP; ++k)
            {
                V3 q = cen + (outer.At(NL - 1, k) - cen) * sc[i];
                q.y = s.railY + s.roofCrown * (1.0f - sc[i] * sc[i]);
                ro.At(i, k) = q;
                V3 qi = cenI + (inner.At(NL - 1, k) - cenI) * sc[i];
                qi.y = s.railY - 0.035f + 0.6f * s.roofCrown * (1.0f - sc[i] * sc[i]);
                ri.At(i, k) = qi;
            }
        // The roof's grid runs from the rail inward; orientation: flip so normals point up.
        ro.flip = Dot(Cross(ro.At(1, 0) - ro.At(0, 0), ro.At(0, 1) - ro.At(0, 0)), V3{0, 1, 0}) < 0;
        ri.flip = !ro.flip;
        for (int i = 0; i < NS - 1; ++i)
            for (int k = 0; k < NP; ++k)
            {
                ro.Mat(i, k) = CM_PAINT;
                ri.Mat(i, k) = CM_HEADLINER;
            }
        EmitCm(c, ro);
        EmitCm(c, ri);
    }
    // Window reveals (outer edge to inner edge): rubber around the screens, chrome frames on the doors.
    {
        for (int j = jWin0; j < jWin1; ++j)
            for (int k = 0; k < NP; ++k)
            {
                const int w = CellWin(j, k);
                if (w == W_NONE) continue;
                const int cm = (w == W_WS || w == W_RS) ? CM_RUBBER : CM_CHROME;
                const V3 cellC = (outer.At(j, k) + outer.At(j + 1, k) + outer.At(j + 1, (k + 1) % NP) + outer.At(j, (k + 1) % NP)) * 0.25f;
                auto Edge = [&](int j0, int k0, int j1, int k1) {
                    const V3 a = outer.At(j0, k0), bq = outer.At(j1, k1), ai = inner.At(j0, k0), bi = inner.At(j1, k1);
                    const V3 hint = cellC - (a + bq) * 0.5f;
                    c.b.material = MatId(cm);
                    c.b.flags = kPending | (static_cast<uint32_t>(cm) << kCmShift);
                    c.b.Quad(c.F.P(a), c.F.P(bq), c.F.P(bi), c.F.P(ai), c.F.D(hint));
                };
                if (CellWin(j - 1, k) != w) Edge(j, k, j, (k + 1) % NP);
                if (CellWin(j + 1, k) != w) Edge(j + 1, k, j + 1, (k + 1) % NP);
                if (CellWin(j, (k + NP - 1) % NP) != w) Edge(j, k, j + 1, k);
                if (CellWin(j, (k + 1) % NP) != w) Edge(j, (k + 1) % NP, j + 1, (k + 1) % NP);
            }
    }
    c.EndPart(false);
    // Glass: one grid per window at 30 % of the frame depth; dust gathers toward each window's edges.
    c.BeginPart("glass");
    for (int w = 0; w < W_COUNT; ++w)
    {
        if (brokenWindow && w == W_RR) continue;
        Grid gl;
        gl.Init(NL, NP, false, true);
        for (int j = 0; j < NL; ++j)
            for (int k = 0; k < NP; ++k) gl.At(j, k) = Lerp(outer.At(j, k), inner.At(j, k), 0.3f);
        bool any = false;
        for (int j = 0; j < NL - 1; ++j)
            for (int k = 0; k < NP; ++k)
            {
                const bool in = CellWin(j, k) == w;
                gl.Mat(j, k) = in ? CM_GLASS : -1;
                any = any || in;
            }
        if (!any) continue;
        const uint32_t v0 = static_cast<uint32_t>(c.b.mesh().vertices.size());
        EmitCm(c, gl);
        // panelPos / windowRect: position in the window (metres along the loop, height), for the dust film.
        float k0 = 1e9f, k1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        auto& V = c.b.mesh().vertices;
        std::vector<V3> loc;
        for (uint32_t i = v0; i < V.size(); ++i)
        {
            const V3 l = c.F.Inv({V[i].pos.x, V[i].pos.y, V[i].pos.z});
            loc.push_back(l);
            const float along = (w == W_WS || w == W_RS) ? l.z : l.x;
            k0 = std::min(k0, along); k1 = std::max(k1, along);
            y0 = std::min(y0, l.y); y1 = std::max(y1, l.y);
        }
        for (uint32_t i = v0; i < V.size(); ++i)
        {
            const V3& l = loc[i - v0];
            const float along = (w == W_WS || w == W_RS) ? l.z : l.x;
            V[i].panelPos = {along - k0, l.y - y0};
            V[i].panelSize = {k1 - k0, y1 - y0};
        }
        c.colours[CM_GLASS] = {0, 0, k1 - k0, y1 - y0};   // windowRect = the window's extent (FinishVertices copies it)
        FinishVertices(c, v0, static_cast<uint32_t>(V.size()));
    }
    c.EndPart(false);

    // Trim on the glasshouse: drip rails, the vent-window bars and wipers.
    c.BeginPart("glasshouse_trim");
    {
        CmScope sc(c, CM_CHROME);
        for (float side : {1.0f, -1.0f})
        {
            std::vector<V3> rail;
            for (int k = 5; k <= 10; ++k)
            {
                V3 q = outer.At(NL - 1, k);
                q.z = side * (std::fabs(q.z) + 0.008f);
                q.y -= 0.004f;
                rail.push_back(q);
            }
            if (side < 0) std::reverse(rail.begin(), rail.end());
            std::vector<std::pair<float, float>> prof = {{-0.005f, -0.004f}, {0.005f, -0.004f}, {0.005f, 0.004f}, {-0.005f, 0.004f}};
            sc.e.Sweep(rail, {0, 1, 0}, prof, MAT_METAL, true);
            // vent-window divider, vertical, inside the front door window
            const V3 bot = Lerp(outer.At(jWin0, side > 0 ? 6 : NP - 6), outer.At(jWin0, side > 0 ? 7 : NP - 7), 0.0f);
            const float xv = bot.x - s.vent;
            auto onWin = [&](int j) {
                const V3 a = outer.At(j, side > 0 ? 6 : NP - 6), bq = outer.At(j, side > 0 ? 7 : NP - 7);
                const float t = Sat((xv - a.x) / (bq.x - a.x));
                V3 q = Lerp(Lerp(a, bq, t), Lerp(inner.At(j, side > 0 ? 6 : NP - 6), inner.At(j, side > 0 ? 7 : NP - 7), t), 0.3f);
                return q;
            };
            sc.e.Rod(onWin(jWin0), onWin(jWin1), 0.007f, MAT_METAL, 6);
        }
    }
    {
        CmScope sc(c, CM_DARK);
        // Wipers parked along the windscreen base, both pointing to the driver's side (+z).
        for (float z0 : {-0.42f, 0.05f})
        {
            auto onWs = [&](float z) {
                // point on the windscreen at level ~0.1 at lateral z
                float best = 1e9f;
                V3 q{};
                for (int k = 0; k < NP; ++k)
                {
                    if (SegWin(k) != W_WS && SegWin((k + NP - 1) % NP) != W_WS) continue;
                    const V3 a = Lerp(outer.At(1, k), outer.At(2, k), 0.35f);
                    if (std::fabs(a.z - z) < best) { best = std::fabs(a.z - z); q = a; }
                }
                q.x += 0.012f;
                q.y += 0.006f;
                q.z = z;
                return q;
            };
            sc.e.Rod(onWs(z0), onWs(z0 + 0.40f), 0.006f, MAT_PLASTIC, 4);
        }
    }
    c.EndPart(true);
}

// ------------------------------------------------------------------ interior hint
void BuildInterior(Ctx& c)
{
    const Shape& s = c.s;
    c.BeginPart("interior");
    {
        CmScope sc(c, CM_SEAT);
        const float zS = 0.26f * s.W;
        const float xSeat = s.xB + 0.17f;
        for (float side : {1.0f, -1.0f})
        {
            sc.e.Blob({xSeat, s.yFloor + 0.17f, side * zS}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.25f, 0.07f, 0.23f}, 0.35f, MAT_PLASTIC, 10, 6);
            const float a = 16.0f * kDeg;   // seat back leaning back
            const V3 ax{std::sin(a), std::cos(a), 0}, af{std::cos(a), -std::sin(a), 0};
            sc.e.Blob(V3{xSeat - 0.27f, s.yFloor + 0.20f, side * zS} + ax * 0.30f, af, ax, {0, 0, 1}, {0.07f, 0.31f, 0.23f}, 0.35f, MAT_PLASTIC, 10, 6);
        }
        // Rear bench and its back against the tub's rear wall.
        const float xRb = 0.5f * (s.xTubR + PanX(s)) + 0.03f, yPan = PanY(s);
        sc.e.Blob({xRb, yPan + 0.05f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.5f * (PanX(s) - s.xTubR) - 0.01f, 0.06f, s.zIn - 0.03f}, 0.3f,
                  MAT_PLASTIC, 10, 6);
        const float a = 20.0f * kDeg;
        const V3 ax{std::sin(a), std::cos(a), 0}, af{std::cos(a), -std::sin(a), 0};
        sc.e.Blob(V3{s.xTubR + 0.12f, yPan + 0.05f, 0} + ax * 0.2f, af, ax, {0, 0, 1}, {0.06f, 0.22f, s.zIn - 0.03f}, 0.3f, MAT_PLASTIC, 10, 6);
    }
    {
        CmScope sc(c, CM_DARK);
        // Instrument binnacle, steering column and wheel (left-hand drive: the driver sits on +z).
        const float zD = 0.26f * s.W;
        sc.e.Blob({s.xTubF - 0.04f, s.beltY - 0.06f, zD}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.06f, 0.06f, 0.17f}, 0.3f, MAT_PLASTIC, 10, 6);
        const float tilt = 62.0f * kDeg;   // wheel plane from horizontal
        const V3 axis{std::cos(tilt), std::sin(tilt), 0};   // column axis pointing forward-up... toward the driver it is -axis
        const V3 hub{s.xTubF - 0.30f, s.beltY - 0.06f, zD};
        sc.e.Rod(hub, hub + axis * 0.32f, 0.022f, MAT_PLASTIC, 6);
        // the rim: a ring of rods
        const V3 u0 = Normalize(Cross(axis, V3{0, 0, 1}));
        const V3 u1 = Normalize(Cross(axis, u0));
        const int n = 16;
        const float rr = 0.19f;
        std::vector<V3> ring;
        for (int k = 0; k <= n; ++k)
        {
            const float t = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(n);
            ring.push_back(hub + (u0 * std::cos(t) + u1 * std::sin(t)) * rr);
        }
        std::vector<std::pair<float, float>> prof;
        for (int k = 0; k < 6; ++k)
        {
            const float t = 2.0f * kPi * static_cast<float>(k) / 6.0f;
            prof.push_back({0.013f * std::cos(t), 0.013f * std::sin(t)});
        }
        sc.e.Sweep(ring, axis, prof, MAT_PLASTIC, false);   // a closed loop: no caps
        sc.e.Rod(hub - u0 * 0.18f, hub + u0 * 0.18f, 0.012f, MAT_PLASTIC, 5);
        // gear lever
        sc.e.Rod({s.xTubF - 0.42f, s.yFloor + 0.03f, 0}, {s.xTubF - 0.50f, s.yFloor + 0.38f, 0}, 0.008f, MAT_PLASTIC, 5);
        sc.e.Blob({s.xTubF - 0.50f, s.yFloor + 0.40f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.022f, 0.022f, 0.022f}, 0.8f, MAT_PLASTIC, 8, 6);
        // interior mirror under the roof front
        sc.e.Blob({s.xRoofF - 0.06f, s.railY - 0.09f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.012f, 0.03f, 0.10f}, 0.4f, MAT_PLASTIC, 8, 6);
        sc.e.Rod({s.xRoofF - 0.06f, s.railY - 0.06f, 0}, {s.xRoofF - 0.08f, s.railY - 0.035f, 0}, 0.006f, MAT_PLASTIC, 4);
        // sun visors
        for (float side : {1.0f, -1.0f})
            sc.e.Box({s.xRoofF - 0.10f, s.railY - 0.05f, side * 0.30f * s.W}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.08f, 0.008f, 0.17f}, MAT_PLASTIC);
    }
    c.EndPart(true);
}

// ------------------------------------------------------------------ lamps, grille, bumpers, plates, trim
void RoundLamp(Ctx& c, V3 ctr, float r, V3 out)
{
    // Reflector bowl (paraboloid), lens (slightly domed), chrome bezel ring. out = facing direction (frame).
    const V3 up{0, 1, 0};
    {
        CmScope sc(c, CM_REFLECTOR);
        std::vector<std::pair<float, float>> prof;
        for (int k = 0; k <= 4; ++k)
        {
            const float rr = r * 0.92f * static_cast<float>(k) / 4.0f;
            prof.push_back({rr, -0.07f + 0.06f * (rr / (r * 0.92f)) * (rr / (r * 0.92f))});
        }
        sc.e.Revolve(ctr, out, up, prof, 16, MAT_METAL, true);   // inside of the bowl faces out
    }
    {
        CmScope sc(c, CM_GLASS);
        std::vector<std::pair<float, float>> prof;
        for (int k = 0; k <= 3; ++k)
        {
            const float rr = r * 0.95f * (1.0f - static_cast<float>(k) / 3.0f);
            prof.push_back({rr, 0.004f + 0.012f * (1.0f - (rr / r) * (rr / r))});
        }
        sc.e.Revolve(ctr, out, up, prof, 16, MAT_GLASS, false);
    }
    {
        CmScope sc(c, CM_CHROME);
        std::vector<std::pair<float, float>> prof = {{r * 0.93f, 0.012f}, {r * 1.02f, 0.016f}, {r * 1.10f, 0.006f}, {r * 1.12f, -0.02f},
                                                     {r * 0.93f, -0.02f}, {r * 0.93f, 0.012f}};
        sc.e.Revolve(ctr, out, up, prof, 16, MAT_METAL, true);
    }
}

void RectLamp(Ctx& c, V3 ctr, float hw, float hh, V3 out, int lensCm, bool chrome = true)
{
    // Lens box (front face slightly domed) inside a chrome frame; for headlamps a reflector shows through.
    const V3 side = Normalize(Cross({0, 1, 0}, out));
    if (lensCm == CM_GLASS)
    {
        CmScope sr(c, CM_REFLECTOR);
        sr.e.Blob(ctr - out * 0.03f, out, {0, 1, 0}, side, {0.03f, hh * 0.9f, hw * 0.9f}, 0.25f, MAT_METAL, 12, 8);
        CmScope sg(c, CM_GLASS);
        std::vector<V3> q = {ctr + out * 0.012f + side * hw * 0.95f + V3{0, hh * 0.95f, 0}, ctr + out * 0.012f - side * hw * 0.95f + V3{0, hh * 0.95f, 0},
                             ctr + out * 0.012f - side * hw * 0.95f - V3{0, hh * 0.95f, 0}, ctr + out * 0.012f + side * hw * 0.95f - V3{0, hh * 0.95f, 0}};
        sg.e.Fan(q, out, MAT_GLASS);
    }
    else
    {
        CmScope sl(c, lensCm);
        sl.e.Blob(ctr, out, {0, 1, 0}, side, {0.02f, hh, hw}, 0.2f, MAT_PLASTIC, 12, 8);
    }
    if (chrome)
    {
        CmScope sc(c, CM_CHROME);
        std::vector<V3> path = {ctr + side * (hw + 0.008f) + V3{0, hh + 0.008f, 0}, ctr - side * (hw + 0.008f) + V3{0, hh + 0.008f, 0},
                                ctr - side * (hw + 0.008f) - V3{0, hh + 0.008f, 0}, ctr + side * (hw + 0.008f) - V3{0, hh + 0.008f, 0},
                                ctr + side * (hw + 0.008f) + V3{0, hh + 0.008f, 0}};
        for (size_t k = 0; k + 1 < path.size(); ++k) sc.e.Rod(path[k] + out * 0.012f, path[k + 1] + out * 0.012f, 0.007f, MAT_METAL, 4);
    }
}

void Bumper(Ctx& c, bool front)
{
    const Shape& s = c.s;
    const float sg = front ? 1.0f : -1.0f;
    const float xFace = front ? s.bodyF + s.bumperOut : s.bodyR - s.bumperOut;
    const float d = 0.045f;   // blade depth
    // In plan the blade follows the body's rounded corner (radius cornerF/R about the same centre) at the bumper's
    // stand-off, and stops where its outer face would pass the body's published width: chrome wraps the corner, but
    // the car is no wider for it.
    const float cr = front ? s.cornerF : s.cornerR;
    const float xc = front ? s.bodyF - cr : s.bodyR + cr, zc = 0.5f * s.W - cr;
    const float rb = std::fabs(xFace - xc) - 0.5f * d;
    const float thMax = std::asin(std::min(0.98f, (0.5f * s.W - 0.003f - zc) / (rb + 0.5f * d)));
    std::vector<V3> path;
    const float y = s.bumperY;
    const int nc = 6;
    for (int k = nc; k >= 0; --k)
    {
        const float th = thMax * static_cast<float>(k) / static_cast<float>(nc);
        path.push_back({xc + sg * rb * std::cos(th), y, -(zc + rb * std::sin(th))});
    }
    for (int k = 0; k <= nc; ++k)
    {
        const float th = thMax * static_cast<float>(k) / static_cast<float>(nc);
        path.push_back({xc + sg * rb * std::cos(th), y, zc + rb * std::sin(th)});
    }
    const float h = 0.5f * s.bumperH;
    // Section (side = across travel, toward the outside of the car on the face; up), counter-clockwise.
    std::vector<std::pair<float, float>> prof = {{-0.5f * d, -h}, {0.25f * d, -h + 0.006f}, {0.5f * d, -h * 0.4f}, {0.5f * d, h * 0.35f},
                                                 {0.25f * d, h - 0.004f}, {-0.5f * d, h}};
    // Sweep's side = cross(up, travel). Travel runs -z -> +z across the front (front: side = cross(y, z) = +x, out).
    if (!front)
        for (auto& p : prof) p.first = -p.first;
    c.BeginPart(front ? "bumper_front" : "bumper_rear");
    {
        CmScope sc(c, CM_CHROME);
        sc.e.Sweep(path, {0, 1, 0}, prof, MAT_METAL, true);
        // overriders (fangs) with rubber tips
        for (float z : {-0.34f * s.W, 0.34f * s.W})
        {
            const float zz = z * (front ? 1.0f : 0.85f);
            sc.e.Blob({xFace - sg * 0.035f, y + 0.02f, zz}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.035f, h + 0.05f, 0.028f}, 0.45f, MAT_METAL, 10, 8);
        }
    }
    {
        CmScope sc(c, CM_DARK);
        // brackets to the body face
        for (float z : {-0.30f * s.W, 0.30f * s.W})
        {
            const float x0 = front ? s.bodyF - 0.02f : s.bodyR + 0.02f, x1 = xFace - sg * d;
            sc.e.Box({0.5f * (x0 + x1), y, z}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.5f * std::fabs(x1 - x0), 0.02f, 0.03f}, MAT_PLASTIC);
        }
    }
    c.EndPart(true);
}

void FrontAndRear(Ctx& c)
{
    const Shape& s = c.s;
    const float faceF = WMax(s, s.bodyF), faceR = WMax(s, s.bodyR);
    const V3 outF{1, 0, 0}, outR{-1, 0, 0};
    const float xf = s.bodyF + 0.004f, xr = s.bodyR - 0.004f;
    c.BeginPart("front_lamps_grille");
    // Headlamps
    if (s.headlamps == 1)
        for (float sd : {1.0f, -1.0f}) RoundLamp(c, {xf + 0.02f, s.lampY, sd * (faceF - 0.15f)}, 0.09f, outF);
    else if (s.headlamps == 2)
        for (float sd : {1.0f, -1.0f})
            for (float off : {0.14f, 0.31f}) RoundLamp(c, {xf + 0.02f, s.lampY, sd * (faceF - off)}, 0.072f, outF);
    else
        for (float sd : {1.0f, -1.0f}) RectLamp(c, {xf + 0.045f, s.lampY, sd * (faceF - 0.16f)}, 0.10f, 0.065f, outF, CM_GLASS);
    // Grille between the lamps: dark backing, chrome frame and bars.
    // VAZ-2101 and Moskvich-412: the grille fills the whole front panel, the headlamps sit at its ends inside the frame
    // (reference photos vaz2101.jpg, moskvich412.jpg); GAZ-24: a grille between the twin lamps.
    const bool fullGrille = s.grille != 2;
    const float gz = s.grille == 2 ? faceF - 0.40f : (s.grille == 1 ? faceF - 0.05f : faceF - 0.25f);
    const float gBars = s.grille == 1 ? faceF - 0.27f : gz;   // bars stop at the Moskvich's lamps
    const float gy0 = s.lampY - (fullGrille ? 0.095f : 0.075f), gy1 = s.lampY + (fullGrille ? 0.095f : 0.075f);
    {
        CmScope sb(c, CM_DARK);
        sb.e.Fan({{xf, gy1, gz}, {xf, gy1, -gz}, {xf, gy0, -gz}, {xf, gy0, gz}}, outF, MAT_PLASTIC);
    }
    {
        CmScope sc(c, CM_CHROME);
        const float xb = xf + 0.012f;
        sc.e.Rod({xb, gy1, -gz}, {xb, gy1, gz}, 0.008f, MAT_METAL, 4);
        sc.e.Rod({xb, gy0, -gz}, {xb, gy0, gz}, 0.008f, MAT_METAL, 4);
        sc.e.Rod({xb, gy0, -gz}, {xb, gy1, -gz}, 0.008f, MAT_METAL, 4);
        sc.e.Rod({xb, gy0, gz}, {xb, gy1, gz}, 0.008f, MAT_METAL, 4);
        if (s.grille == 0)
        {   // VAZ-2101: a field of thin horizontal chrome slats over 9 recessed vertical bars (C1, vaz2101.jpg)
            for (int k = 0; k < 9; ++k)
            {
                const float z = -gz + 2.0f * gz * (static_cast<float>(k) + 0.5f) / 9.0f;
                sc.e.Box({xb - 0.006f, 0.5f * (gy0 + gy1), z}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.004f, 0.5f * (gy1 - gy0) - 0.004f, 0.003f}, MAT_METAL);
            }
            for (int k = 1; k < 14; ++k)
            {
                const float y = gy0 + (gy1 - gy0) * static_cast<float>(k) / 14.0f;
                sc.e.Box({xb, y, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.004f, 0.0025f, gz - 0.004f}, MAT_METAL);
            }
        }
        else if (s.grille == 1)
        {   // Moskvich-412: egg-crate with wide low cells (C2)
            for (int k = 1; k < 4; ++k)
            {
                const float y = gy0 + (gy1 - gy0) * static_cast<float>(k) / 4.0f;
                sc.e.Box({xb, y, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.008f, 0.004f, gBars - 0.004f}, MAT_METAL);
            }
            for (int k = 1; k < 8; ++k)
            {
                const float z = -gBars + 2.0f * gBars * static_cast<float>(k) / 8.0f;
                sc.e.Box({xb, 0.5f * (gy0 + gy1), z}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.008f, 0.5f * (gy1 - gy0) - 0.004f, 0.004f}, MAT_METAL);
            }
        }
        else
        {   // GAZ-24: vertical "baleen" plates (C3)
            for (int k = 0; k < 22; ++k)
            {
                const float z = -gz + 2.0f * gz * (static_cast<float>(k) + 0.5f) / 22.0f;
                sc.e.Box({xb, 0.5f * (gy0 + gy1), z}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.012f, 0.5f * (gy1 - gy0) - 0.004f, 0.0025f}, MAT_METAL);
            }
        }
    }
    // Front turn lamps below the bumper line (white on the 2101, amber on the others, C1).
    for (float sd : {1.0f, -1.0f})
        RectLamp(c, {xf + 0.012f, s.bumperY + 0.5f * s.bumperH + 0.045f, sd * (faceF - 0.13f)}, 0.045f, 0.025f, outF,
                 s.id == CarModelId::Vaz2101 ? CM_LENS_WHITE : CM_LENS_AMBER);
    c.EndPart(false);

    c.BeginPart("rear_lamps");
    const float ty = s.tailTopY - 0.10f;
    for (float sd : {1.0f, -1.0f})
    {
        const float zc = sd * (faceR - 0.13f);
        if (s.tail == 0)
        {   // VAZ: clusters of red tail/stop, amber turn and a red reflector
            RectLamp(c, {xr - 0.012f, ty + 0.035f, zc}, 0.085f, 0.03f, outR, CM_LENS_AMBER);
            RectLamp(c, {xr - 0.012f, ty - 0.035f, zc}, 0.085f, 0.03f, outR, CM_LENS_RED);
        }
        else if (s.tail == 1)
        {   // Moskvich-412: horizontal lamps, triangular turn lamps on the fins (C2)
            RectLamp(c, {xr - 0.012f, ty, sd * (faceR - 0.20f)}, 0.16f, 0.035f, outR, CM_LENS_RED);
            CmScope sa(c, CM_LENS_AMBER);
            const float zf = sd * (faceR - 0.05f);
            sa.e.Fan({{xr - 0.01f, s.tailTopY + s.finRise - 0.005f, zf}, {xr - 0.01f, s.tailTopY - 0.05f, zf + sd * 0.03f},
                      {xr - 0.01f, s.tailTopY - 0.05f, zf - sd * 0.05f}}, outR, MAT_PLASTIC);
        }
        else
        {   // GAZ-24: vertical tail lamps (C3)
            RectLamp(c, {xr - 0.012f, ty - 0.06f, sd * (faceR - 0.07f)}, 0.04f, 0.13f, outR, CM_LENS_RED);
        }
    }
    c.EndPart(false);

    Bumper(c, true);
    Bumper(c, false);

    // Number plates (1959 standard: single-line front, two-line rear; blank).
    c.BeginPart("plates");
    {
        CmScope sp(c, CM_PLATE);
        const float xpf = s.bodyF + s.bumperOut - 0.05f;
        sp.e.Box({xpf, s.bumperY - 0.5f * s.bumperH - 0.065f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.004f, 0.058f, 0.21f}, MAT_PAINTED_METAL);
        sp.e.Box({s.bodyR - 0.008f, s.bumperY + 0.5f * s.bumperH + 0.11f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.004f, 0.085f, 0.145f}, MAT_PAINTED_METAL);
        CmScope sr(c, CM_PLATE_RIM);
        sr.e.Box({xpf - 0.0045f, s.bumperY - 0.5f * s.bumperH - 0.065f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.002f, 0.063f, 0.215f}, MAT_PAINTED_METAL);
        sr.e.Box({s.bodyR - 0.0035f, s.bumperY + 0.5f * s.bumperH + 0.11f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.002f, 0.09f, 0.15f}, MAT_PAINTED_METAL);
        CmScope sd(c, CM_DARK);
        // front plate bracket to the bumper
        sd.e.Box({xpf - 0.02f, s.bumperY - 0.5f * s.bumperH - 0.005f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.02f, 0.012f, 0.05f}, MAT_PLASTIC);
    }
    c.EndPart(true);

    // Side trim: door handles, mirror, moulding, fuel cap.
    c.BeginPart("side_trim");
    {
        CmScope sc(c, CM_CHROME);
        const float yh = s.beltY - 0.075f;
        for (float sd : {1.0f, -1.0f})
            for (float xd : {s.xDoorB1 + 0.10f, s.xDoorR + 0.10f})
            {
                const float z = sd * (ZSide(s, WMax(s, xd), yh) + 0.008f);
                sc.e.Blob({xd, yh, z}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.06f, 0.012f, 0.012f}, 0.4f, MAT_METAL, 10, 6);
            }
        // driver's mirror on the front door (+z)
        const float xm = s.xDoorF - 0.10f, ym = s.beltY + 0.005f;
        const float zm = ZSide(s, WMax(s, xm), s.beltY) - 0.01f;
        sc.e.Rod({xm, ym, zm}, {xm - 0.02f, ym + 0.09f, zm + 0.09f}, 0.008f, MAT_METAL, 5);
        sc.e.Blob({xm - 0.025f, ym + 0.11f, zm + 0.11f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.025f, 0.05f, 0.05f}, 0.5f, MAT_METAL, 12, 8);
        // side moulding between the arches
        const float xa = 0.5f * s.WB - ArchR(s) - 0.03f, xb = -0.5f * s.WB + ArchR(s) + 0.03f;
        const float ym2 = s.moulding > 0 ? s.moulding : s.sillTop + 0.025f;
        for (float sd : {1.0f, -1.0f})
        {
            std::vector<V3> path;
            for (int k = 0; k <= 8; ++k)
            {
                const float x = LerpF(xb, xa, static_cast<float>(k) / 8.0f);
                path.push_back({x, ym2, sd * (ZSide(s, WMax(s, x), ym2) + 0.002f)});
            }
            std::vector<std::pair<float, float>> prof = {{-0.003f, -0.006f}, {0.004f, -0.004f}, {0.004f, 0.004f}, {-0.003f, 0.006f}};
            if (sd > 0) std::reverse(path.begin(), path.end());
            sc.e.Sweep(path, {0, 1, 0}, prof, MAT_METAL, true);
        }
        // fuel filler cap on the rear right wing
        const float xc = -0.5f * s.WB - 0.05f, yc = s.beltY - 0.10f;
        const float zc = -(ZSide(s, WMax(s, xc), yc) + 0.002f);
        sc.e.Revolve({xc, yc, zc}, {0, 0, -1}, {0, 1, 0}, {{0.0f, 0.008f}, {0.035f, 0.006f}, {0.045f, 0.0f}, {0.045f, -0.004f}}, 14, MAT_METAL, true);
    }
    c.EndPart(false);
}

// ------------------------------------------------------------------ wheels and running gear
void Wheel(Ctx& c, const CarWheel& w, V3 fwdW, V3 upW, int idx, bool tyre, float flatBulge)
{
    const Shape& s = c.s;
    // Wheel frame in the car frame: everything here is in body-frame coordinates (the Ctx frame).
    const V3 cen = c.F.Inv(w.centre);
    const V3 axle = c.F.InvD(w.axle);
    const V3 up = c.F.InvD(upW);
    (void)fwdW;
    const float R = s.R, tw = s.tw, rimR = s.rimR;
    const float defl = w.deflection;
    char nm[32];
    if (tyre)
    {
        // Tyre profile (r, w): bead -> sidewall -> shoulder -> tread with four grooves -> mirrored.
        const float hw = 0.5f * tw, sh = R - rimR;
        std::vector<std::pair<float, float>> half = {
            {rimR + 0.010f, hw - 0.020f}, {rimR + 0.022f, hw - 0.006f}, {rimR + 0.45f * sh, hw}, {rimR + 0.72f * sh, hw - 0.002f},
            {R - 0.022f, hw - 0.008f}, {R - 0.007f, hw - 0.022f}, {R, hw - 0.034f}};
        const float g1 = 0.24f * tw, g2 = 0.09f * tw, gw = 0.0035f, gd = 0.008f;   // inside the tread edge (hw - 34 mm)
        for (float gz : {g1, g2})
        {
            half.push_back({R, gz + gw});
            half.push_back({R - gd, gz + gw * 0.6f});
            half.push_back({R - gd, gz - gw * 0.6f});
            half.push_back({R, gz - gw});
        }
        std::vector<std::pair<float, float>> prof = half;
        for (auto it = half.rbegin(); it != half.rend(); ++it) prof.push_back({it->first, -it->second});
        // bead liner closing the tyre on the inside
        prof.push_back({rimR + 0.004f, -hw + 0.02f});
        prof.push_back({rimR + 0.004f, hw - 0.02f});
        prof.push_back(prof.front());
        // w measured along +axle (outward); the profile's +w is the outer side.
        std::vector<uint8_t> creases(prof.size(), 0);
        for (size_t k = 7; k < half.size(); ++k) creases[k] = 1;
        for (size_t k = half.size(); k < 2 * half.size() - 7; ++k) creases[k] = 1;
        creases[prof.size() - 3] = creases[prof.size() - 2] = 1;
        // The contact patch is flattened onto the ground plane under the wheel (world up through the ground height at
        // the contact point), not the body's own up: a car leaning on a flat tyre still sits its patches on the ground.
        const V3 gUp = c.F.InvD({0, 1, 0});
        const V3 gP = c.F.Inv({w.contact.x, w.groundAtContact, w.contact.z});
        const V3 down = -up;
        std::snprintf(nm, sizeof(nm), "tyre_%d", idx);
        c.BeginPart(nm);
        CmScope sc(c, CM_TYRE);
        sc.e.Revolve(cen, axle, up, prof, 32, {static_cast<int>(MAT_PLASTIC)}, creases, true, [&](V3 q, float, int j) {
            const V3 d = q - cen;
            const float wv = Dot(d, axle);
            const V3 radial = d - axle * wv;
            const float dn = Dot(radial, down);
            const float r = Length(radial);
            if (r < 1e-6f || dn <= 0.0f) return q;
            // flatten onto the ground plane, bulge the sidewall near the patch
            const float hgt = Dot(q - gP, gUp);
            V3 p2 = q;
            if (hgt < 0) p2 = q - gUp * hgt;
            const float near = Sat(1.0f - hgt / (0.05f + flatBulge)) * Sat(defl / 0.015f);
            const float wNorm = std::fabs(wv) / (0.5f * tw);
            if (near > 0 && wNorm > 0.6f && j > 0 && j < static_cast<int>(prof.size()) - 3)
                p2 = p2 + axle * (wv * (0.10f + 2.0f * flatBulge) * near * near * Sat((wNorm - 0.6f) / 0.4f));
            return p2;
        });
        c.EndPart(true);
    }
    // Rim: flange, dished disc with eight oval vent holes (real holes: the drum shows through), hub.
    std::snprintf(nm, sizeof(nm), "wheel_%d", idx);
    c.BeginPart(nm);
    {
        const float wo = 0.5f * tw - 0.02f;   // outer bead plane
        const int seg = 32;
        Grid g;
        const std::vector<std::pair<float, float>> prof = {{rimR + 0.014f, wo + 0.004f}, {rimR + 0.002f, wo + 0.006f}, {rimR - 0.004f, wo - 0.012f},
                                                           {rimR - 0.022f, wo - 0.030f}, {0.78f * rimR, wo - 0.034f}, {0.62f * rimR, wo - 0.030f},
                                                           {0.50f * rimR, wo - 0.026f}, {0.0f, wo - 0.026f}};
        g.Init(seg, static_cast<int>(prof.size()), true, false);
        const V3 u0 = Normalize(up - axle * Dot(up, axle)), u1 = Cross(axle, u0);
        for (int i = 0; i < seg; ++i)
        {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(seg);
            const V3 rad = u0 * std::cos(a) + u1 * std::sin(a);
            for (int j = 0; j < g.nv; ++j) g.At(i, j) = cen + rad * prof[static_cast<size_t>(j)].first + axle * prof[static_cast<size_t>(j)].second;
        }
        g.flip = false;
        g.creaseV[1] = g.creaseV[2] = g.creaseV[3] = 1;
        for (int ci = 0; ci < g.CellsU(); ++ci)
            for (int cj = 0; cj < g.CellsV(); ++cj)
            {
                // holes: band between rings 4 and 5, 8 holes each 2 of 5 cells
                const bool hole = cj == 4 && (ci % 4) < 2 && s.hubcapR < 0.6f * rimR;   // eight oval vents
                g.Mat(ci, cj) = hole ? -1 : CM_RIM;
            }
        EmitCm(c, g);
        // brake drum behind the disc (rusty), closed
        CmScope sd(c, CM_RUST);
        sd.e.Revolve(cen, axle, up, {{0.0f, wo - 0.05f}, {0.80f * rimR, wo - 0.05f}, {0.84f * rimR, wo - 0.09f}, {0.80f * rimR, wo - 0.13f}, {0.0f, wo - 0.13f}}, 20,
                     MAT_RUST_METAL, true);
        // hubcap
        CmScope sh(c, CM_CHROME);
        const float hr = s.hubcapR;
        std::vector<std::pair<float, float>> hp;
        for (int k = 0; k <= 5; ++k)
        {
            const float t = static_cast<float>(k) / 5.0f;
            const float rr = hr * (1.0f - t);
            hp.push_back({rr, wo - 0.026f + 0.004f + (hr > 0.12f ? 0.025f : 0.035f) * std::sqrt(std::max(0.0f, 1.0f - (rr / hr) * (rr / hr)))});
        }
        hp.insert(hp.begin(), {hr + 0.004f, wo - 0.026f});
        sh.e.Revolve(cen, axle, up, hp, 24, MAT_METAL, false);
    }
    c.EndPart(false);
}

void RunningGear(Ctx& c, bool wheels)
{
    const Shape& s = c.s;
    c.BeginPart("running_gear");
    CmScope sc(c, CM_RUST);
    const float yw = WheelY(s);
    const float xr = -0.5f * s.WB;
    // live rear axle with its differential: the lowest point of the car (published ground clearance)
    const float diffR = std::min(0.12f, yw - s.clearance + 0.01f);
    const float diffY = s.clearance + diffR;
    sc.e.Rod({xr, yw, -0.5f * s.tR + 0.5f * s.tw + 0.03f}, {xr, yw, 0.5f * s.tR - 0.5f * s.tw - 0.03f}, 0.038f, MAT_RUST_METAL, 8);
    sc.e.Blob({xr, diffY, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {diffR * 1.05f, diffR, diffR * 0.95f}, 0.9f, MAT_RUST_METAL, 14, 10);
    // front crossmember and the sump
    const float xf = 0.5f * s.WB;
    sc.e.Box({xf, s.underY - 0.01f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.07f, 0.035f, 0.5f * s.tF - 0.5f * s.tw - 0.06f}, MAT_RUST_METAL);
    sc.e.Box({xf - 0.30f, s.underY - 0.025f, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.18f, 0.05f, 0.14f}, MAT_RUST_METAL);
    // propeller shaft and exhaust with its silencer
    sc.e.Rod({xf - 0.5f, s.underY + 0.01f, 0}, {xr + 0.1f, diffY + 0.02f, 0}, 0.03f, MAT_RUST_METAL, 6);
    const float ze = -0.22f;
    sc.e.Rod({xf - 0.2f, s.underY - 0.02f, ze}, {xr - 0.3f, s.underY - 0.02f, ze}, 0.022f, MAT_RUST_METAL, 6);
    sc.e.Blob({xr - 0.55f, s.underY + 0.005f, ze}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.26f, 0.06f, 0.11f}, 0.6f, MAT_RUST_METAL, 12, 8);
    sc.e.Rod({xr - 0.8f, s.underY, ze}, {s.bodyR - 0.04f, s.underY + 0.01f, ze}, 0.02f, MAT_RUST_METAL, 6);
    if (!wheels)
        for (int k = 0; k < 4; ++k)
        {   // hubs on the wreck
            const float x = k < 2 ? xf : xr, z = (k % 2 == 0 ? 1.0f : -1.0f) * 0.5f * (k < 2 ? s.tF : s.tR);
            sc.e.Revolve({x, yw, z}, {0, 0, z > 0 ? 1.0f : -1.0f}, {0, 1, 0},
                         {{0.0f, -0.02f}, {0.06f, -0.02f}, {0.07f, -0.06f}, {0.13f, -0.07f}, {0.13f, -0.13f}, {0.0f, -0.13f}}, 16, MAT_RUST_METAL, true);
        }
    c.EndPart(true);
}

// ------------------------------------------------------------------ height field of the top, snow, cover
void TopHeightField(Ctx& c, uint32_t v0, uint32_t i0, uint32_t i1, CarBuild& out)
{
    const Shape& s = c.s;
    const float cell = 0.06f;
    out.hfCell = cell;
    out.hfX0 = s.bodyR - s.bumperOut - 0.06f;
    out.hfZ0 = -0.5f * s.W - 0.06f;
    out.hfNx = static_cast<int>(std::ceil((s.L + 0.12f) / cell)) + 1;
    out.hfNz = static_cast<int>(std::ceil((s.W + 0.12f) / cell)) + 1;
    out.hfTop.assign(static_cast<size_t>(out.hfNx) * static_cast<size_t>(out.hfNz), -1.0f);
    const auto& V = c.b.mesh().vertices;
    const auto& I = c.b.mesh().indices;
    (void)v0;
    for (uint32_t t = i0; t + 2 < i1; t += 3)
    {
        V3 p[3];
        for (int k = 0; k < 3; ++k)
        {
            const Vertex& v = V[I[t + static_cast<uint32_t>(k)]];
            p[k] = c.F.Inv({v.pos.x, v.pos.y, v.pos.z});
        }
        const V3 n = Cross(p[1] - p[0], p[2] - p[0]);
        if (std::fabs(n.y) < 1e-9f) continue;
        const float x0 = std::min({p[0].x, p[1].x, p[2].x}), x1 = std::max({p[0].x, p[1].x, p[2].x});
        const float z0 = std::min({p[0].z, p[1].z, p[2].z}), z1 = std::max({p[0].z, p[1].z, p[2].z});
        const int ia = std::max(0, static_cast<int>(std::ceil((x0 - out.hfX0) / cell))), ib = std::min(out.hfNx - 1, static_cast<int>(std::floor((x1 - out.hfX0) / cell)));
        const int ja = std::max(0, static_cast<int>(std::ceil((z0 - out.hfZ0) / cell))), jb = std::min(out.hfNz - 1, static_cast<int>(std::floor((z1 - out.hfZ0) / cell)));
        for (int i = ia; i <= ib; ++i)
            for (int j = ja; j <= jb; ++j)
            {
                const float x = out.hfX0 + cell * static_cast<float>(i), z = out.hfZ0 + cell * static_cast<float>(j);
                // barycentric in xz
                const float d = (p[1].z - p[2].z) * (p[0].x - p[2].x) + (p[2].x - p[1].x) * (p[0].z - p[2].z);
                if (std::fabs(d) < 1e-12f) continue;
                const float l0 = ((p[1].z - p[2].z) * (x - p[2].x) + (p[2].x - p[1].x) * (z - p[2].z)) / d;
                const float l1 = ((p[2].z - p[0].z) * (x - p[2].x) + (p[0].x - p[2].x) * (z - p[2].z)) / d;
                const float l2 = 1.0f - l0 - l1;
                if (l0 < -1e-5f || l1 < -1e-5f || l2 < -1e-5f) continue;
                const float y = l0 * p[0].y + l1 * p[1].y + l2 * p[2].y;
                float& h = out.hfTop[static_cast<size_t>(i) * static_cast<size_t>(out.hfNz) + static_cast<size_t>(j)];
                h = std::max(h, y);
            }
    }
}

// Settled snow from a top height field: full depth on flat tops, none on steep faces, rounded edges where the top
// drops away, and a drift into concave corners (the windscreen base) from the field's own curvature.
void SnowFromField(Ctx& c, const CarBuild& hf, float depth, bool heavy, const char* name)
{
    if (depth <= 0.001f) return;
    const int nx = hf.hfNx, nz = hf.hfNz;
    const float cell = hf.hfCell;
    auto H = [&](int i, int j) {
        if (i < 0 || j < 0 || i >= nx || j >= nz) return -1.0f;
        return hf.hfTop[static_cast<size_t>(i) * static_cast<size_t>(nz) + static_cast<size_t>(j)];
    };
    // The yard's fall is about 9 cm: a car that stood through it carries most of that, a slab with a steep edge, not a film.
    if (!heavy) depth = 0.045f + 0.6f * depth;
    const float minTop = c.s.beltY - 0.25f;   // bonnet, boot, roof, screens (not bumpers, sills or ledges below)
    std::vector<float> t(static_cast<size_t>(nx) * static_cast<size_t>(nz), 0.0f);
    std::vector<float> dist(t.size(), 1e9f);
    auto Id = [&](int i, int j) { return static_cast<size_t>(i) * static_cast<size_t>(nz) + static_cast<size_t>(j); };
    // edge nodes: missing neighbour or a step
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j)
        {
            const float h = H(i, j);
            if (h < minTop) { dist[Id(i, j)] = 0; continue; }
            for (int di = -1; di <= 1; ++di)
                for (int dj = -1; dj <= 1; ++dj)
                {
                    const float hn = H(i + di, j + dj);
                    if (hn < minTop || std::fabs(hn - h) > 0.035f * (std::fabs(static_cast<float>(di)) + std::fabs(static_cast<float>(dj)))) dist[Id(i, j)] = 0;
                }
        }
    // chamfer distance (two passes)
    for (int pass = 0; pass < 2; ++pass)
        for (int ii = 0; ii < nx; ++ii)
            for (int jj = 0; jj < nz; ++jj)
            {
                const int i = pass == 0 ? ii : nx - 1 - ii, j = pass == 0 ? jj : nz - 1 - jj;
                const int sg = pass == 0 ? -1 : 1;
                float& d = dist[Id(i, j)];
                if (i + sg >= 0 && i + sg < nx) d = std::min(d, dist[Id(i + sg, j)] + cell);
                if (j + sg >= 0 && j + sg < nz) d = std::min(d, dist[Id(i, j + sg)] + cell);
                if (i + sg >= 0 && i + sg < nx && j + sg >= 0 && j + sg < nz) d = std::min(d, dist[Id(i + sg, j + sg)] + 1.414f * cell);
            }
    const float edgeW = std::max(0.04f, 0.9f * depth);
    for (int i = 1; i < nx - 1; ++i)
        for (int j = 1; j < nz - 1; ++j)
        {
            const float h = H(i, j);
            if (h < minTop) continue;
            const float hx0 = H(i - 1, j), hx1 = H(i + 1, j), hz0 = H(i, j - 1), hz1 = H(i, j + 1);
            if (hx0 < minTop || hx1 < minTop || hz0 < minTop || hz1 < minTop) continue;
            const float sx = (hx1 - hx0) / (2 * cell), sz = (hz1 - hz0) / (2 * cell);
            const float slope = std::sqrt(sx * sx + sz * sz);
            const float slopeK = heavy ? 1.0f - Smooth(0.75f, 1.6f, slope) : 1.0f - Smooth(0.30f, 1.05f, slope);
            const float lap = (hx0 + hx1 + hz0 + hz1 - 4 * h) / (cell * cell);
            const float drift = Sat(lap * 0.05f) * 1.2f;
            // Cohesive snow keeps its depth almost to the edge and rounds over it: a quarter-round profile, not a ramp.
            const float edge = std::sqrt(Smooth(0.0f, edgeW, dist[Id(i, j)]));
            t[Id(i, j)] = depth * (slopeK + drift) * edge;
        }
    // smooth a little (drifted snow has no grid)
    for (int it = 0; it < 2; ++it)
    {
        std::vector<float> t2 = t;
        for (int i = 1; i < nx - 1; ++i)
            for (int j = 1; j < nz - 1; ++j)
            {
                if (t[Id(i, j)] <= 0) continue;
                float sum = 0, wsum = 0;
                for (int di = -1; di <= 1; ++di)
                    for (int dj = -1; dj <= 1; ++dj)
                    {
                        const float w = (di == 0 && dj == 0) ? 2.0f : 1.0f;
                        sum += w * t[Id(i + di, j + dj)];
                        wsum += w;
                    }
                t2[Id(i, j)] = std::min(t[Id(i, j)] * 1.3f, sum / wsum);
            }
        t.swap(t2);
    }
    std::vector<float> top(t.size(), -1.0f);       // snow surface height; -1: no snow
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j)
            if (t[Id(i, j)] > 0.002f && H(i, j) >= minTop) top[Id(i, j)] = H(i, j) + t[Id(i, j)] + 0.0015f;
    Grid g;
    g.Init(nx, nz, false, false);
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j)
        {
            const float h = H(i, j);
            const float y = top[Id(i, j)] >= 0.0f ? top[Id(i, j)] : std::max(h, 0.0f) + 0.0015f;
            g.At(i, j) = {hf.hfX0 + cell * static_cast<float>(i), y, hf.hfZ0 + cell * static_cast<float>(j)};
        }
    // Wind and settling leave the sheet a little uneven at the hand's scale.
    const uint64_t lump = static_cast<uint64_t>(c.prm.seed * 1e6f) ^ 0x51abu;
    auto Lump = [&](float x, float z) {
        const float fx = std::floor(x), fz = std::floor(z), u = Smooth(0.0f, 1.0f, x - fx), w = Smooth(0.0f, 1.0f, z - fz);
        auto h = [&](float a, float b) { return Hash01(lump, static_cast<uint64_t>(static_cast<int64_t>(a) + 4096), static_cast<uint64_t>(static_cast<int64_t>(b) + 4096)); };
        return LerpF(LerpF(h(fx, fz), h(fx + 1, fz), u), LerpF(h(fx, fz + 1), h(fx + 1, fz + 1), u), w);
    };
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j)
            if (top[Id(i, j)] >= 0.0f) g.At(i, j).y += 0.45f * t[Id(i, j)] * (Lump(g.At(i, j).x / 0.28f, g.At(i, j).z / 0.28f) - 0.5f);
    int cells = 0;
    for (int i = 0; i < nx - 1; ++i)
        for (int j = 0; j < nz - 1; ++j)
        {
            const float a = t[Id(i, j)], bq = t[Id(i + 1, j)], cq = t[Id(i + 1, j + 1)], d = t[Id(i, j + 1)];
            const bool ok = std::max({a, bq, cq, d}) > 0.002f && H(i, j) >= minTop && H(i + 1, j) >= minTop && H(i + 1, j + 1) >= minTop && H(i, j + 1) >= minTop &&
                            std::fabs(H(i, j) - H(i + 1, j + 1)) < 0.08f && std::fabs(H(i + 1, j) - H(i, j + 1)) < 0.08f;
            g.Mat(i, j) = ok ? CM_SNOW : -1;
            cells += ok ? 1 : 0;
        }
    // Slivers between a pillar and the glass (a cell with one neighbour or none) stood up as spikes.
    for (int pass = 0; pass < 4; ++pass)
        for (int i = 0; i < nx - 1; ++i)
            for (int j = 0; j < nz - 1; ++j)
            {
                if (g.Mat(i, j) < 0) continue;
                const int n = (g.MatAt(i - 1, j) >= 0) + (g.MatAt(i + 1, j) >= 0) + (g.MatAt(i, j - 1) >= 0) + (g.MatAt(i, j + 1) >= 0);
                if (n < 2) g.Mat(i, j) = -1, --cells;
            }
    if (cells <= 0) return;
    // The sheet's rim followed the 6 cm grid in steps: pull it smooth along its own line and set it back on the body.
    auto Rim = [&](int i, int j) {
        const int n = (g.MatAt(i - 1, j - 1) >= 0) + (g.MatAt(i, j - 1) >= 0) + (g.MatAt(i - 1, j) >= 0) + (g.MatAt(i, j) >= 0);
        return n > 0 && n < 4;
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        const std::vector<V3> p0 = g.p;
        for (int i = 1; i < nx - 1; ++i)
            for (int j = 1; j < nz - 1; ++j)
            {
                if (!Rim(i, j)) continue;
                V3 sum{0, 0, 0};
                int n = 0;
                const int di[4] = {-1, 1, 0, 0}, dj[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k)
                    if (Rim(i + di[k], j + dj[k])) sum = sum + p0[Id(i + di[k], j + dj[k])], ++n;
                if (n != 2) continue;
                V3& q = g.At(i, j);
                q.x = 0.5f * p0[Id(i, j)].x + 0.25f * sum.x;
                q.z = 0.5f * p0[Id(i, j)].z + 0.25f * sum.z;
                const float fi = Clamp((q.x - hf.hfX0) / cell, 0.0f, static_cast<float>(nx - 1) - 0.001f);
                const float fj = Clamp((q.z - hf.hfZ0) / cell, 0.0f, static_cast<float>(nz - 1) - 0.001f);
                const int a = static_cast<int>(fi), b = static_cast<int>(fj);
                const float h00 = H(a, b), h10 = H(a + 1, b), h01 = H(a, b + 1), h11 = H(a + 1, b + 1);
                if (std::min({h00, h10, h01, h11}) < minTop) q = p0[Id(i, j)];
                else q.y = LerpF(LerpF(h00, h10, fi - static_cast<float>(a)), LerpF(h01, h11, fi - static_cast<float>(a)), fj - static_cast<float>(b)) + t[Id(i, j)] + 0.0015f;
            }
    }
    // grid u = x, v = z: cross(x, z) = -y, so flip to face up
    g.flip = true;
    c.BeginPart(name);
    const uint32_t v0 = static_cast<uint32_t>(c.b.mesh().vertices.size());
    EmitCm(c, g);
    FinishVertices(c, v0, static_cast<uint32_t>(c.b.mesh().vertices.size()));
    c.EndPart(false);
}

// A tarpaulin draped over the car: the upper envelope of the top field, sagging between the high points, lofted
// along the car with skirts down to a wavy hem.
void Cover(Ctx& c, CarBuild& hf)
{
    const Shape& s = c.s;
    const int nx = hf.hfNx, nz = hf.hfNz;
    std::vector<float> d(hf.hfTop.size());
    for (size_t k = 0; k < d.size(); ++k) d[k] = std::max(hf.hfTop[k], 0.0f) + 0.02f;
    std::vector<float> base = d;
    auto Id = [&](int i, int j) { return static_cast<size_t>(i) * static_cast<size_t>(nz) + static_cast<size_t>(j); };
    for (int it = 0; it < 24; ++it)
    {
        std::vector<float> d2 = d;
        for (int i = 1; i < nx - 1; ++i)
            for (int j = 1; j < nz - 1; ++j)
            {
                const float avg = 0.25f * (d[Id(i - 1, j)] + d[Id(i + 1, j)] + d[Id(i, j - 1)] + d[Id(i, j + 1)]);
                d2[Id(i, j)] = std::max(base[Id(i, j)], LerpF(d[Id(i, j)], avg, 0.7f) - 0.0006f);
            }
        d.swap(d2);
    }
    auto Sample = [&](float x, float z) {
        const float fi = Clamp((x - hf.hfX0) / hf.hfCell, 0.0f, static_cast<float>(nx - 1) - 0.001f);
        const float fj = Clamp((z - hf.hfZ0) / hf.hfCell, 0.0f, static_cast<float>(nz - 1) - 0.001f);
        const int i = static_cast<int>(fi), j = static_cast<int>(fj);
        const float u = fi - static_cast<float>(i), v = fj - static_cast<float>(j);
        return LerpF(LerpF(d[Id(i, j)], d[Id(i + 1, j)], u), LerpF(d[Id(i, j + 1)], d[Id(i + 1, j + 1)], u), v);
    };
    // Rewrite the field as the draped cover (for the snow on it).
    hf.hfTop = d;
    const float x0 = s.bodyR - s.bumperOut - 0.02f, x1 = s.bodyF + s.bumperOut + 0.02f;
    const int NS = 60, NZ = 26;
    Grid g;
    g.Init(NS + 1, NZ + 2, false, false);
    const uint64_t key = static_cast<uint64_t>(c.prm.seed * 1e6f);
    for (int i = 0; i <= NS; ++i)
    {
        const float x = LerpF(x0, x1, static_cast<float>(i) / NS);
        const float w = std::max(WMax(s, Clamp(x, s.bodyR, s.bodyF)), 0.3f) + 0.035f;
        const float hem = 0.36f + 0.05f * std::sin(x * 9.0f + Hash01(key, 1) * 6.0f) + 0.03f * Hash01(key, static_cast<uint64_t>(i));
        g.At(i, 0) = {x, hem, -w - 0.01f};
        for (int j = 0; j < NZ; ++j)
        {
            const float z = LerpF(-w, w, static_cast<float>(j) / (NZ - 1));
            g.At(i, j + 1) = {x, std::max(hem + 0.02f, Sample(x, z) + 0.004f * std::sin(x * 23.0f + z * 7.0f)), z};
        }
        g.At(i, NZ + 1) = {x, hem, w + 0.01f};
    }
    for (int ci = 0; ci < NS; ++ci)
        for (int cj = 0; cj < NZ + 1; ++cj) g.Mat(ci, cj) = CM_CLOTH;
    g.flip = true;   // u = x, v = -z..+z across the top: cross(x, z) = -y
    c.BeginPart("cover");
    const uint32_t v0 = static_cast<uint32_t>(c.b.mesh().vertices.size());
    EmitCm(c, g);
    // End skirts.
    {
        CmScope sc(c, CM_CLOTH);
        for (int end = 0; end < 2; ++end)
        {
            const int i = end == 0 ? 0 : NS;
            const float sg = end == 0 ? -1.0f : 1.0f;
            for (int j = 0; j < NZ + 1; ++j)
            {
                const V3 a = g.At(i, j), bq = g.At(i, j + 1);
                const V3 ah{a.x + sg * 0.03f, 0.36f, a.z}, bh{bq.x + sg * 0.03f, 0.36f, bq.z};
                if (a.y - 0.36f < 0.005f && bq.y - 0.36f < 0.005f) continue;
                c.b.material = MAT_CLOTH;
                c.b.flags = kPending | (static_cast<uint32_t>(CM_CLOTH) << kCmShift);
                c.b.Quad(c.F.P(a), c.F.P(bq), c.F.P(bh), c.F.P(ah), c.F.D({sg, 0, 0}));
            }
        }
    }
    FinishVertices(c, v0, static_cast<uint32_t>(c.b.mesh().vertices.size()));
    c.EndPart(false);
}

// ------------------------------------------------------------------ pose on the ground
struct Pose
{
    Frame F;
    CarWheel w[4];
};
const float kDeflect = 0.015f;
Pose PoseOnGround(const Shape& s, V3 pos, float yawDeg, const GroundFn& ground, const float defl[4], bool onBlocks, float blockTop[4],
                  V3 blockPos[4])
{
    Pose P;
    const float a = yawDeg * kDeg;
    const V3 ax0{std::cos(a), 0, -std::sin(a)}, az0{std::sin(a), 0, std::cos(a)};
    // pos is the centre of the car's plan; the body frame's origin is mid-wheelbase, behind it by the overhang difference.
    pos = pos - ax0 * (s.bodyF + s.bumperOut - 0.5f * s.L);
    float lx[4], lz[4], target[4];
    for (int k = 0; k < 4; ++k)
    {
        const bool frontW = k < 2;
        lx[k] = (frontW ? 0.5f : -0.5f) * s.WB;
        lz[k] = (k % 2 == 0 ? 0.5f : -0.5f) * (frontW ? s.tF : s.tR);
    }
    if (onBlocks)
        for (int k = 0; k < 4; ++k)
        {   // under the sill jacking points, inside the wheelbase
            lx[k] += (k < 2 ? -0.5f : 0.5f);
            lz[k] = (k % 2 == 0 ? 1.0f : -1.0f) * (0.5f * s.W - 0.24f);
        }
    for (int k = 0; k < 4; ++k)
    {
        const V3 wp = pos + ax0 * lx[k] + az0 * lz[k];
        const float g = ground(wp.x, wp.z);
        target[k] = onBlocks ? g + blockTop[k] - s.underY : g + (kDeflect - defl[k]) * 0.6f;
        if (onBlocks) blockPos[k] = {wp.x, g, wp.z};
    }
    // Least-squares plane y = a0 + b*lx + c*lz through the four targets.
    double Sxx = 0, Szz = 0, Sxz = 0, Sx = 0, Sz = 0, Sy = 0, Sxy = 0, Szy = 0;
    for (int k = 0; k < 4; ++k)
    {
        Sx += lx[k]; Sz += lz[k]; Sy += target[k];
        Sxx += lx[k] * lx[k]; Szz += lz[k] * lz[k]; Sxz += lx[k] * lz[k];
        Sxy += lx[k] * target[k]; Szy += lz[k] * target[k];
    }
    // Solve 3x3 [4 Sx Sz; Sx Sxx Sxz; Sz Sxz Szz] [a b c] = [Sy Sxy Szy] (Cramer).
    const double A[3][3] = {{4, Sx, Sz}, {Sx, Sxx, Sxz}, {Sz, Sxz, Szz}};
    const double Bv[3] = {Sy, Sxy, Szy};
    auto Det = [](const double M[3][3]) {
        return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
               M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
    };
    const double D = Det(A);
    double sol[3];
    for (int col = 0; col < 3; ++col)
    {
        double M[3][3];
        for (int r = 0; r < 3; ++r)
            for (int cc = 0; cc < 3; ++cc) M[r][cc] = cc == col ? Bv[r] : A[r][cc];
        sol[col] = Det(M) / D;
    }
    const float a0 = static_cast<float>(sol[0]), bx = static_cast<float>(sol[1]), cz = static_cast<float>(sol[2]);
    Frame F;
    F.ax = Normalize(ax0 + V3{0, bx, 0});
    V3 az = Normalize(az0 + V3{0, cz, 0});
    F.ay = Normalize(Cross(az, F.ax));
    F.az = Cross(F.ax, F.ay);
    F.o = V3{pos.x, a0, pos.z};
    P.F = F;
    if (onBlocks) return P;
    for (int k = 0; k < 4; ++k)
    {
        CarWheel& w = P.w[k];
        const bool frontW = k < 2;
        const float wx = (frontW ? 0.5f : -0.5f) * s.WB, wz = (k % 2 == 0 ? 0.5f : -0.5f) * (frontW ? s.tF : s.tR);
        const V3 Q = F.P({wx, 0, wz});
        float sus = s.R - defl[k];
        for (int it = 0; it < 3; ++it)
        {
            const V3 C = Q + F.ay * (sus - (s.R - defl[k]));
            const float g = ground(C.x, C.z);
            sus += (g - C.y) / std::max(0.5f, F.ay.y);
        }
        w.centre = Q + F.ay * sus;
        w.axle = F.az * (k % 2 == 0 ? 1.0f : -1.0f);
        w.contact = w.centre - F.ay * (s.R - defl[k]);
        w.radius = s.R;
        w.deflection = defl[k];
        w.width = s.tw;
        w.groundAtContact = ground(w.contact.x, w.contact.z);
    }
    return P;
}

void ColoursFor(Ctx& c, const CarParams& p, Rng& rng)
{
    c.colours.assign(CM_COUNT, {0.5f, 0.5f, 0.5f, 0.5f});
    const float fade = 1.0f - 0.18f * p.age;
    const float lum = 0.2126f * p.paint.x + 0.7152f * p.paint.y + 0.0722f * p.paint.z;
    auto Faded = [&](float ch) { return LerpF(ch, lum, 0.25f * p.age) * fade; };
    c.colours[CM_PAINT] = {Faded(p.paint.x), Faded(p.paint.y), Faded(p.paint.z), p.paintRough};
    const float trimPick = rng.Uniform();
    const std::array<float, 4> trims[] = {{0.035f, 0.032f, 0.03f, 0.45f}, {0.09f, 0.04f, 0.025f, 0.45f}, {0.11f, 0.025f, 0.02f, 0.45f}};
    c.colours[CM_TRIM] = trims[trimPick < 0.5f ? 0 : (trimPick < 0.8f ? 1 : 2)];
    c.colours[CM_SEAT] = c.colours[CM_TRIM];
    c.colours[CM_SEAT][3] = 0.38f;
    c.colours[CM_HEADLINER] = {0.42f, 0.40f, 0.36f, 0.8f};
    c.colours[CM_DARK] = {0.025f, 0.024f, 0.023f, 0.7f};
    c.colours[CM_RUBBER] = {0.022f, 0.022f, 0.022f, 0.82f};
    c.colours[CM_TYRE] = c.colours[CM_RUBBER];
    c.colours[CM_CHROME] = {0.62f, 0.62f, 0.63f, 0.10f + 0.25f * p.age};
    // Seen through the fluted lens the mirror's image is spread by the prisms: a satin, not a mirror, reflector.
    c.colours[CM_REFLECTOR] = {0.80f, 0.80f, 0.80f, 0.30f};
    c.colours[CM_GLASS] = {0, 0, 1, 1};
    c.colours[CM_LENS_RED] = {0.30f, 0.012f, 0.01f, 0.12f};
    c.colours[CM_LENS_AMBER] = {0.55f, 0.20f, 0.02f, 0.12f};
    c.colours[CM_LENS_WHITE] = {0.55f, 0.55f, 0.52f, 0.10f};
    c.colours[CM_RIM] = {0.45f, 0.45f, 0.44f, 0.45f};   // grey-white wheel paint (C9)
    c.colours[CM_PLATE] = {0.02f, 0.02f, 0.022f, 0.5f};
    c.colours[CM_PLATE_RIM] = {0.55f, 0.55f, 0.53f, 0.5f};
}

} // namespace

const CarReference& CarRef(CarModelId m) { return kRefs[static_cast<int>(m)]; }

CarBuild BuildCar(MeshBuilder& b, const CarParams& p, V3 pos, float yawDeg, const GroundFn& ground)
{
    const Shape s = MakeShape(p.model);
    CarBuild out;
    out.model = p.model;
    out.state = p.state;
    const bool wreck = p.state == CarState::Wreck, covered = p.state == CarState::Covered;
    out.hasWheels = !wreck;
    float defl[4] = {kDeflect, kDeflect, kDeflect, kDeflect};
    if (p.state == CarState::FlatTyre) defl[std::clamp(p.flatWheel, 0, 3)] = 0.62f * (s.R - s.rimR);
    float blockTop[4] = {0.414f, 0.414f, 0.414f, 0.414f};
    V3 blockPos[4];
    const Pose pose = PoseOnGround(s, pos, yawDeg, ground, defl, wreck, blockTop, blockPos);
    out.origin = pose.F.o;
    out.ax = pose.F.ax;
    out.ay = pose.F.ay;
    out.az = pose.F.az;
    for (int k = 0; k < 4; ++k) out.wheels[k] = pose.w[k];

    Ctx c(b, s, p, out);
    c.F = pose.F;
    Rng rng(static_cast<uint64_t>(p.seed * 16777216.0f) + 77u);
    ColoursFor(c, p, rng);
    c.seedPlastic = (0.1f + 0.8f * p.seed) / 16.0f;   // interior-material pattern slot 0, distinct per car
    // Recent driving through slush: a wreck carries only old dust, a snowed-in car last week's crust.
    c.spray = p.state == CarState::Wreck ? 0.45f : (p.state == CarState::SnowedIn ? 0.6f : rng.Range(0.55f, 1.0f));

    const uint32_t v0 = static_cast<uint32_t>(b.mesh().vertices.size());
    const uint32_t i0 = static_cast<uint32_t>(b.mesh().indices.size());
    out.firstVertex = v0;
    out.firstIndex = i0;
    const uint32_t savedFlags = b.flags, savedMat = b.material;
    const float savedSeed = b.seed;

    // Wheels and running gear first: the cover keeps them, it drops everything after.
    if (!wreck)
        for (int k = 0; k < 4; ++k) Wheel(c, out.wheels[k], out.ax, out.ay, k, true, k == p.flatWheel && p.state == CarState::FlatTyre ? 0.02f : 0.0f);
    RunningGear(c, !wreck);
    const uint32_t keepV = static_cast<uint32_t>(b.mesh().vertices.size()), keepI = static_cast<uint32_t>(b.mesh().indices.size());
    const size_t keepParts = out.parts.size();
    const size_t keepGaps = out.gaps.size();

    BuildBodyShell(c);
    BuildGlasshouse(c, wreck);
    c.colours[CM_GLASS] = {-1.0f, -1.0f, 1.0f, 1.0f};   // lamp lenses: clean (no window-edge dust)
    if (p.clearGlass) BuildInterior(c);   // behind dark glazing the cabin cannot be seen: no hidden triangles
    FrontAndRear(c);
    const uint32_t topI = static_cast<uint32_t>(b.mesh().indices.size());
    FinishVertices(c, v0, static_cast<uint32_t>(b.mesh().vertices.size()));
    // Measurements in the body frame.
    {
        const auto& V = b.mesh().vertices;
        float minX = 1e9f, maxX = -1e9f, maxZ = 0, maxY = -1e9f, footZ = 0;
        for (const CarPart& part : out.parts)
        {
            const bool body = part.name == "body_shell";
            const bool shellish = body || part.name == "glasshouse";
            for (uint32_t i = part.firstVertex; i < part.firstVertex + part.vertexCount; ++i)
            {
                const V3 l = pose.F.Inv({V[i].pos.x, V[i].pos.y, V[i].pos.z});
                if (part.name.rfind("tyre", 0) != 0 && part.name.rfind("wheel", 0) != 0 && part.name != "running_gear")
                {
                    minX = std::min(minX, l.x);
                    maxX = std::max(maxX, l.x);
                }
                if (body) maxZ = std::max(maxZ, std::fabs(l.z));
                if (shellish) maxY = std::max(maxY, l.y);
                footZ = std::max(footZ, std::fabs(l.z));
            }
        }
        out.length = maxX - minX;
        out.width = 2.0f * maxZ;
        out.height = maxY;
        out.footMinX = minX;
        out.footMaxX = maxX;
        out.footHalfZ = footZ;
        if (!wreck)
        {
            const V3 f = (out.wheels[0].centre + out.wheels[1].centre) * 0.5f, r = (out.wheels[2].centre + out.wheels[3].centre) * 0.5f;
            out.wheelbase = Dot(f - r, out.ax);
            out.trackFront = Dot(out.wheels[0].centre - out.wheels[1].centre, out.az);
            out.trackRear = Dot(out.wheels[2].centre - out.wheels[3].centre, out.az);
        }
    }
    TopHeightField(c, v0, keepI, topI, out);

    if (covered)
    {
        // Drop the body (the cover hides it): keep wheels and running gear only.
        b.mesh().vertices.resize(keepV);
        b.mesh().indices.resize(keepI);
        out.parts.resize(keepParts);
        out.gaps.resize(keepGaps);
        Cover(c, out);
    }
    if (wreck)
    {
        // Cinder blocks (two stacked 390 x 190 x 190 mm) and a plank under each sill jacking point.
        c.BeginPart("blocks");
        for (int k = 0; k < 4; ++k)
        {
            const V3 g = blockPos[k];
            const float sill = pose.F.P({pose.F.Inv(g).x, s.underY, pose.F.Inv(g).z}).y;
            const V3 ax = Normalize(V3{out.ax.x, 0, out.ax.z}), az = Normalize(V3{out.az.x, 0, out.az.z});
            b.material = MAT_CONCRETE;
            b.flags = VF_NO_SNOW;
            b.seed = Hash01(static_cast<uint64_t>(p.seed * 1e6f), static_cast<uint64_t>(k));
            b.OBox(g + V3{0, 0.095f, 0}, ax, {0, 1, 0}, az, {0.195f, 0.095f, 0.095f});
            b.OBox(g + V3{0.01f, 0.287f, 0}, Normalize(ax + az * 0.1f), {0, 1, 0}, Normalize(az - ax * 0.1f), {0.195f, 0.095f, 0.095f});
            const float top = 0.382f;
            const float ph = std::max(0.006f, 0.5f * (sill - (g.y + top)));
            b.material = MAT_RUST_METAL;
            b.OBox(g + V3{0, top + ph, 0}, ax, {0, 1, 0}, az, {0.22f, ph, 0.10f});
        }
        c.EndPart(true);
    }
    // Snow that follows the body (or the cover).
    const float depth = p.state == CarState::SnowedIn ? std::max(p.snowDepth, 0.12f) : p.snowDepth;
    SnowFromField(c, out, depth, p.state == CarState::SnowedIn, "snow");
    FinishVertices(c, v0, static_cast<uint32_t>(b.mesh().vertices.size()));

    out.vertexCount = static_cast<uint32_t>(b.mesh().vertices.size()) - v0;
    out.indexCount = static_cast<uint32_t>(b.mesh().indices.size()) - i0;
    b.flags = savedFlags;
    b.material = savedMat;
    b.seed = savedSeed;
    return out;
}

void BuildLooseWheel(MeshBuilder& b, CarModelId model, V3 pos, float yawDeg, float seed, const GroundFn& ground)
{
    const Shape s = MakeShape(model);
    CarBuild out;
    CarParams p;
    p.model = model;
    p.seed = seed;
    p.age = 0.9f;
    Ctx c(b, s, p, out);
    const float a = yawDeg * kDeg;
    // Frame: the wheel lies flat, its axle pointing up; body frame = identity rotated by yaw.
    c.F.o = pos;
    c.F.o.y = ground(pos.x, pos.z);
    c.F.ax = {std::cos(a), 0, -std::sin(a)};
    c.F.ay = {0, 1, 0};
    c.F.az = {std::sin(a), 0, std::cos(a)};
    Rng rng(static_cast<uint64_t>(seed * 1e6f));
    ColoursFor(c, p, rng);
    CarWheel w;
    w.centre = c.F.o + V3{0, 0.5f * s.tw + 0.002f, 0};
    w.axle = {0, 1, 0};
    w.radius = s.R;
    w.deflection = 0.0f;
    w.width = s.tw;
    w.contact = c.F.o;
    w.groundAtContact = c.F.o.y - 0.01f;   // lying flat: nothing to flatten
    const uint32_t v0 = static_cast<uint32_t>(b.mesh().vertices.size());
    const uint32_t f = b.flags, m = b.material;
    const float sd = b.seed;
    Wheel(c, w, c.F.ax, c.F.ax, 0, true, 0.0f);
    FinishVertices(c, v0, static_cast<uint32_t>(b.mesh().vertices.size()));
    b.flags = f;
    b.material = m;
    b.seed = sd;
}

} // namespace sw::geo

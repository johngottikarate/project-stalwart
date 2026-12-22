// block_roof.cpp - roofs and the floors people walk on (geometry). The shapes come from the fields in
// src/shared/roof_shared.h, which shaders/roof_floor.hlsli evaluates too, so the worn edge and the worn colour agree.
//
// Entrance steps (BuildPorchSteps). Each element (two steps and the landing) is one precast block whose cross-section
// is extruded along the step, one column every 4 cm. Every column has its own profile, worn by its own Footfall:
//   - the tread is dished by up to TREAD_DISH_MAX on the walked line;
//   - a bare nosing loses its arris to an elliptical chip whose depth is Footfall (and NosingImpact at the ends) times a
//     two-octave noise along the edge, so it stays crisp where nobody steps and breaks up irregularly where they do;
//   - a nosing with a cast-in L50x50 angle keeps a straight steel edge; the concrete under its vertical leg is spalled
//     back by rust jacking (everywhere, deeper on the walked line), and the tread behind its horizontal leg wears below
//     the steel, leaving the angle standing proud as on the I-515 reference.
#include "geometry/block_roof.h"
#include "shared/roof_shared.h"
#include <algorithm>
#include <array>
#include <map>
#include <cmath>

namespace sw::geo {
namespace {

constexpr float kColumn = 0.04f;   // extrusion step along the nosing (m)
constexpr float kLeg = 0.05f;      // L50x50x5 angle
constexpr float kLegT = 0.005f;
constexpr V3 kUp{0, 1, 0};

// Smooth value noise along the edge, 0..1, two octaves (13 cm and 5 cm features).
float EdgeNoise(float x, float seed, uint64_t salt)
{
    auto oct = [&](float f, uint64_t s) {
        float t = x / f;
        float i = std::floor(t), u = t - i;
        u = u * u * (3.0f - 2.0f * u);
        auto h = [&](float k) { return Hash01(HashU(static_cast<uint64_t>(seed * 16777216.0f), salt, s),
                                              static_cast<uint64_t>(static_cast<int64_t>(k) + (1ll << 40))); };
        return LerpF(h(i), h(i + 1.0f), u);
    };
    return Clamp(0.68f * oct(0.13f, 1) + 0.32f * oct(0.05f, 2), 0.0f, 1.0f);
}

struct ProfilePt
{
    float h, y;      // h: metres back from the nosing line (into the step), y: height
    bool crease;     // the normal breaks here (two vertices)
};

struct Element
{
    int k;
    float top, bottom, going, front; // front: nosing line's distance from base along `out`
    bool angle;
};

Element ElementOf(const PorchSteps& s, int k, uint32_t mask)
{
    Element e;
    e.k = k;
    e.top = s.rise * static_cast<float>(k + 1);
    e.bottom = -s.sink;   // every block stands on the ground (the part of its riser behind the block below is hidden)
    bool landing = k == s.risers - 1;
    e.going = landing ? s.landing : s.going;
    e.front = s.landing + s.going * static_cast<float>(s.risers - 1 - k);
    e.angle = (mask >> k) & 1u;
    return e;
}

float Dish(const PorchSteps& s, const Element& e, float across, float h)
{
    return TREAD_DISH_MAX * Footfall(across, s.halfWidth, std::max(h, 0.0f), e.going, s.traffic);
}

NosingWear WearOf(const PorchSteps& s, const Element& e, float across)
{
    NosingWear w;
    float foot = Footfall(across, s.halfWidth, 0.0f, e.going, s.traffic);
    float imp = NosingImpact(across, s.halfWidth);
    float n1 = EdgeNoise(across, s.seed, 100 + static_cast<uint64_t>(e.k));
    float n2 = EdgeNoise(across + 7.3f, s.seed, 200 + static_cast<uint64_t>(e.k));
    w.dish = Dish(s, e, across, 0.0f);
    if (e.angle)
    {   // rust jacking spalls the cover under the vertical leg everywhere; knocks deepen it on the walked line
        // in patches: where the noise is low the cover under the leg is all but whole (Profile shrinks the band)
        float patch = Clamp((n1 - 0.32f) / 0.5f, 0.0f, 1.0f);
        w.spall = kLegT + 0.001f + 0.016f * patch * patch * (0.45f + 0.55f * std::max(foot, imp));
        w.chip = 0.0f;
        w.round = 0.0f;
    }
    else
    {
        w.round = 0.003f + 0.010f * foot + 0.004f * imp;
        // capped so arris loss (chip + round) stays within 45 mm, under a third of the 150 mm riser (rooftest "chip")
        w.chip = std::min(0.028f, (0.002f + 0.024f * std::pow(n1, 1.6f)) * std::max(foot, 0.8f * imp) * (0.7f + 0.6f * n2));
    }
    return w;
}

// The cross-section of element e at `across`, from the riser's foot to the tread's back edge.
std::vector<ProfilePt> Profile(const PorchSteps& s, const Element& e, float across)
{
    const NosingWear w = WearOf(s, e, across);
    std::vector<ProfilePt> p;
    const float Y = e.top;
    float hTread0;
    if (e.angle)
    {
        float n2 = EdgeNoise(across + 3.1f, s.seed, 300 + static_cast<uint64_t>(e.k));
        float n1 = EdgeNoise(across, s.seed, 100 + static_cast<uint64_t>(e.k));
        float patch = Clamp((n1 - 0.32f) / 0.5f, 0.0f, 1.0f);
        float band = 0.003f + (0.02f + 0.035f * n2) * patch;   // spalled height below the leg: 3 mm where whole
        float yLeg = Y - kLeg;
        float yBreak = std::max(e.bottom + 0.01f, yLeg - band);
        p.push_back({0.0f, e.bottom, true});
        p.push_back({0.0f, yBreak, true});
        // the broken face runs steeply up into the cover (about 70 degrees), as concrete shears off a rusting bar,
        // so it never forms a ledge that holds snow or reads as a drawn line
        p.push_back({w.spall, yBreak + std::min(2.7f * w.spall, 0.7f * (yLeg - yBreak)), true});
        p.push_back({w.spall, yLeg, true});
        p.push_back({kLegT, yLeg, true});                // under the leg's end
        p.push_back({kLegT, Y - kLegT, true});           // behind the vertical leg
        p.push_back({kLeg, Y - kLegT, true});            // under the horizontal leg
        p.push_back({kLeg, Y - Dish(s, e, across, kLeg), true}); // the worn tread meets the steel's back edge
        hTread0 = kLeg;
    }
    else
    {
        // elliptical arris: radii chip + round, centred so the riser and the tread stay tangent
        float rx = w.chip * (0.8f + 0.4f * EdgeNoise(across, s.seed, 400 + static_cast<uint64_t>(e.k))) + w.round;
        float ry = w.chip * 1.1f + w.round;
        p.push_back({0.0f, e.bottom, true});
        p.push_back({0.0f, 0.5f * (e.bottom + Y - ry), false});
        const int arc = 5;
        for (int i = 0; i <= arc; ++i)
        {
            float phi = 0.5f * kPi * static_cast<float>(i) / static_cast<float>(arc);
            float h = rx - rx * std::cos(phi);
            float y = (Y - ry) + ry * std::sin(phi);
            p.push_back({h, y - Dish(s, e, across, h) * std::sin(phi), false});
        }
        hTread0 = rx;
    }
    // the tread: the same fractions of the going behind the arris in every column (one topology for the whole
    // element), finer near the nosing where the dish and the wear change fastest
    const float frac[] = {0.03f, 0.08f, 0.15f, 0.24f, 0.36f, 0.50f, 0.66f, 0.83f};
    for (float f : frac)
    {
        float h = hTread0 + (e.going - hTread0) * f;
        p.push_back({h, Y - Dish(s, e, across, h), false});
    }
    p.push_back({e.going, Y - Dish(s, e, across, e.going), true});
    return p;
}

// Ear clipping for the end faces (small simple polygons, counter-clockwise in (a, b)).
void Triangulate(const std::vector<float>& a, const std::vector<float>& b, std::vector<int>& tris)
{
    std::vector<int> idx(a.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<int>(i);
    double area = 0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        size_t j = (i + 1) % a.size();
        area += static_cast<double>(a[i]) * b[j] - static_cast<double>(a[j]) * b[i];
    }
    if (area < 0) std::reverse(idx.begin(), idx.end());
    auto cross = [&](int p, int q, int r) {
        return (a[q] - a[p]) * (b[r] - b[p]) - (b[q] - b[p]) * (a[r] - a[p]);
    };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 4096)
    {
        bool cut = false;
        for (size_t i = 0; i < idx.size(); ++i)
        {
            int p = idx[(i + idx.size() - 1) % idx.size()], q = idx[i], r = idx[(i + 1) % idx.size()];
            if (cross(p, q, r) <= 1e-9f) continue;
            bool inside = false;
            for (int t : idx)
            {
                if (t == p || t == q || t == r) continue;
                if (cross(p, q, t) >= 0 && cross(q, r, t) >= 0 && cross(r, p, t) >= 0) { inside = true; break; }
            }
            if (inside) continue;
            tris.insert(tris.end(), {p, q, r});
            idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
            break;
        }
        if (!cut) break;
    }
    if (idx.size() == 3) tris.insert(tris.end(), {idx[0], idx[1], idx[2]});
}

void EmitElement(MeshBuilder& b, const PorchSteps& s, const Element& e)
{
    const int cols = std::max(2, static_cast<int>(std::ceil(2.0f * s.halfWidth / kColumn)));
    std::vector<std::vector<ProfilePt>> prof(static_cast<size_t>(cols) + 1);
    std::vector<float> across(static_cast<size_t>(cols) + 1);
    for (int i = 0; i <= cols; ++i)
    {
        across[static_cast<size_t>(i)] = -s.halfWidth + 2.0f * s.halfWidth * static_cast<float>(i) / static_cast<float>(cols);
        prof[static_cast<size_t>(i)] = Profile(s, e, across[static_cast<size_t>(i)]);
    }
    auto P = [&](float a, float h, float y) { return s.base + s.right * a + s.out * (e.front - h) + kUp * y; };

    // Footfall attributes for the shader (roof_shared.h), carried in the panel fields.
    PanelMap pm;
    pm.origin = P(0.0f, 0.0f, e.top);
    pm.right = s.right;
    pm.up = -s.out;
    pm.normal = kUp;
    pm.w = s.halfWidth;
    pm.h = e.going;
    pm.wx0 = s.traffic;
    pm.wy0 = static_cast<float>(e.k);
    pm.wx1 = e.angle ? 1.0f : 0.0f;
    pm.wy1 = static_cast<float>(s.risers);
    b.panel = &pm;
    b.facade = false;
    b.material = MAT_TREAD;
    b.seed = std::fmod(s.seed + 0.137f * static_cast<float>(e.k + 1), 1.0f);

    // Every column of an element has the same profile topology, so neighbouring columns stitch point to point.
    for (int i = 0; i < cols; ++i)
    {
        const auto& p0 = prof[static_cast<size_t>(i)];
        const auto& p1 = prof[static_cast<size_t>(i) + 1];
        const float a0 = across[static_cast<size_t>(i)], a1 = across[static_cast<size_t>(i) + 1];
        auto arcs = [](const std::vector<ProfilePt>& p) {
            std::vector<float> t(p.size(), 0.0f);
            for (size_t j = 1; j < p.size(); ++j)
                t[j] = t[j - 1] + std::hypot(p[j].h - p[j - 1].h, p[j].y - p[j - 1].y);
            return t;
        };
        std::vector<float> t0 = arcs(p0), t1 = arcs(p1);
        // Outward normal of a profile segment (dh, dy): (-dy, dh) in (h, y), and h runs along -out, so
        // n = out * dy + up * dh. The profile runs from the riser's foot to the tread's back, so this faces outward.
        auto segN = [&](const std::vector<ProfilePt>& p, size_t j) {
            float dh = p[j + 1].h - p[j].h, dy = p[j + 1].y - p[j].y;
            return Normalize(s.out * dy + kUp * dh);
        };
        auto segT = [&](const std::vector<ProfilePt>& p, size_t j) {
            size_t k = std::min(j, p.size() - 2);
            return s.out * (p[k].h - p[k + 1].h) + kUp * (p[k + 1].y - p[k].y);
        };
        auto vtxN = [&](const std::vector<ProfilePt>& p, size_t j, bool upper) {
            if (j == 0) return segN(p, 0);
            if (j + 1 >= p.size()) return segN(p, p.size() - 2);
            if (p[j].crease) return upper ? segN(p, j) : segN(p, j - 1);
            return Normalize(segN(p, j - 1) + segN(p, j));
        };
        auto emit = [&](const std::vector<ProfilePt>& p, const std::vector<float>& t, size_t j, float a, bool upper) {
            V3 pos = P(a, p[j].h, p[j].y);
            V3 n = vtxN(p, j, upper);
            V3 B = Normalize(Cross(n, s.right));
            if (Dot(B, segT(p, j)) < 0) B = -B;
            return b.EmitUV(pos, n, s.right, B, a, t[j]);
        };
        const size_t n = std::min(p0.size(), p1.size()); // equal by construction (one topology per element)
        for (size_t j = 0; j + 1 < n; ++j)
        {
            uint32_t i00 = emit(p0, t0, j, a0, true), i10 = emit(p1, t1, j, a1, true);
            uint32_t i01 = emit(p0, t0, j + 1, a0, false), i11 = emit(p1, t1, j + 1, a1, false);
            V3 q00 = P(a0, p0[j].h, p0[j].y), q10 = P(a1, p1[j].h, p1[j].y);
            V3 q01 = P(a0, p0[j + 1].h, p0[j + 1].y), q11 = P(a1, p1[j + 1].h, p1[j + 1].y);
            V3 hint = Normalize(segN(p0, j) + segN(p1, j));
            b.Tri(i00, i10, i11, q00, q10, q11, hint);
            b.Tri(i00, i11, i01, q00, q11, q01, hint);
        }
    }

    // End faces: the section at either end, closed down to the bottom at the back.
    for (int side = 0; side < 2; ++side)
    {
        const auto& p = prof[side == 0 ? 0 : static_cast<size_t>(cols)];
        float a = side == 0 ? -s.halfWidth : s.halfWidth;
        V3 n = side == 0 ? -s.right : s.right;
        std::vector<float> ha, ya;
        for (const ProfilePt& q : p) { ha.push_back(q.h); ya.push_back(q.y); }
        ha.push_back(p.back().h);
        ya.push_back(e.bottom);
        std::vector<int> tris;
        Triangulate(ha, ya, tris);
        V3 T = side == 0 ? s.out : -s.out, Bv = kUp;
        std::vector<uint32_t> ids;
        for (size_t j = 0; j < ha.size(); ++j)
        {
            V3 pos = P(a, ha[j], ya[j]);
            ids.push_back(b.EmitUV(pos, n, T, Bv, Dot(pos - s.base, T), ya[j]));
        }
        for (size_t t = 0; t + 2 < tris.size(); t += 3)
        {
            int i0 = tris[t], i1 = tris[t + 1], i2 = tris[t + 2];
            b.Tri(ids[static_cast<size_t>(i0)], ids[static_cast<size_t>(i1)], ids[static_cast<size_t>(i2)],
                  P(a, ha[static_cast<size_t>(i0)], ya[static_cast<size_t>(i0)]),
                  P(a, ha[static_cast<size_t>(i1)], ya[static_cast<size_t>(i1)]),
                  P(a, ha[static_cast<size_t>(i2)], ya[static_cast<size_t>(i2)]), n);
        }
    }
    if (!e.angle) { b.panel = nullptr; return; }
    // The steel angle: an L extruded along the nosing, flush with the riser and the unworn tread plane. It stays
    // MAT_TREAD (kind 2) so the shader wears its paint from the same Footfall as the concrete beside it.
    pm.wx1 = 2.0f;
    b.seed = std::fmod(s.seed * 7.31f + 0.21f * static_cast<float>(e.k), 1.0f);
    const float Y = e.top;
    struct Seg { float h0, y0, h1, y1; };
    const Seg segs[] = {{0, Y - kLeg, 0, Y},          {0, Y, kLeg, Y},           {kLeg, Y, kLeg, Y - kLegT},
                        {kLeg, Y - kLegT, kLegT, Y - kLegT}, {kLegT, Y - kLegT, kLegT, Y - kLeg}, {kLegT, Y - kLeg, 0, Y - kLeg}};
    const float a0 = -s.halfWidth, a1 = s.halfWidth;
    for (const Seg& g : segs)
    {
        V3 q0 = P(a0, g.h0, g.y0), q1 = P(a0, g.h1, g.y1), q2 = P(a1, g.h1, g.y1), q3 = P(a1, g.h0, g.y0);
        // the L is traced so that (-dy, dh) faces out of the steel, as for the concrete profile
        V3 n = Normalize(s.out * (g.y1 - g.y0) + kUp * (g.h1 - g.h0));
        b.uvOrigin = P(a0, 0, 0);
        b.Quad(q0, q1, q2, q3, n);
    }
    for (int side = 0; side < 2; ++side)
    {
        float a = side == 0 ? a0 : a1;
        V3 n = side == 0 ? -s.right : s.right;
        b.Quad(P(a, 0, Y - kLeg), P(a, kLegT, Y - kLeg), P(a, kLegT, Y), P(a, 0, Y), n);
        b.Quad(P(a, kLegT, Y - kLegT), P(a, kLeg, Y - kLegT), P(a, kLeg, Y), P(a, kLegT, Y), n);
    }
    b.panel = nullptr;
}


// Cast cheek walls either side of the flight, as on the reference: a block beside the landing standing proud of it,
// sloping down along the flight to the foot; and a painted steel handrail on posts set into one cheek's top.
void BuildCheeksAndRail(MeshBuilder& b, const PorchSteps& s)
{
    const float reach = s.landing + s.going * static_cast<float>(s.risers - 1);   // front of the bottom step
    const float yLand = s.rise * static_cast<float>(s.risers) + s.cheekProud;
    const float yFoot = s.rise + 0.10f;
    auto P = [&](float a, float o, float y) { return s.base + s.right * a + s.out * o + kUp * y; };
    auto topAt = [&](float o) { return o <= s.landing ? yLand : LerpF(yLand, yFoot, (o - s.landing) / (reach - s.landing)); };
    b.material = MAT_CONCRETE;
    b.panel = nullptr;
    // Painted with the plinth (the reference): VF_FACADE with the band marker (shader_shared.h FACADE_BAND_MARK) puts
    // them on the plinth's own band path in ShadePanelScan: its scan and peeling paint, seeded crops along the band.
    const uint32_t flags0 = b.flags;
    const size_t cheekV0 = b.mesh().vertices.size();
    b.flags |= VF_FACADE;
    for (int side = 0; side < 2; ++side)
    {
        const float sg = side == 0 ? -1.0f : 1.0f;
        const float aIn = sg * s.halfWidth, aOut = sg * (s.halfWidth + s.cheek);
        b.seed = std::fmod(s.seed * 3.7f + 0.31f * static_cast<float>(side), 1.0f);
        // the side faces: a pentagon in (out, y), the wall end skipped (it stands against the tower)
        const float po[5] = {0.0f, reach, reach, s.landing, 0.0f};
        const float py[5] = {0.0f, 0.0f, yFoot, yLand, yLand};
        for (int f = 0; f < 2; ++f)
        {
            const float a = f == 0 ? aIn : aOut;
            const V3 n = s.right * (f == 0 ? -sg : sg);
            std::vector<uint32_t> ids;
            for (int j = 0; j < 5; ++j)
                ids.push_back(b.EmitUV(P(a, po[j], py[j]), n, s.out, kUp, po[j], py[j]));
            const int tri[9] = {0, 1, 2, 0, 2, 3, 0, 3, 4};
            for (int t = 0; t < 9; t += 3)
                b.Tri(ids[static_cast<size_t>(tri[t])], ids[static_cast<size_t>(tri[t + 1])], ids[static_cast<size_t>(tri[t + 2])],
                      P(a, po[tri[t]], py[tri[t]]), P(a, po[tri[t + 1]], py[tri[t + 1]]), P(a, po[tri[t + 2]], py[tri[t + 2]]), n);
        }
        // top (flat over the landing, then the slope), and the front end
        b.Quad(P(aIn, 0.0f, yLand), P(aOut, 0.0f, yLand), P(aOut, s.landing, yLand), P(aIn, s.landing, yLand), kUp);
        V3 slopeN = Normalize(s.out * (yLand - yFoot) + kUp * (reach - s.landing));
        b.Quad(P(aIn, s.landing, yLand), P(aOut, s.landing, yLand), P(aOut, reach, yFoot), P(aIn, reach, yFoot), slopeN);
        b.Quad(P(aIn, reach, 0.0f), P(aOut, reach, 0.0f), P(aOut, reach, yFoot), P(aIn, reach, yFoot), s.out);
    }
    b.flags = flags0;
    for (size_t i = cheekV0; i < b.mesh().vertices.size(); ++i)
    {
        b.mesh().vertices[i].panelSize = {FACADE_BAND_MARK, FACADE_BAND_MARK};
        b.mesh().vertices[i].panelPos = {0.0f, 0.0f};
    }

    // Handrail: a 42 mm pipe 0.9 m above the pitch line (SNiP 2.08.01-89: 0.9 m), level over the landing, on three
    // 32 mm posts set into the cheek top. MAT_TREAD kind 3 (roof_floor.hlsli TreadRail): one ochre enamel film over
    // rust, u along the pipe (panelPos.x, metres from its foot) and v round it, rubbed thin on top where hands slide.
    const float side = Hash01(static_cast<uint64_t>(s.seed * 16777216.0f), 91) < 0.5f ? -1.0f : 1.0f;
    const float a = side * (s.halfWidth + 0.5f * s.cheek);
    const float yRail = s.rise * static_cast<float>(s.risers) + 0.9f;
    auto railY = [&](float o) {
        if (o <= s.landing) return yRail;
        return yRail - (o - s.landing) * (s.rise / s.going);   // parallel to the pitch line
    };
    const float oFoot = reach - 0.12f, oTop = s.landing, oBack = 0.25f;
    const size_t v0 = b.mesh().vertices.size();
    b.material = MAT_TREAD;
    b.seed = std::fmod(s.seed * 5.3f, 1.0f);
    std::vector<V3> rail{P(a, oFoot + 0.02f, railY(oFoot) - 0.06f), P(a, oFoot, railY(oFoot)), P(a, oTop, railY(oTop)),
                         P(a, oBack, railY(oBack)), P(a, oBack - 0.02f, railY(oBack) - 0.06f)};
    b.Tube(rail, {0.021f, 0.021f, 0.021f, 0.021f, 0.021f}, 12, true, true);
    for (float o : {oFoot, oTop, oBack})
        b.Pole(P(a, o, topAt(o) - 0.05f), P(a, o, railY(o) - 0.015f), 0.016f, 0.016f, 10, false, false);
    std::vector<Vertex>& vs = b.mesh().vertices;
    for (size_t i = v0; i < vs.size(); ++i)
    {
        Vertex& v = vs[i];
        const float along = v.uv.y, round = v.uv.x;   // Tube and Pole emit (arc, length)
        v.uv = {along, round};
        v.panelPos = {along, 0.0f};
        v.panelSize = {1.0f, 1.0f};
        v.extra.y = 0.0f;
        v.windowRect = {0.0f, 0.0f, 3.0f, 1.0f};   // traffic 0 (no footfall, full snow), kind 3
    }
}
} // namespace

uint32_t PorchAngleMask(const PorchSteps& s)
{
    if (s.angleMask != 0) return s.angleMask;
    // The reference has angles on the middle nosings and a bare edge at the foot and the landing; a block keeps one
    // kind of precast step, so most steps below the landing carry one, decided per entrance.
    uint32_t m = 0;
    uint64_t key = static_cast<uint64_t>(s.seed * 16777216.0f);
    for (int k = 0; k + 1 < s.risers; ++k)
        if (Hash01(key, 77, static_cast<uint64_t>(k)) < 0.65f) m |= 1u << k;
    if (m == 0 && s.risers > 1) m = 1u << (s.risers - 2);
    return m;
}

NosingWear PorchNosingWear(const PorchSteps& s, int k, float across)
{
    return WearOf(s, ElementOf(s, k, PorchAngleMask(s)), across);
}

void BuildPorchSteps(MeshBuilder& b, const PorchSteps& s, V3* boxMin, V3* boxMax)
{
    const uint32_t mask = PorchAngleMask(s);
    for (int k = 0; k < s.risers; ++k) EmitElement(b, s, ElementOf(s, k, mask));
    if (s.cheek > 0.0f) BuildCheeksAndRail(b, s);
    b.material = MAT_CONCRETE;
    b.seed = 0;
    b.panel = nullptr;
    b.flags = 0;
    const float reach = s.landing + s.going * static_cast<float>(s.risers - 1);
    const float hw = s.halfWidth + std::max(s.cheek, 0.0f);
    V3 c[4] = {s.base + s.right * -hw, s.base + s.right * hw, s.base + s.right * -hw + s.out * reach,
               s.base + s.right * hw + s.out * reach};
    V3 mn = c[0], mx = c[0];
    for (V3 q : c) { mn = Min(mn, q); mx = Max(mx, q); }
    mx.y += s.rise * static_cast<float>(s.risers) + (s.cheek > 0.0f ? 0.9f : 0.0f);
    if (boxMin) *boxMin = mn;
    if (boxMax) *boxMax = mx;
}

// ------------------------------------------------------------------ the roof membrane and its snow
constexpr float kSumpR = 0.75f, kSumpDepth = 0.02f;

float RoofSumpDip(const RoofSite& r, float x, float z, float* slopeX, float* slopeZ)
{
    float dip = 0.0f, sx = 0.0f, sz = 0.0f;
    for (const RoofSite::Drain& d : r.drains)
    {
        const float dx = x - d.x, dz = z - d.z, dist = std::sqrt(dx * dx + dz * dz);
        if (dist >= kSumpR) continue;
        const float a = kPi * dist / kSumpR;
        const float here = kSumpDepth * (0.5f + 0.5f * std::cos(a));
        if (here <= dip) continue;
        dip = here;
        // height = r.y - dip: rises away from the funnel
        const float rise = dist > 1e-5f ? kSumpDepth * 0.5f * (kPi / kSumpR) * std::sin(a) / dist : 0.0f;
        sx = rise * dx;
        sz = rise * dz;
    }
    if (slopeX) *slopeX = sx;
    if (slopeZ) *slopeZ = sz;
    return dip;
}

// Drift lengths after the snow-load codes' drift geometry (SP 20.13330.2016 annex B, ASCE 7 7.7-7.8: drift width
// w = 4 hd, hd the drift height below the obstruction's): the lee of a room or stack e-folds over 3 h, the windward
// drift against the downwind parapet over 1.2 h. Over the upwind parapet the flow separates and reattaches a few
// parapet heights in: a small eddy drift at its foot, then a scoured band. Between, the open field keeps a wind-packed
// cover (exposure 0.3). Warm stacks melt a ring about 0.5-1 m round their base; the exit's walked line is trodden.
RoofSnowCauses RoofCausesAt(const RoofSite& r, float x, float z)
{
    RoofSnowCauses c;
    const V3 w = r.windLocal;
    float shelter = 0.0f, melt = 0.0f, wear = 0.0f;
    for (const RoofObstacle& o : r.obstacles)
    {
        const float cx = 0.5f * (o.x0 + o.x1), cz = 0.5f * (o.z0 + o.z1);
        const float hx = 0.5f * (o.x1 - o.x0), hz = 0.5f * (o.z1 - o.z0);
        const float px = x - cx, pz = z - cz;
        const float along = px * w.x + pz * w.z, cross = -px * w.z + pz * w.x;
        const float ha = hx * std::fabs(w.x) + hz * std::fabs(w.z), hc = hx * std::fabs(w.z) + hz * std::fabs(w.x);
        // the shoulder past the box's side: a smoothstep to nothing at 1.5x the old ramp (0.6 h, at least 0.5 m), flat
        // at both ends (no kink for the quadtree to chase) and compact: a Gaussian's tails (round 9a) spread a room's
        // shelter metres sideways, and 1.5x shelter cancels the upwind parapet's scour band
        const float sd = std::max(std::fabs(cross) - hc, 0.0f), sw = 1.5f * std::max(0.6f * o.h, 0.5f);
        const float side = RfSmooth(sw, 0.0f, sd);
        // The windward drift (0.7) against the upwind face, the lee drift (1) behind, e-folding over lengths floored at
        // 0.5 m / 1 m (a 0.2 m antenna plinth does not carve a 0.24 m drift the cover can't show). Across the box a
        // cubic Hermite meets both in value and slope: the profile is C1, so the membrane's refinement finds no kink
        // along the faces (diagonal to its lines, a kink cost a line every 5 cm).
        const float Ll = std::max(3.0f * o.h, 1.0f), Lw = std::max(1.2f * o.h, 0.5f);
        float t;
        if (along > ha) t = RfExp(-(along - ha) / Ll);
        else if (along < -ha) t = 0.7f * RfExp((along + ha) / Lw);
        else
        {
            const float span = 2.0f * ha, u = (along + ha) / std::max(span, 1e-4f), u2 = u * u, u3 = u2 * u;
            t = (2 * u3 - 3 * u2 + 1) * 0.7f + (u3 - 2 * u2 + u) * (0.7f / Lw) * span + (-2 * u3 + 3 * u2) * 1.0f +
                (u3 - u2) * (-1.0f / Ll) * span;
        }
        shelter = std::max(shelter, side * t);
        if (o.heat > 0.0f)
        {
            const float dx = std::max(std::fabs(px) - hx, 0.0f), dz = std::max(std::fabs(pz) - hz, 0.0f);
            // the melt ring: a flat-topped super-Gaussian exp(-(d / 0.5)^4 / 2) in the distance from the stack's face:
            // bare to ~0.3 m (0.97 at 0.25 m), 0.61 at 0.5 m, 0.08 at 0.75 m, gone by 1 m (the 0.5-1 m ring), smooth
            // everywhere so the quadtree needs no ring of tiny cells. A plain Gaussian (round 9a) never bared the base:
            // the stack's own lee drift (x2.8) covered what it left.
            const float q = (dx * dx + dz * dz) * (1.0f / (0.5f * 0.5f));
            melt = std::max(melt, o.heat * RfExp(-0.5f * q * q));
        }
    }
    for (const RoofSite::Walk& k : r.walks)
    {
        const float vx = k.bx - k.ax, vz = k.bz - k.az, l2 = std::max(vx * vx + vz * vz, 1e-6f);
        const float t = RfSat(((x - k.ax) * vx + (z - k.az) * vz) / l2);
        const float dx = x - (k.ax + vx * t), dz = z - (k.az + vz * t);
        wear = std::max(wear, 0.85f * RfExp(-(dx * dx + dz * dz) / (2.0f * 0.25f * 0.25f)));
    }
    c.bakedShelter = RfSat(shelter);
    c.keep = (1.0f - RfSat(melt)) * (1.0f - 0.9f * RfSat(wear));
    c.parapet = RoofParapetAt(x, z, r.x0, r.x1, r.z0, r.z1, w.x, w.z, r.parapetH);
    c.shelter = RfSat(std::max(c.parapet.shelter, c.bakedShelter));
    c.exposure = RfSat(0.3f + 0.9f * c.parapet.scour - 1.5f * c.shelter);
    c.melt = melt;
    c.wear = wear;
    c.relDepth = RoofRelDepth(c.parapet, c.bakedShelter, c.keep);
    return c;
}

namespace {

// The membrane is a restricted quadtree (von Herzen & Barr 1987; Pajarola 1998, the terrain meshes' RQT): 0.5 m root
// cells, each split in four where the shader's reconstruction (the parapet exact per pixel, the baked room / stack
// terms linear across the cell's two triangles) would miss the exact depth by more than kCellTol at any of nine inner
// points or the edge middles. Points under a room, stack or plinth are never seen and never split a cell. Neighbours
// are then balanced to at most 2:1, and a leaf with a split neighbour is fanned from its centre through the hanging
// middle, so the mesh has no T-junctions. The refinement stays local: a stack costs its own ring of small cells, not
// a line across the whole roof (the tensor grid of round 8 spent ~8k triangles a stack, rooftest).
constexpr int kDepth = 3;               // 0.5 m root cells split down to 0.0625 m
constexpr int kRoot = 1 << kDepth;      // lattice units across a root cell
// relative depth. The thirteen points track the mesh's true error closely (rooftest's dense read-back: tol 0.05 -> 0.049,
// 0.07 -> 0.075, 0.09 -> 0.103), so the tolerance sits under the visible bar, a quarter of the cover transition (0.11),
// with a 25 % margin instead of the line grid's threefold one
constexpr float kCellTol = 0.075f;

struct RoofQuadtree
{
    const RoofSite& r;
    int nx = 1, nz = 1;                 // root cells
    float ux = 0, uz = 0;               // one lattice unit (m)
    std::map<std::pair<int, int>, int> leaf;   // origin (lattice) -> size (lattice units)

    explicit RoofQuadtree(const RoofSite& site) : r(site)
    {
        nx = std::max(1, static_cast<int>(std::ceil((r.x1 - r.x0) / r.cell - 1e-3f)));
        nz = std::max(1, static_cast<int>(std::ceil((r.z1 - r.z0) / r.cell - 1e-3f)));
        ux = (r.x1 - r.x0) / static_cast<float>(nx * kRoot);
        uz = (r.z1 - r.z0) / static_cast<float>(nz * kRoot);
    }
    float X(float i) const { return r.x0 + i * ux; }
    float Z(float j) const { return r.z0 + j * uz; }
    // the leaf holding lattice cell (i, j): its size, 0 outside the roof
    int Find(int i, int j, int* oi = nullptr, int* oj = nullptr) const
    {
        if (i < 0 || j < 0 || i >= nx * kRoot || j >= nz * kRoot) return 0;
        for (int s = kRoot; s >= 1; s >>= 1)
        {
            const auto it = leaf.find({i - i % s, j - j % s});
            if (it != leaf.end() && it->second == s)
            {
                if (oi) *oi = it->first.first;
                if (oj) *oj = it->first.second;
                return s;
            }
        }
        return 0;
    }
    bool Hidden(float x, float z) const
    {
        for (const RoofObstacle& o : r.obstacles)
            if (x > o.x0 && x < o.x1 && z > o.z0 && z < o.z1) return true;
        return false;
    }
    bool NeedsSplit(int oi, int oj, int s) const
    {
        if (s <= 1) return false;
        const float xa = X(static_cast<float>(oi)), xb = X(static_cast<float>(oi + s));
        const float za = Z(static_cast<float>(oj)), zb = Z(static_cast<float>(oj + s));
        const RoofSnowCauses c00 = RoofCausesAt(r, xa, za), c10 = RoofCausesAt(r, xb, za);
        const RoofSnowCauses c01 = RoofCausesAt(r, xa, zb), c11 = RoofCausesAt(r, xb, zb);
        static const float uv[13][2] = {{0.25f, 0.25f}, {0.5f, 0.25f}, {0.75f, 0.25f}, {0.25f, 0.5f}, {0.5f, 0.5f},
                                        {0.75f, 0.5f}, {0.25f, 0.75f}, {0.5f, 0.75f}, {0.75f, 0.75f}, {0.5f, 0.0f},
                                        {1.0f, 0.5f}, {0.5f, 1.0f}, {0.0f, 0.5f}};
        const float h00 = RoofSumpDip(r, xa, za), h10 = RoofSumpDip(r, xb, za);
        const float h01 = RoofSumpDip(r, xa, zb), h11 = RoofSumpDip(r, xb, zb);
        for (const auto& q : uv)
        {
            const float u = q[0], v = q[1], x = LerpF(xa, xb, u), z = LerpF(za, zb, v);
            // the cell's two triangles, (00, 10, 01) and (10, 11, 01), as BuildRoofMembrane emits them
            auto lin = [&](float f00, float f10, float f01, float f11) {
                return u + v <= 1.0f ? f00 + u * (f10 - f00) + v * (f01 - f00)
                                     : f11 + (1.0f - u) * (f01 - f11) + (1.0f - v) * (f10 - f11);
            };
            // the sump's dish within 1 mm (a 0.5 m cell across it misses by 5 mm; rooftest holds the mesh to 1.5 mm)
            if (std::fabs(lin(h00, h10, h01, h11) - RoofSumpDip(r, x, z)) > 0.001f) return true;
            if (Hidden(x, z)) continue;
            const RoofSnowCauses c = RoofCausesAt(r, x, z);
            const float px = RoofRelDepth(c.parapet, lin(c00.bakedShelter, c10.bakedShelter, c01.bakedShelter, c11.bakedShelter),
                                          lin(c00.keep, c10.keep, c01.keep, c11.keep));
            if (std::fabs(px - c.relDepth) > kCellTol) return true;
        }
        return false;
    }
    void Split(int oi, int oj, int s)
    {
        leaf.erase({oi, oj});
        const int h = s / 2;
        for (int k = 0; k < 4; ++k) leaf[{oi + (k & 1) * h, oj + (k >> 1) * h}] = h;
    }
    void Build()
    {
        std::vector<std::array<int, 3>> todo;
        for (int j = 0; j < nz; ++j)
            for (int i = 0; i < nx; ++i) todo.push_back({i * kRoot, j * kRoot, kRoot});
        while (!todo.empty())
        {
            const auto [oi, oj, s] = todo.back();
            todo.pop_back();
            if (!NeedsSplit(oi, oj, s)) { leaf[{oi, oj}] = s; continue; }
            const int h = s / 2;
            for (int k = 0; k < 4; ++k) todo.push_back({oi + (k & 1) * h, oj + (k >> 1) * h, h});
        }
        // 2:1 balance: a neighbour more than twice a leaf's size is split until none is
        for (bool changed = true; changed;)
        {
            changed = false;
            std::vector<std::array<int, 3>> cur;
            for (const auto& [o, s] : leaf) cur.push_back({o.first, o.second, s});
            for (const auto& [oi, oj, s] : cur)
            {
                const int side[4][2] = {{oi - 1, oj}, {oi + s, oj}, {oi, oj - 1}, {oi, oj + s}};
                for (const auto& n : side)
                {
                    int ni = 0, nj = 0;
                    const int ns = Find(n[0], n[1], &ni, &nj);
                    if (ns > 2 * s) { Split(ni, nj, ns); changed = true; }
                }
            }
        }
    }
};

} // namespace

void RoofMembraneLeaves(const RoofSite& r, std::vector<RoofLeaf>& leaves)
{
    RoofQuadtree q(r);
    q.Build();
    leaves.clear();
    for (const auto& [o, s] : q.leaf)
        leaves.push_back({q.X(static_cast<float>(o.first)), q.Z(static_cast<float>(o.second)),
                          q.X(static_cast<float>(o.first + s)), q.Z(static_cast<float>(o.second + s))});
}

void BuildRoofMembrane(MeshBuilder& b, const RoofSite& r, bool fanHanging)
{
    b.material = MAT_ROOF;
    b.seed = r.seed;
    b.panel = nullptr;
    b.flags = 0;
    RoofQuadtree q(r);
    q.Build();
    std::map<std::pair<int, int>, uint32_t> ids;   // lattice point (doubled, so a centre is a lattice point) -> vertex
    auto vert = [&](int i2, int j2) {
        const auto it = ids.find({i2, j2});
        if (it != ids.end()) return it->second;
        const float x = q.X(0.5f * static_cast<float>(i2)), z = q.Z(0.5f * static_cast<float>(j2));
        float gx = 0.0f, gz = 0.0f;
        const float dip = RoofSumpDip(r, x, z, &gx, &gz);
        const V3 n = Normalize(V3{-gx, 1.0f, -gz});
        const V3 T = Normalize(V3{1, 0, 0} - n * n.x), B = Cross(T, n);
        const uint32_t id = b.EmitUV({x, r.y - dip, z}, n, T, B, x, z);
        const RoofSnowCauses c = RoofCausesAt(r, x, z);
        Vertex& v = b.mesh().vertices[id];
        // the smooth room / stack terms baked; the parapet's exact per pixel from the roof-local uv (x, z), the
        // roof's rect (windowRect), its wind (extra, constant so interpolation is exact) and height (panelSize.x)
        v.panelPos = {c.bakedShelter, c.keep};
        v.panelSize = {r.parapetH, 1.0f};
        v.windowRect = {r.x0, r.x1, r.z0, r.z1};
        v.extra = {r.windLocal.x, r.windLocal.z};
        ids[{i2, j2}] = id;
        return id;
    };
    auto tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
        const auto& vs = b.mesh().vertices;
        auto P = [&](uint32_t id) { return V3{vs[id].pos.x, vs[id].pos.y, vs[id].pos.z}; };
        b.Tri(ia, ib, ic, P(ia), P(ib), P(ic), b.xf.Dir(kUp));
    };
    for (const auto& [o, s] : q.leaf)
    {
        const int i = 2 * o.first, j = 2 * o.second, w = 2 * s, h = s;   // doubled lattice
        // a side's middle is a vertex when the neighbour across it is smaller (2:1 balance: only the middle can hang)
        const bool mid[4] = {q.Find(o.first, o.second - 1) > 0 && q.Find(o.first, o.second - 1) < s,
                             q.Find(o.first + s, o.second) > 0 && q.Find(o.first + s, o.second) < s,
                             q.Find(o.first, o.second + s) > 0 && q.Find(o.first, o.second + s) < s,
                             q.Find(o.first - 1, o.second) > 0 && q.Find(o.first - 1, o.second) < s};
        if (!fanHanging || !(mid[0] || mid[1] || mid[2] || mid[3]))
        {
            tri(vert(i, j), vert(i + w, j), vert(i, j + w));
            tri(vert(i + w, j), vert(i + w, j + w), vert(i, j + w));
            continue;
        }
        // counter-clockwise in (x, z) from the low corner, as the two-triangle cells wind
        std::vector<uint32_t> ring;
        ring.push_back(vert(i, j));
        if (mid[0]) ring.push_back(vert(i + h, j));
        ring.push_back(vert(i + w, j));
        if (mid[1]) ring.push_back(vert(i + w, j + h));
        ring.push_back(vert(i + w, j + w));
        if (mid[2]) ring.push_back(vert(i + h, j + w));
        ring.push_back(vert(i, j + w));
        if (mid[3]) ring.push_back(vert(i, j + h));
        const uint32_t c = vert(i + h, j + h);
        for (size_t k = 0; k < ring.size(); ++k) tri(c, ring[k], ring[(k + 1) % ring.size()]);
    }
    b.material = MAT_CONCRETE;
    b.seed = 0;
}

namespace {

// A MAT_ROOF vertex carrying the snow terms at roof-local (x, z), as the membrane's (BuildRoofMembrane).
// Where a detail point maps on the roof plane: the turned-up membrane unfolded flat, as the sheet was laid before it
// was dressed up the cant and the face. A point h above the membrane on a face whose outward (roof-side) direction is
// d maps to (x, z) - h d, so the scan runs on unbroken over the fold instead of streaking up a vertical face (uv =
// (x, z) is constant up it), and the shader's per-pixel parapet terms still read a roof-plane position.
struct RoofUV { float u, v; };
RoofUV RoofUnfold(const RoofSite& r, V3 p, V3 n)
{
    const float hl = std::sqrt(n.x * n.x + n.z * n.z);
    if (hl < 0.3f) return {p.x, p.z};   // laps and patches lie flat: their few millimetres need no unfolding
    const float h = p.y - r.y;
    return {p.x - h * n.x / hl, p.z - h * n.z / hl};
}

uint32_t RoofVert(MeshBuilder& b, const RoofSite& r, V3 p, V3 n, V3 T, V3 B)
{
    const RoofUV uv = RoofUnfold(r, p, n);
    p.y -= RoofSumpDip(r, p.x, p.z);   // details lie on the membrane, sump included
    const uint32_t id = b.EmitUV(p, n, T, B, uv.u, uv.v);
    const RoofSnowCauses c = RoofCausesAt(r, p.x, p.z);
    Vertex& v = b.mesh().vertices[id];
    v.panelPos = {c.bakedShelter, c.keep};
    v.panelSize = {r.parapetH, 1.0f};
    v.windowRect = {r.x0, r.x1, r.z0, r.z1};
    v.extra = {r.windLocal.x, r.windLocal.z};
    return id;
}

// A quad facing the side of `want` (up for the membrane's laps and patches, inward for the parapet's upstand).
void RoofQuad(MeshBuilder& b, const RoofSite& r, V3 p0, V3 p1, V3 p2, V3 p3, V3 want = {0, 1, 0})
{
    if (Dot(Cross(p1 - p0, p3 - p0), want) < 0.0f) { std::swap(p1, p3); }
    const V3 n = Normalize(Cross(p1 - p0, p3 - p0));
    // the tangent frame of the unfolded mapping: T = dP/du, B = dP/dv, solved on the triangle (p0, p1, p3)
    const RoofUV a0 = RoofUnfold(r, p0, n), a1 = RoofUnfold(r, p1, n), a3 = RoofUnfold(r, p3, n);
    const V3 e1 = p1 - p0, e2 = p3 - p0;
    const float du1 = a1.u - a0.u, dv1 = a1.v - a0.v, du2 = a3.u - a0.u, dv2 = a3.v - a0.v;
    const float det = du1 * dv2 - du2 * dv1;
    V3 T = Normalize(e1), B = Normalize(Cross(n, T));
    if (std::fabs(det) > 1e-8f)
    {
        const V3 tu = (e1 * dv2 - e2 * dv1) * (1.0f / det), tv = (e2 * du1 - e1 * du2) * (1.0f / det);
        T = Normalize(tu - n * Dot(n, tu));
        B = Cross(n, T);
        if (Dot(B, tv) < 0.0f) B = B * -1.0f;
    }
    const uint32_t i0 = RoofVert(b, r, p0, n, T, B), i1 = RoofVert(b, r, p1, n, T, B);
    const uint32_t i2 = RoofVert(b, r, p2, n, T, B), i3 = RoofVert(b, r, p3, n, T, B);
    b.Tri(i0, i1, i2, p0, p1, p2, n);
    b.Tri(i0, i2, i3, p0, p2, p3, n);
}

bool InObstacle(const RoofSite& r, float x0, float z0, float x1, float z1, float pad)
{
    for (const RoofObstacle& o : r.obstacles)
        if (x1 > o.x0 - pad && x0 < o.x1 + pad && z1 > o.z0 - pad && z0 < o.z1 + pad) return true;
    return false;
}

} // namespace

// The membrane's built-up detail, after the codes the 1970s roofs were laid to:
//   - ruberoid rolls 1000 mm wide (GOST 10923-93 3.2), laid along the block with 100 mm side laps and 150 mm end laps
//     (SP 17.13330.2017 5.1.24): the top roll's edge stands 3 mm proud with a bead of bitumen squeezed out of the lap;
//   - repair patches of newer felt, cut square, 3 mm proud with a bevelled edge;
//   - at the parapet a cant fillet with sides up to 100 mm (5.1.17), and the membrane turned 300 mm up the face (5.1.20)
//     under a metal pressure bar sealed along its top (5.1.21).
void RoofLedgeBox(MeshBuilder& b, V3 p, V3 q, V3 windLocal, bool joinX, bool joinZ)
{
    const V3 lo = Min(p, q), hi = Max(p, q);
    b.Box(lo, hi, F_PY);
    const float ex = joinX ? 1.0f : 0.0f, ez = joinZ ? 1.0f : 0.0f;
    PanelMap m;
    m.origin = {lo.x - ex, hi.y, lo.z - ez};
    m.right = {1, 0, 0};
    m.up = {0, 0, 1};
    m.normal = {0, 1, 0};
    m.w = hi.x - lo.x + 2.0f * ex;
    m.h = hi.z - lo.z + 2.0f * ez;
    m.wx0 = windLocal.x;
    m.wy0 = windLocal.z;
    const PanelMap* const old = b.panel;
    b.panel = &m;
    b.Rect({lo.x, hi.y, lo.z}, hi, {0, 1, 0});
    b.panel = old;
}

float LedgeSnowDepth(float facing, float height01, float cover, float melt, float snow, float nook)
{
    const float shelter = (0.6f + 0.35f * nook) * RfSat(facing);                               // the foot of a windward face
    const float exposure = 0.15f + 0.35f * RfSat(height01);                   // the wind grows with height
    const float shaded = 0.65f * (1.0f - RfSmooth(-0.6f, 0.2f, facing));      // the wall upwind takes the slanting fall
    const float rel = SnowDepthUnderCover(SnowDepthUnderCover(SnowDepthFromCauses(shelter, exposure, melt, 0.0f), shaded), cover);
    return rel * SNOW_FALL_DEPTH_M * RfSat(snow);
}

size_t BuildLedgeCap(MeshBuilder& b, const SnowLedge& l)
{
    constexpr float kLift = 0.001f, kTau = 6.2831853f;
    // Settled snow stands at most about 0.8 times as high as its ledge is deep before it slides off.
    const float lim = std::max(0.8f * l.depth, 1e-3f);
    const float crown = l.settled / std::sqrt(std::sqrt(1.0f + std::pow(l.settled / lim, 4.0f)));
    if (crown < 0.008f || l.width < 0.1f || l.depth < 0.03f) return 0;
    const uint64_t key = static_cast<uint64_t>(l.seed * 16777216.0f);
    const float p0 = kTau * Hash01(key, 1), p1 = kTau * Hash01(key, 2), p2 = kTau * Hash01(key, 3);
    const float round = std::min(0.5f * l.depth, std::max(0.6f * crown, 0.012f));   // reach of the blunt, rounded shoulder
    const float endRound = std::min(0.25f * l.width, 0.8f * crown + 0.01f);
    auto shoulder = [](float t) { t = 1.0f - RfSat(t); return std::sqrt(std::max(0.0f, 1.0f - t * t)); };

    std::vector<float> us, vs;   // along the ledge; from the wall out
    if (l.coarse) us = {0.0f, endRound, 0.5f * l.width, l.width - endRound, l.width};
    else
    {
        us = {0.0f, 0.12f * endRound, 0.45f * endRound, endRound,
              l.width - endRound, l.width - 0.45f * endRound, l.width - 0.12f * endRound, l.width};
        const float inner = l.width - 2.0f * endRound;
        const int n = std::max(1, static_cast<int>(std::lround(inner / (l.wander > 0.0f ? 0.12f : 0.3f))));
        for (int i = 1; i < n; ++i) us.push_back(endRound + inner * static_cast<float>(i) / static_cast<float>(n));
    }
    constexpr float kGapEdge = 0.06f;
    const bool gap = l.gap1 > l.gap0;
    if (gap)
        for (float g : {l.gap0 - kGapEdge, l.gap0, l.gap1, l.gap1 + kGapEdge})
            if (g > 0.0f && g < l.width) us.push_back(g);
    if (l.openBack) vs = l.coarse ? std::vector<float>{0.0f, 0.5f * l.depth} : std::vector<float>{0.0f, 0.15f * round, 0.5f * l.depth};
    else vs = {0.0f};
    if (!l.openBack || round < 0.49f * l.depth) vs.push_back(l.depth - round);
    if (!l.coarse)
    {
        if (!l.openBack) vs.push_back(l.depth - 0.45f * round);
        vs.push_back(l.depth - 0.12f * round);
        const float flat = l.depth - round;      // a canopy's open middle
        const int n = static_cast<int>(flat / 0.35f);
        for (int i = 1; i < n; ++i) vs.push_back(flat * static_cast<float>(i) / static_cast<float>(n));
    }
    vs.push_back(l.depth);
    auto tidy = [](std::vector<float>& x) {
        std::sort(x.begin(), x.end());
        std::vector<float> y{x.front()};
        for (float c : x)
            if (c - y.back() > 0.004f) y.push_back(c);
        y.back() = x.back();
        x = y;
    };
    tidy(us);
    tidy(vs);
    const bool tuck = l.over > 0.0f && !l.coarse && !l.openBack;
    if (tuck) vs.insert(vs.end(), {l.depth, l.depth});   // the lip's edge again (a crease), then back under it to the sill's face

    const float dome = 0.25f + 0.45f * RfSat(crown / 0.12f);
    auto height = [&](float u, float v) {
        float h = crown * shoulder((l.depth - v) / round) * shoulder(std::min(u, l.width - u) / endRound);
        if (l.openBack) h *= shoulder(v / round);
        else
        {
            h *= 1.0f - 0.2f * v / l.depth;      // slumped against the sash, thinner toward the drip edge
            if (l.wander <= 0.0f)                // a sill's mound: fullest near the middle, the deeper the rounder
            {
                const float t = std::pow(RfSat(u / l.width), 0.8f + 0.45f * Hash01(key, 4));
                h *= 1.0f - dome * (1.0f - std::pow(std::max(0.0f, std::sin(0.5f * kTau * t)), 0.7f));
            }
        }
        h *= 0.86f + 0.09f * std::sin(kTau * (u + 0.4f * v) / 0.93f + p0) + 0.05f * std::sin(kTau * (u - 0.7f * v) / 0.41f + p1);
        if (gap)
        {
            const float away = std::max(l.gap0 - u, u - l.gap1);
            h *= RfSmooth(0.0f, kGapEdge, away);
        }
        return h;
    };
    const size_t nu = us.size(), nv = vs.size();
    const int bites = l.wander > 0.0f ? 1 + static_cast<int>(Hash01(key, 5) * 1.999f) : 0;
    std::vector<V3> pos(nu * nv), nrm(nu * nv, V3{0, 0, 0});
    std::vector<float> hs(nu * nv), arc(nu * nv, 0.0f);   // arc: metres over the cap from the wall, so the scan never stretches
    const float wander = std::min(0.012f, 0.08f * l.depth);
    for (size_t i = 0; i < nu; ++i)
    {
        // The front edge wavers; a wide slab's wanders and has lost a bite or two, a deep sill's crown bulges past it.
        const float u0 = us[i];
        float in = wander * (0.5f + 0.5f * std::sin(kTau * u0 / 0.57f + p2));
        if (l.wander > 0.0f)
            in = l.wander * (0.5f + 0.3f * std::sin(kTau * u0 / 1.13f + p2) + 0.2f * std::sin(kTau * u0 / 0.37f + p0));
        for (int b1 = 0; b1 < bites; ++b1)
        {
            const uint64_t s = 10 + static_cast<uint64_t>(b1) * 3;
            const float at = l.width * (0.12f + 0.36f * Hash01(key, s) + 0.42f * static_cast<float>(b1)), r = 0.14f + 0.12f * Hash01(key, s + 1);
            in += (0.09f + 0.09f * Hash01(key, s + 2)) * (1.0f - RfSmooth(0.35f * r, r, std::fabs(u0 - at)));
        }
        const float lip = tuck ? l.over * RfSat(height(u0, 0.5f * l.depth) / crown) : 0.0f;
        if (lip > 0.0f) in *= 1.0f - RfSat(2.0f * lip / l.over);
        const float net = lip - in, pull = 1.0f + net / l.depth, below = std::max(net, 0.0f);
        for (size_t j = 0; j < nv; ++j)
        {
            const size_t k = i * nv + j;
            const bool under = tuck && j + 1 == nv;
            hs[k] = height(u0, vs[j]);
            float u = u0;
            if (l.wander > 0.0f)   // the ends wander too
            {
                const float side = 0.5f * l.width - u0, off = l.wander * (0.5f + 0.5f * std::sin(kTau * vs[j] / 0.71f + p1 + (side > 0 ? 0.0f : 2.0f)));
                u += off * side / (0.5f * l.width);
            }
            pos[k] = l.back + l.right * u + l.out * (under ? std::min(l.depth, l.depth * pull) : vs[j] * pull) + V3{0, under ? kLift - below : kLift + hs[k], 0};
            if (under) hs[k] = below;
            if (j > 0) arc[k] = arc[k - 1] + Length(pos[k] - pos[k - 1]);
        }
    }
    // Every triangle winds the same way over the grid; `up` says which way that is (the lip's underside faces down).
    const float up = Cross(l.out, l.right).y > 0.0f ? 1.0f : -1.0f;
    struct T3 { size_t a, b, c; };
    std::vector<T3> tris;
    for (size_t i = 0; i + 1 < nu; ++i)
        for (size_t j = 0; j + 1 < nv; ++j)
        {
            const size_t a = i * nv + j, c = a + 1, e = a + nv, f = e + 1;
            if (std::max({hs[a], hs[c], hs[e], hs[f]}) < 0.002f) continue;   // swept bare
            const bool diagAF = std::fabs(hs[a] - hs[f]) <= std::fabs(hs[c] - hs[e]);
            auto add = [&](size_t p, size_t q, size_t r) {
                if (Length(Cross(pos[q] - pos[p], pos[r] - pos[p])) > 2e-7f) tris.push_back({p, q, r});
            };
            if (diagAF) { add(a, c, f); add(a, f, e); }
            else { add(a, c, e); add(c, f, e); }
        }
    for (const T3& t : tris)
    {
        const V3 n = Cross(pos[t.b] - pos[t.a], pos[t.c] - pos[t.a]) * up;
        for (size_t k : {t.a, t.b, t.c}) nrm[k] += n;
    }
    const uint32_t mat = b.material, flags = b.flags;
    const float seed = b.seed;
    const PanelMap* const panel = b.panel;
    const bool facade = b.facade;
    b.material = MAT_SNOW;
    b.flags = 0;
    b.seed = l.seed;
    b.panel = nullptr;
    b.facade = false;
    std::vector<uint32_t> ids(nu * nv, ~0u);
    auto id = [&](size_t k) {
        if (ids[k] == ~0u)
        {
            const V3 n = Normalize(nrm[k]), t = Normalize(l.right - n * Dot(l.right, n));
            ids[k] = b.EmitUV(pos[k], n, t, Cross(n, t), us[k / nv], arc[k]);
            Vertex& vx = b.mesh().vertices[ids[k]];
            vx.panelPos = {0.0f, 1.0f};            // SnowBank: no road spray, far above any slush
            vx.panelSize = {l.width, l.depth};     // marks a cap on a ledge; a street bank's is zero
        }
        return ids[k];
    };
    for (const T3& t : tris)
    {
        const V3 n = Cross(pos[t.b] - pos[t.a], pos[t.c] - pos[t.a]) * up;
        const uint32_t ia = id(t.a), ib = id(t.b), ic = id(t.c);
        b.Tri(ia, ib, ic, pos[t.a], pos[t.b], pos[t.c], n);
    }
    b.material = mat;
    b.flags = flags;
    b.seed = seed;
    b.panel = panel;
    b.facade = facade;
    return tris.size();
}

void BuildRoofDetails(MeshBuilder& b, const RoofSite& r, bool splitBeads)
{
    b.material = MAT_ROOF;
    b.seed = r.seed;
    b.panel = nullptr;
    b.flags = 0;
    const float y = r.y;
    const uint64_t key = static_cast<uint64_t>(r.seed * 16777216.0f);
    // Lap beads in runs of up to a metre, every 0.125 m across a sump so they bend down into its dish with the
    // membrane, and halved where a straight run would miss the relative depth by over 0.03 (a stack's melt ring, a
    // walked line; the drift multiplies an error in the keep by up to 2.8): a 1 m run carried its snow straight across a bare ring as a white strip.
    auto runOk = [&](float xa, float xb, float z) {
        const RoofSnowCauses a = RoofCausesAt(r, xa, z), c = RoofCausesAt(r, xb, z);
        for (float t : {0.25f, 0.5f, 0.75f})
        {
            const RoofSnowCauses m = RoofCausesAt(r, LerpF(xa, xb, t), z);
            const float rel = RoofRelDepth(m.parapet, LerpF(a.bakedShelter, c.bakedShelter, t), LerpF(a.keep, c.keep, t));
            if (std::fabs(rel - m.relDepth) > 0.03f) return false;
        }
        return true;
    };
    auto acrossSump = [&](float xa, float xb, float z) {
        for (const RoofSite::Drain& d : r.drains)
            if (std::fabs(z - d.z) < kSumpR + 0.05f && xb > d.x - kSumpR && xa < d.x + kSumpR) return true;
        return false;
    };
    const float pitch = 0.9f;   // 1000 mm roll less the 100 mm side lap
    for (float z = r.z0 + 0.6f; z < r.z1 - 0.3f; z += pitch)
    {
        for (float x = r.x0, xe = x; x < r.x1 - 1e-3f; x = xe)
        {
            float run = acrossSump(x, x + 1.0f, z) ? 0.125f : 1.0f;
            while (splitBeads && run > 0.1f && !runOk(x, std::min(x + run, r.x1), z)) run *= 0.5f;
            xe = std::min(x + run, r.x1);
            const float hb = 0.003f, wl = 0.004f, wr = 0.022f;   // the proud edge, then the squeezed-out bead
            RoofQuad(b, r, {x, y, z - wl}, {xe, y, z - wl}, {xe, y + hb, z}, {x, y + hb, z});
            RoofQuad(b, r, {x, y + hb, z}, {xe, y + hb, z}, {xe, y + 0.0005f, z + wr}, {x, y + 0.0005f, z + wr});
        }
    }
    // Repair patches.
    const int patches = 2 + static_cast<int>(Hash01(key, 1) * 3.0f) + static_cast<int>((r.x1 - r.x0) / 25.0f);
    for (int k = 0; k < patches; ++k)
    {
        const float w = 0.6f + 1.2f * Hash01(key, 2, k), d = 0.5f + 0.9f * Hash01(key, 3, k);
        const float cx = LerpF(r.x0 + 1.0f, r.x1 - 1.0f - w, Hash01(key, 4, k));
        const float cz = LerpF(r.z0 + 1.0f, r.z1 - 1.0f - d, Hash01(key, 5, k));
        if (InObstacle(r, cx, cz, cx + w, cz + d, 0.3f)) continue;
        bool inSump = false;   // a flat patch would bridge the dish
        for (const RoofSite::Drain& dr : r.drains)
            inSump = inSump || (cx + w > dr.x - kSumpR - 0.1f && cx < dr.x + kSumpR + 0.1f && cz + d > dr.z - kSumpR - 0.1f &&
                                cz < dr.z + kSumpR + 0.1f);
        if (inSump) continue;
        const float h = 0.003f, e = 0.02f;
        const V3 a{cx, y, cz}, c{cx + w, y, cz + d};
        RoofQuad(b, r, {a.x + e, y + h, a.z + e}, {c.x - e, y + h, a.z + e}, {c.x - e, y + h, c.z - e}, {a.x + e, y + h, c.z - e});
        RoofQuad(b, r, {a.x, y, a.z}, {c.x, y, a.z}, {c.x - e, y + h, a.z + e}, {a.x + e, y + h, a.z + e});
        RoofQuad(b, r, {c.x, y, a.z}, {c.x, y, c.z}, {c.x - e, y + h, c.z - e}, {c.x - e, y + h, a.z + e});
        RoofQuad(b, r, {c.x, y, c.z}, {a.x, y, c.z}, {a.x + e, y + h, c.z - e}, {c.x - e, y + h, c.z - e});
        RoofQuad(b, r, {a.x, y, c.z}, {a.x, y, a.z}, {a.x + e, y + h, a.z + e}, {a.x + e, y + h, c.z - e});
    }
    // Parapet: cant, upstand, pressure bar and sealant on each inner face, segmented every metre.
    const float cant = 0.1f, up = 0.30f, off = 0.004f;
    struct Edge { V3 a, b, in; };
    const Edge edges[4] = {{{r.x0, y, r.z1}, {r.x0, y, r.z0}, {1, 0, 0}}, {{r.x1, y, r.z0}, {r.x1, y, r.z1}, {-1, 0, 0}},
                           {{r.x0, y, r.z0}, {r.x1, y, r.z0}, {0, 0, 1}}, {{r.x1, y, r.z1}, {r.x0, y, r.z1}, {0, 0, -1}}};
    for (const Edge& e : edges)
    {
        const float len = Length(e.b - e.a);
        const V3 t = (e.b - e.a) * (1.0f / len), in = e.in;
        // the cant and upstand stop short of the corners by the cant so the four edges mitre without overlap
        for (float s0 = 0.0f; s0 < len - 1e-3f; s0 += 1.0f)
        {
            const float s1 = std::min(s0 + 1.0f, len);
            const V3 p0 = e.a + t * s0, p1 = e.a + t * s1;
            const float c0 = s0 < cant ? s0 : cant, c1 = len - s1 < cant ? len - s1 : cant;
            RoofQuad(b, r, p0 + in * off + V3{0, cant, 0}, p1 + in * off + V3{0, cant, 0},
                     p1 + in * (cant + off) - t * (cant - c1), p0 + in * (cant + off) + t * (cant - c0), in + kUp);
            RoofQuad(b, r, p0 + in * off + V3{0, up, 0}, p1 + in * off + V3{0, up, 0}, p1 + in * off + V3{0, cant, 0},
                     p0 + in * off + V3{0, cant, 0}, in);
        }
        b.material = MAT_RUST_METAL;
        const V3 lo = e.a + in * off + V3{0, up - 0.045f, 0}, hi = e.b + in * (off + 0.004f) + V3{0, up - 0.005f, 0};
        b.Box(Min(lo, hi), Max(lo, hi));
        b.material = MAT_SEALANT;
        const V3 slo = e.a + in * off + V3{0, up - 0.005f, 0}, shi = e.b + in * (off + 0.008f) + V3{0, up + 0.006f, 0};
        b.Box(Min(slo, shi), Max(slo, shi));
        b.material = MAT_ROOF;
    }
    // Aprons round the stacks and the machine room (SP 17.13330.2017 5.1.19-5.1.20: the membrane is turned up every
    // penetration and wall on a cant and clamped): a 50 mm cant, 250 mm up the face, a galvanised clamp band and a
    // sealant bead. At the room's door the apron stops for the raised threshold (block_gen.cpp).
    for (const RoofObstacle& o : r.obstacles)
    {
        if (o.h < 0.5f) continue;   // antenna plinths: the membrane simply butts them
        const float oc = 0.05f, ou = 0.25f;
        const Edge faces[4] = {{{o.x0, y, o.z0}, {o.x1, y, o.z0}, {0, 0, -1}}, {{o.x1, y, o.z0}, {o.x1, y, o.z1}, {1, 0, 0}},
                               {{o.x1, y, o.z1}, {o.x0, y, o.z1}, {0, 0, 1}}, {{o.x0, y, o.z1}, {o.x0, y, o.z0}, {-1, 0, 0}}};
        for (int fi = 0; fi < 4; ++fi)
        {
            const Edge& e = faces[fi];
            const float len = Length(e.b - e.a);
            const V3 t = (e.b - e.a) * (1.0f / len), out = e.in;
            // the spans along this face the apron covers (the +z face of a room skips its door)
            std::vector<std::pair<float, float>> spans{{0.0f, len}};
            if (fi == 2 && o.doorU1 > o.doorU0)
            {
                const float s0 = o.x1 - o.doorU1, s1 = o.x1 - o.doorU0;   // this face runs from x1 to x0
                spans = {{0.0f, std::max(s0, 0.0f)}, {std::min(s1, len), len}};
            }
            for (const auto& [sa, sb] : spans)
            {
                if (sb - sa < 0.02f) continue;
                for (float s0 = sa; s0 < sb - 1e-3f; s0 += 1.0f)
                {
                    const float s1 = std::min(s0 + 1.0f, sb);
                    const V3 p0 = e.a + t * s0, p1 = e.a + t * s1;
                    RoofQuad(b, r, p0 + out * off + V3{0, oc, 0}, p1 + out * off + V3{0, oc, 0}, p1 + out * (oc + off),
                             p0 + out * (oc + off), out + kUp);
                    RoofQuad(b, r, p0 + out * off + V3{0, ou, 0}, p1 + out * off + V3{0, ou, 0}, p1 + out * off + V3{0, oc, 0},
                             p0 + out * off + V3{0, oc, 0}, out);
                }
                const V3 pa = e.a + t * sa, pb = e.a + t * sb;
                b.material = MAT_RUST_METAL;
                const V3 lo = pa + out * off + V3{0, ou - 0.04f, 0}, hi = pb + out * (off + 0.003f) + V3{0, ou - 0.005f, 0};
                b.Box(Min(lo, hi), Max(lo, hi));
                b.material = MAT_SEALANT;
                const V3 slo = pa + out * off + V3{0, ou - 0.005f, 0}, shi = pb + out * (off + 0.007f) + V3{0, ou + 0.005f, 0};
                b.Box(Min(slo, shi), Max(slo, shi));
                b.material = MAT_ROOF;
            }
        }
    }
    b.material = MAT_CONCRETE;
    b.seed = 0;
}

// A cast-iron funnel as fitted to Soviet bitumen roofs: a clamping ring that squeezes the membrane's lap onto the
// bowl, and a ribbed dome grate against leaves and snow (cast-iron domes run 0.28-0.32 m across, 0.11-0.12 m high:
// Zurn P100 dome 12.5 x 4.25 in, Josam 21508 dome 4.6 in high on a 15.25 in body). The throat under the dome is dark.
void BuildRoofDrains(MeshBuilder& b, const RoofSite& r)
{
    b.panel = nullptr;
    b.flags = 0;
    for (size_t k = 0; k < r.drains.size(); ++k)
    {
        const RoofSite::Drain& d = r.drains[k];
        const float y0 = r.y - kSumpDepth;   // the sump's bottom
        b.seed = Hash01(static_cast<uint64_t>(r.seed * 16777216.0f), 7, static_cast<int>(k));
        b.material = MAT_RUST_METAL;
        b.Pole({d.x, y0 - 0.006f, d.z}, {d.x, y0 + 0.014f, d.z}, 0.19f, 0.185f, 20, false, true);   // clamping ring
        b.material = MAT_SEALANT;
        b.Pole({d.x, y0 + 0.014f, d.z}, {d.x, y0 + 0.016f, d.z}, 0.115f, 0.115f, 16, false, true);  // the dark throat
        b.material = MAT_RUST_METAL;
        const float R = 0.14f, Hd = 0.105f, rib = 0.009f;
        for (int i = 0; i < 10; ++i)   // ten ribs, quarter-ellipses from the ring to the crown
        {
            const float ang = 2.0f * kPi * static_cast<float>(i) / 10.0f, c = std::cos(ang), sn = std::sin(ang);
            std::vector<V3> pts;
            for (float a : {0.0f, 0.35f, 0.75f, 1.15f, 1.45f})
                pts.push_back({d.x + R * std::cos(a) * c, y0 + 0.014f + Hd * std::sin(a), d.z + R * std::cos(a) * sn});
            b.Tube(pts, std::vector<float>(pts.size(), rib), 5, false, false);
        }
        std::vector<V3> hoop;   // the hoop that ties the ribs halfway up
        for (int i = 0; i <= 20; ++i)
        {
            const float ang = 2.0f * kPi * static_cast<float>(i) / 20.0f;
            hoop.push_back({d.x + R * std::cos(0.75f) * std::cos(ang), y0 + 0.014f + Hd * std::sin(0.75f),
                            d.z + R * std::cos(0.75f) * std::sin(ang)});
        }
        b.Tube(hoop, std::vector<float>(hoop.size(), 0.007f), 5, false, false);
        b.Pole({d.x, y0 + 0.014f + Hd - 0.008f, d.z}, {d.x, y0 + 0.014f + Hd + 0.006f, d.z}, 0.035f, 0.03f, 12, true, true);   // crown
    }
    b.material = MAT_CONCRETE;
    b.seed = 0;
}

} // namespace sw::geo

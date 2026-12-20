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
        const float side = RfSat(1.0f - (std::fabs(cross) - hc) / std::max(0.6f * o.h, 0.2f));
        // continuous everywhere: the windward drift (0.7) against the upwind face, the lee drift (1) behind, and a
        // blend between alongside the box, so the grid interpolates it without stair edges
        float t;
        if (along > ha) t = RfExp(-(along - ha) / (3.0f * o.h));
        else if (along < -ha) t = 0.7f * RfExp((along + ha) / (1.2f * o.h));
        else t = 0.7f + 0.3f * RfSmooth(-ha, ha, along);
        shelter = std::max(shelter, side * t);
        if (o.heat > 0.0f)
        {
            const float dx = std::max(std::fabs(px) - hx, 0.0f), dz = std::max(std::fabs(pz) - hz, 0.0f);
            melt = std::max(melt, o.heat * RfSmooth(0.75f, 0.25f, std::sqrt(dx * dx + dz * dz)));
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

// One direction's lines over [a0, a1]: the uniform cell, then split where interpolating the baked terms across an
// interval would miss the exact depth by more than tol at its middle, sampled along the other direction over
// [o0, o1]. The parapet's terms are exact per pixel and never need a line.
void RefineLines(const RoofSite& r, bool alongX, float a0, float a1, float o0, float o1, float tol, float minCell,
                 std::vector<float>& lines)
{
    const int n = std::max(1, static_cast<int>(std::ceil((a1 - a0) / r.cell - 1e-3f)));
    lines.clear();
    for (int i = 0; i <= n; ++i) lines.push_back(LerpF(a0, a1, static_cast<float>(i) / static_cast<float>(n)));
    const int samples = std::max(2, static_cast<int>((o1 - o0) / 0.2f));
    auto at = [&](float a, float o) { return alongX ? RoofCausesAt(r, a, o) : RoofCausesAt(r, o, a); };
    for (int pass = 0; pass < 4; ++pass)
    {
        std::vector<float> out{lines[0]};
        bool split = false;
        for (size_t k = 0; k + 1 < lines.size(); ++k)
        {
            const float la = lines[k], lb = lines[k + 1], lm = 0.5f * (la + lb);
            bool need = false;
            for (int s = 0; s <= samples && !need && lb - la > 2.0f * minCell; ++s)
            {
                const float o = LerpF(o0, o1, static_cast<float>(s) / static_cast<float>(samples));
                const RoofSnowCauses ca = at(la, o), cb = at(lb, o), cm = at(lm, o);
                const float px = RoofRelDepth(cm.parapet, 0.5f * (ca.bakedShelter + cb.bakedShelter), 0.5f * (ca.keep + cb.keep));
                need = std::fabs(px - cm.relDepth) > tol;
            }
            if (need) { out.push_back(lm); split = true; }
            out.push_back(lb);
        }
        lines.swap(out);
        if (!split) break;
    }
}

// tol: a quarter of the cover transition in relative depth is 0.11 at the scene's snow 0.35 (SnowCoverFromDepth: 1.2-5 cm over
// 0.0875 m a unit); refining to 0.05 at the interval middles misses it elsewhere (rooftest 0.23), 0.03 holds (0.075).
constexpr float kLineTol = 0.03f, kMinCell = 0.05f, kTile = 3.0f;

} // namespace

void RoofMembraneTiles(const RoofSite& r, std::vector<RoofTile>& tiles)
{
    std::vector<float> xs;
    RefineLines(r, true, r.x0, r.x1, r.z0, r.z1, kLineTol, kMinCell, xs);
    tiles.clear();
    size_t k = 0;
    while (k + 1 < xs.size())
    {
        RoofTile t;
        t.xs.push_back(xs[k]);
        while (k + 1 < xs.size() && (t.xs.size() < 2 || xs[k + 1] - t.xs.front() <= kTile + 1e-3f)) t.xs.push_back(xs[++k]);
        RefineLines(r, false, r.z0, r.z1, t.xs.front(), t.xs.back(), kLineTol, kMinCell, t.zs);
        tiles.push_back(std::move(t));
    }
}

void BuildRoofMembrane(MeshBuilder& b, const RoofSite& r, bool zipSeams)
{
    b.material = MAT_ROOF;
    b.seed = r.seed;
    b.panel = nullptr;
    b.flags = 0;
    std::vector<RoofTile> tiles;
    RoofMembraneTiles(r, tiles);
    auto vert = [&](float x, float z) {
        const uint32_t id = b.EmitUV({x, r.y, z}, kUp, {1, 0, 0}, {0, 0, 1}, x, z);
        const RoofSnowCauses c = RoofCausesAt(r, x, z);
        Vertex& v = b.mesh().vertices[id];
        // the smooth room / stack terms baked; the parapet's exact per pixel from the roof-local uv (x, z), the
        // roof's rect (windowRect), its wind (extra, constant so interpolation is exact) and height (panelSize.x)
        v.panelPos = {c.bakedShelter, c.keep};
        v.panelSize = {r.parapetH, 1.0f};
        v.windowRect = {r.x0, r.x1, r.z0, r.z1};
        v.extra = {r.windLocal.x, r.windLocal.z};
        return id;
    };
    auto tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
        const auto& vs = b.mesh().vertices;
        auto P = [&](uint32_t id) { return V3{vs[id].pos.x, vs[id].pos.y, vs[id].pos.z}; };
        b.Tri(ia, ib, ic, P(ia), P(ib), P(ic), b.xf.Dir(kUp));
    };
    // Each tile's columns on its own rows; its last column is a zipper between its rows and the union of its rows and
    // the next tile's, which is what the next tile's first column uses too: no T-junctions anywhere.
    std::vector<uint32_t> seam;   // the shared column's vertices (union rows), from the previous tile
    std::vector<float> seamZ;
    for (size_t t = 0; t < tiles.size(); ++t)
    {
        const RoofTile& T = tiles[t];
        const std::vector<float>& zs = T.zs;
        const size_t nx = T.xs.size() - 1, nz = zs.size() - 1;
        std::vector<float> rightZ = zs;
        if (t + 1 < tiles.size() && zipSeams)
        {
            rightZ.insert(rightZ.end(), tiles[t + 1].zs.begin(), tiles[t + 1].zs.end());
            std::sort(rightZ.begin(), rightZ.end());
            rightZ.erase(std::unique(rightZ.begin(), rightZ.end(), [](float a, float c) { return std::fabs(a - c) < 1e-4f; }),
                         rightZ.end());
        }
        // columns 0..nx-1 on this tile's rows (column 0 is the seam from the previous tile when there is one)
        std::vector<std::vector<uint32_t>> col(nx + 1);
        std::vector<std::vector<float>> colZ(nx + 1);
        for (size_t i = 0; i <= nx; ++i)
        {
            if (i == 0 && !seam.empty() && zipSeams) { col[0] = seam; colZ[0] = seamZ; continue; }
            colZ[i] = i == nx ? rightZ : zs;
            for (float z : colZ[i]) col[i].push_back(vert(T.xs[i], z));
        }
        for (size_t i = 0; i < nx; ++i)
        {
            // zipper between two columns' sorted rows (identical rows give the plain grid's two triangles a cell)
            const auto &A = col[i], &B = col[i + 1];
            const auto &za = colZ[i], &zb = colZ[i + 1];
            size_t a = 0, c = 0;
            while (a + 1 < A.size() || c + 1 < B.size())
            {
                const bool stepA = c + 1 >= B.size() || (a + 1 < A.size() && za[a + 1] <= zb[c + 1] + 1e-5f);
                if (stepA) { tri(A[a], B[c], A[a + 1]); ++a; }
                else { tri(A[a], B[c], B[c + 1]); ++c; }
            }
        }
        seam = col[nx];
        seamZ = colZ[nx];
        (void)nz;
    }
    b.material = MAT_CONCRETE;
    b.seed = 0;
}

namespace {

// A MAT_ROOF vertex carrying the snow terms at roof-local (x, z), as the membrane's (BuildRoofMembrane).
uint32_t RoofVert(MeshBuilder& b, const RoofSite& r, V3 p, V3 n, V3 T, V3 B)
{
    const uint32_t id = b.EmitUV(p, n, T, B, p.x, p.z);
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
    const V3 T = Normalize(p1 - p0), B = Normalize(Cross(n, T));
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
void BuildRoofDetails(MeshBuilder& b, const RoofSite& r)
{
    b.material = MAT_ROOF;
    b.seed = r.seed;
    b.panel = nullptr;
    b.flags = 0;
    const float y = r.y;
    const uint64_t key = static_cast<uint64_t>(r.seed * 16777216.0f);
    // Lap beads, segmented every metre so the baked room and stack terms follow them.
    const float pitch = 0.9f;   // 1000 mm roll less the 100 mm side lap
    for (float z = r.z0 + 0.6f; z < r.z1 - 0.3f; z += pitch)
    {
        for (float x = r.x0; x < r.x1 - 1e-3f; x += 1.0f)
        {
            const float xe = std::min(x + 1.0f, r.x1);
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
    b.material = MAT_CONCRETE;
    b.seed = 0;
}

} // namespace sw::geo

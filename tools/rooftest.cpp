// rooftest.cpp - focused test for roofs and walked floors (src/shared/roof_shared.h, src/geometry/block_roof.cpp).
//
// Checks (each also run against a deliberately broken input, which must fail: the mutation self-check):
//   footfall      Footfall stays in 0..1, is symmetric about the door axis, peaks on the axis at the nosing, falls
//                 monotonically away from the axis, and is zero past the step's ends and behind its going.
//   snow_keep     TreadSnowKeep keeps under 30 % of the cover on the walked line and over 95 % at the step ends.
//   winding       every porch triangle faces the way its vertex normals say (non-degenerate, as geomtest wants).
//   footprint     the porch (flight, cheeks, rail) stays inside the 2.5 m x 1.7 m footprint block_gen records as
//                 a solid, and below the rail's 0.9 m over the landing.
//   dish          no tread point sinks more than TREAD_DISH_MAX below its tread plane, and the deepest point of a
//                 tread lies within 0.4 m of the door axis (wear follows the walked line).
//   chip          a bare nosing loses at most 45 mm of arris, and loses more on the walked line than 0.3 m from the
//                 ends on average (the cause, not a uniform bevel).
//   angle_proud   on the walked line the concrete behind an angle's horizontal leg is worn below the steel's top.
//   ledge_cap     a snow cap (sill, rail, canopy) stays on its ledge: no vertex behind the sash's face or past the drip
//                 edge, every open edge comes down to the ledge (none floats), a swept span is bare, faces point up or out.
//   ledge_causes  depth on a ledge: more on a windward wall than in the lee, less higher up, over a warm window and under
//                 a slab, nothing under full cover; no fall, no cap.
//   deterministic two builds of the same porch are bit-identical.
#include "geometry/block_roof.h"
#include "shared/roof_shared.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace sw;
using namespace sw::geo;

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok) { ++g_fail; std::printf("  FAIL %s\n", what.c_str()); }
}

// Evaluates the check before reading `why` (argument order is unspecified).
#define CHECKW(expr, label) do { why.clear(); bool ok_ = (expr); Check(ok_, std::string(label) + why); } while (0)

// A cap on its ledge. Empty string: fine. `back`, `right`, `out` are the ledge's; the mesh holds only the cap.
std::string LedgeCapFault(const Mesh& m, const SnowLedge& l)
{
    if (m.indices.empty()) return "no cap";
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    auto P = [&](uint32_t i) { const auto& p = m.vertices[i].pos; return V3{p.x, p.y, p.z} - l.back; };
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        const uint32_t v[3] = {m.indices[t], m.indices[t + 1], m.indices[t + 2]};
        const V3 n = Cross(P(v[1]) - P(v[0]), P(v[2]) - P(v[0]));
        for (int k = 0; k < 3; ++k)
        {
            const auto& vn = m.vertices[v[k]].normal;
            if (Dot(n, V3{vn.x, vn.y, vn.z}) < 0) return "a triangle faces into the snow";
            ++edges[{std::min(v[k], v[(k + 1) % 3]), std::max(v[k], v[(k + 1) % 3])}];
        }
    }
    for (uint32_t i = 0; i < m.vertices.size(); ++i)
    {
        const V3 p = P(i);
        const float u = Dot(p, l.right), v = Dot(p, l.out);
        if (v < -1e-4f) return "it pierces the sash";
        if (v > l.depth + l.over + 1e-4f || u < -1e-4f || u > l.width + 1e-4f) return "it hangs past the ledge";
        if (p.y < (v > l.depth - 1e-4f ? -l.over : 0.0f)) return "it sinks into the ledge";
        if (l.gap1 > l.gap0 && u > l.gap0 + 0.01f && u < l.gap1 - 0.01f && p.y > 0.004f) return "snow in the swept span";
    }
    for (const auto& [e, n] : edges)
    {
        if (n != 1) continue;
        const V3 a = P(e.first), c = P(e.second);
        const bool atWall = !l.openBack && Dot(a, l.out) < 1e-3f && Dot(c, l.out) < 1e-3f;
        if (!atWall && std::max(a.y, c.y) > 0.004f) return "an open edge floats";
    }
    return "";
}

using LedgeFn = std::function<float(float, float, float, float, float)>;
bool LedgeCausesOk(const LedgeFn& d)
{
    const float base = d(0.7f, 0.3f, 0, 0, 0.35f);
    return base > 0.05f && d(-0.7f, 0.3f, 0, 0, 0.35f) < 0.5f * base && d(0.7f, 0.9f, 0, 0, 0.35f) < base &&
           d(0.7f, 0.3f, 0, 0.5f, 0.35f) < 0.6f * base && d(0.7f, 0.3f, 0.5f, 0, 0.35f) < 0.6f * base &&
           d(0.7f, 0.3f, 1, 0, 0.35f) == 0.0f && d(0.7f, 0.3f, 0, 0, 0) == 0.0f;
}

// Snow from its causes: each cause moves depth the way it should and nothing else does. A depth function whose
// open-ground value is not 1, that a cause moves the wrong way, or that goes negative fails; cover must rise with depth
// from bare under a few millimetres to full by 5 cm, and coarser grain must hide the surface sooner.
using DepthFn = std::function<float(float, float, float, float)>;
using CoverFn = std::function<float(float, float)>;
bool SnowCausesOk(const DepthFn& depth, const CoverFn& cover, std::string& why)
{
    auto fail = [&](const char* m) { why = m; return false; };
    if (std::fabs(depth(0, 0, 0, 0) - 1.0f) > 1e-5f) return fail("open ground is not depth 1");
    for (int i = 0; i < 10; ++i)
    {
        float a = i / 10.0f, b = (i + 1) / 10.0f;
        if (depth(b, 0, 0, 0) <= depth(a, 0, 0, 0)) return fail("more shelter did not deepen the snow");
        if (depth(0, b, 0, 0) >= depth(0, a, 0, 0)) return fail("more exposure did not thin it");
        if (depth(0, 0, b, 0) > depth(0, 0, a, 0)) return fail("more melt did not thin it");
        if (depth(0, 0, 0, b) >= depth(0, 0, 0, a)) return fail("more wear did not thin it");
        if (depth(a, b, a, b) < 0.0f) return fail("negative depth");
    }
    if (depth(0, 0, 1, 0) > 1e-5f) return fail("full melt left snow");
    if (cover(0.002f, 0.5f) > 0.01f) return fail("2 mm already covers");
    if (cover(0.05f, 0.5f) < 0.99f) return fail("5 cm does not cover");
    for (int i = 0; i < 40; ++i)
        if (cover((i + 1) * 0.002f, 0.5f) < cover(i * 0.002f, 0.5f)) return fail("cover fell as depth rose");
    if (cover(0.02f, 1.0f) <= cover(0.02f, 0.0f)) return fail("coarse grain did not hide the surface sooner");
    return true;
}

using FootFn = std::function<float(float, float, float, float, float)>;

bool FootfallOk(const FootFn& f, std::string& why)
{
    const float hw = 1.05f, go = 0.30f;
    float peak = f(0.0f, hw, 0.0f, go, 1.0f);
    for (float a = -hw - 0.2f; a <= hw + 0.2f; a += 0.01f)
        for (float t = -0.05f; t <= go + 0.05f; t += 0.01f)
        {
            float v = f(a, hw, t, go, 1.0f);
            if (!(v >= 0.0f && v <= 1.0f)) { why = "out of 0..1"; return false; }
            if (std::fabs(v - f(-a, hw, t, go, 1.0f)) > 1e-5f) { why = "not symmetric about the door axis"; return false; }
            if (v > peak + 1e-6f) { why = "peak not on the axis at the nosing"; return false; }
            if ((std::fabs(a) >= hw || t < 0.0f || t > go) && v > 1e-6f) { why = "non-zero past the ends or the going"; return false; }
        }
    for (float t : {0.0f, 0.1f, 0.25f})
        for (float a = 0.0f; a + 0.01f < hw; a += 0.01f)
            if (f(a + 0.01f, hw, t, go, 1.0f) > f(a, hw, t, go, 1.0f) + 1e-6f) { why = "rises away from the axis"; return false; }
    return true;
}

struct Built { Mesh mesh; PorchSteps s; };
Built BuildOne(float seed, uint32_t angleMask = 0)
{
    Built r;
    r.s.base = {0, 0, 0};
    r.s.right = {1, 0, 0};
    r.s.out = {0, 0, -1};
    r.s.seed = seed;
    r.s.angleMask = angleMask;
    MeshBuilder b(r.mesh);
    BuildPorchSteps(b, r.s);
    return r;
}

V3 P3(const float3& f) { return {f.x, f.y, f.z}; }

// Triangles whose winding disagrees with (or is perpendicular to) the mean of their vertex normals.
int BadWinding(const Mesh& m)
{
    int bad = 0;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        const Vertex& a = m.vertices[m.indices[t]];
        const Vertex& b = m.vertices[m.indices[t + 1]];
        const Vertex& c = m.vertices[m.indices[t + 2]];
        V3 n = Cross(P3(b.pos) - P3(a.pos), P3(c.pos) - P3(a.pos));
        float len = Length(n);
        V3 vn = P3(a.normal) + P3(b.normal) + P3(c.normal);
        if (len < 1e-10f || Dot(n, vn) / (len * Length(vn) + 1e-12f) <= 1e-3f) ++bad;
    }
    return bad;
}

bool FootprintOk(const Mesh& m, std::string& why)
{
    for (const Vertex& v : m.vertices)
    {
        if (std::fabs(v.pos.x) > 1.25f + 1e-4f) { why = "wider than the 2.5 m solid"; return false; }
        if (v.pos.z > 1e-4f || v.pos.z < -1.7f - 1e-4f) { why = "outside 0..1.7 m from the tower face"; return false; }
        if (v.pos.y < -1e-4f || v.pos.y > 0.45f + 0.9f + 0.03f) { why = "below ground or above the rail"; return false; }
    }
    return true;
}

// Tread-top vertices (MAT_TREAD, kind < 2, facing up) by element: (across, depth below the tread plane).
struct TopPt { float across, sink; int k; };
std::vector<TopPt> TreadTops(const Mesh& m, const PorchSteps& s)
{
    std::vector<TopPt> out;
    for (const Vertex& v : m.vertices)
    {
        if (v.material != MAT_TREAD || v.windowRect.z > 1.5f || v.normal.y < 0.9f) continue;
        if (v.panelPos.y < 0.06f) continue;   // the arris itself belongs to the chip check
        int k = static_cast<int>(v.windowRect.y + 0.5f);
        float plane = s.rise * static_cast<float>(k + 1);
        out.push_back({v.panelPos.x, plane - v.pos.y, k});
    }
    return out;
}

bool DishOk(const std::vector<TopPt>& tops, int risers, std::string& why)
{
    for (int k = 0; k < risers; ++k)
    {
        float deepest = -1.0f, at = 0.0f;
        for (const TopPt& p : tops)
        {
            if (p.k != k) continue;
            if (p.sink > TREAD_DISH_MAX + 1e-4f || p.sink < -1e-4f) { why = "sinks past TREAD_DISH_MAX or rises"; return false; }
            if (p.sink > deepest) { deepest = p.sink; at = p.across; }
        }
        if (deepest < 0.0f) { why = "no tread found"; return false; }
        if (std::fabs(at) > 0.4f) { why = "deepest point off the walked line"; return false; }
    }
    return true;
}

bool ChipOk(const PorchSteps& s, const std::function<NosingWear(int, float)>& wear, std::string& why)
{
    for (int k = 0; k < s.risers; ++k)
    {
        double mid = 0, end = 0;
        int nm = 0, ne = 0;
        for (float a = -s.halfWidth; a <= s.halfWidth; a += 0.01f)
        {
            NosingWear w = wear(k, a);
            if (w.chip + w.round > 0.045f) { why = "arris loss over 45 mm"; return false; }
            if (std::fabs(a) < 0.3f) { mid += w.chip + w.round; ++nm; }
            else if (std::fabs(a) > s.halfWidth - 0.55f && std::fabs(a) < s.halfWidth - 0.3f) { end += w.chip + w.round; ++ne; }
        }
        bool bare = wear(k, 0.0f).spall == 0.0f;
        if (bare && nm && ne && mid / nm <= end / ne) { why = "no more loss on the walked line than near the ends"; return false; }
    }
    return true;
}

bool AngleProudOk(const Mesh& m, std::string& why)
{
    float steelTop = -1.0f, concrete = 1e9f;
    for (const Vertex& v : m.vertices)
    {
        if (v.material != MAT_TREAD || v.normal.y < 0.9f) continue;
        int k = static_cast<int>(v.windowRect.y + 0.5f);
        if (k != 0) continue;
        if (v.windowRect.z > 2.5f) continue;   // the handrail (kind 3)
        if (v.windowRect.z > 1.5f) { steelTop = std::max(steelTop, v.pos.y); continue; }   // the steel's top: end vertices only
        if (std::fabs(v.panelPos.x) > 0.15f) continue;
        else if (v.windowRect.z > 0.5f && v.panelPos.y > 0.049f && v.panelPos.y < 0.06f) concrete = std::min(concrete, v.pos.y);
    }
    if (steelTop < 0.0f || concrete > 1e8f) { why = "no angle on element 0"; return false; }
    if (!(concrete < steelTop - 0.5f * TREAD_DISH_MAX)) { why = "worn concrete not below the steel"; return false; }
    return true;
}

} // namespace

int main()
{
    std::string why;
    // ---- footfall
    FootFn real = [](float a, float hw, float t, float g, float tr) { return Footfall(a, hw, t, g, tr); };
    CHECKW(FootfallOk(real, why), "footfall: ");
    FootFn skewed = [](float a, float hw, float t, float g, float tr) { return Footfall(a + 0.1f, hw, t, g, tr); };
    Check(!FootfallOk(skewed, why), "selftest footfall: an off-axis walked line passed");
    FootFn spill = [](float a, float hw, float t, float g, float tr) { return std::min(1.0f, Footfall(a * 0.5f, hw, t, g, tr) + 0.0f * hw); };
    Check(!FootfallOk(spill, why), "selftest footfall: wear past the step ends passed");

    // ---- metal ledges: bare at every edge, covered in the middle, barer behind the windward edge than at the lee one;
    //      the mutation turns the wind round
    {
        auto ledgeOk = [](float wx) {
            for (float w : {0.35f, 3.36f})
            {
                const float mid = RoofLedgeRelDepth(w * 0.5f, 1.68f, w, 3.36f, wx, 0.0f);
                if (RoofLedgeRelDepth(0.0f, 1.68f, w, 3.36f, wx, 0.0f) > 0.0f || RoofLedgeRelDepth(w, 1.68f, w, 3.36f, wx, 0.0f) > 0.0f) return false;
                if (mid < 0.85f || RoofLedgeRelDepth(0.05f, 1.68f, w, 3.36f, wx, 0.0f) >= RoofLedgeRelDepth(w - 0.05f, 1.68f, w, 3.36f, wx, 0.0f)) return false;
            }
            return true;
        };
        Check(ledgeOk(1.0f), "roof ledge: an edge holds snow, the middle is bare, or the windward edge is not the barer");
        Check(!ledgeOk(-1.0f), "selftest roof ledge: the wind blowing the other way passed");
        Check(SnowScanSoftFloor(0.0f) > 0.84f && SnowScanSoftFloor(0.2f) > 0.84f && std::fabs(SnowScanSoftFloor(1.1f) - 1.1f) < 0.02f,
              "snow scan floor: a printed crack stays dark, or the grain is changed");
    }

    // ---- snow keep
    float onLine = TreadSnowKeep(0.0f, 1.05f, 0.05f, 0.30f, 1.0f), atEnd = TreadSnowKeep(1.0f, 1.05f, 0.05f, 0.30f, 1.0f);
    Check(onLine < 0.30f && atEnd > 0.95f, "snow_keep: walked line keeps too much or the ends too little");

    // ---- snow from its causes (the shared depth and cover the roof and the ground both call)
    DepthFn depthFn = [](float sh, float ex, float me, float we) { return SnowDepthFromCauses(sh, ex, me, we); };
    CoverFn coverFn = [](float d, float g) { return SnowCoverFromDepth(d, g); };
    CHECKW(SnowCausesOk(depthFn, coverFn, why), "snow_causes: ");
    DepthFn shelterBackwards = [](float sh, float ex, float me, float we) { return SnowDepthFromCauses(1.0f - sh, ex, me, we) / 2.8f; };
    Check(!SnowCausesOk(shelterBackwards, coverFn, why), "selftest snow_causes: shelter thinning the snow passed");
    CoverFn coverBackwards = [](float d, float g) { return SnowCoverFromDepth(d, 1.0f - g); };
    Check(!SnowCausesOk(depthFn, coverBackwards, why), "selftest snow_causes: fine grain hiding the surface sooner passed");

    // ---- geometry
    Built a = BuildOne(0.37f), b = BuildOne(0.37f), withAngle = BuildOne(0.61f, 1u);
    Check(!a.mesh.indices.empty(), "porch emitted no triangles");
    Check(BadWinding(a.mesh) == 0 && BadWinding(withAngle.mesh) == 0, "winding: " + std::to_string(BadWinding(a.mesh)) + " bad triangles");
    {
        Mesh flipped = a.mesh;
        std::swap(flipped.indices[1], flipped.indices[2]);
        Check(BadWinding(flipped) > 0, "selftest winding: a flipped triangle passed");
    }
    CHECKW(FootprintOk(a.mesh, why), "footprint: ");
    {
        Mesh wide = a.mesh;
        wide.vertices[0].pos.x = 1.4f;
        Check(!FootprintOk(wide, why), "selftest footprint: a vertex outside the solid passed");
    }
    std::vector<TopPt> tops = TreadTops(a.mesh, a.s);
    CHECKW(DishOk(tops, a.s.risers, why), "dish: ");
    {
        std::vector<TopPt> deep = tops;
        if (!deep.empty()) deep[0].sink = 0.02f;
        Check(!DishOk(deep, a.s.risers, why), "selftest dish: a 20 mm hollow passed");
        std::vector<TopPt> offLine = tops;
        for (TopPt& p : offLine) p.sink = std::fabs(p.across) > 0.8f ? 0.004f : 0.0f;
        Check(!DishOk(offLine, a.s.risers, why), "selftest dish: wear at the step ends passed");
    }
    PorchSteps bare = a.s;
    bare.angleMask = 0x80000000u;   // no angle on any element (bit outside the risers)
    auto realWear = [&](int k, float x) { return PorchNosingWear(bare, k, x); };
    CHECKW(ChipOk(bare, realWear, why), "chip: ");
    auto flatWear = [&](int, float) { NosingWear w; w.chip = 0.004f; w.round = 0.003f; return w; };
    Check(!ChipOk(bare, flatWear, why), "selftest chip: a uniform bevel passed");
    auto hugeWear = [&](int k, float x) { NosingWear w = PorchNosingWear(bare, k, x); w.chip = w.chip * 3.0f + 0.03f; return w; };
    Check(!ChipOk(bare, hugeWear, why), "selftest chip: a 3x arris loss passed");
    CHECKW(AngleProudOk(withAngle.mesh, why), "angle_proud: ");
    Check(!AngleProudOk(BuildOne(0.61f, 0x80000000u).mesh, why), "selftest angle_proud: a porch without angles passed");

    // ---- roof snow from causes (RoofCausesAt, SnowDepthFromCauses, SnowCoverFromDepth)
    {
        RoofSite r;
        r.x0 = -20; r.x1 = 20; r.z0 = 0; r.z1 = 12; r.y = 0; r.parapetH = 0.9f;
        r.windLocal = Normalize(V3{SCENE_WIND_TO_X, 0, SCENE_WIND_TO_Z});
        r.obstacles.push_back({-1.6f, 4.0f, 1.6f, 7.0f, 2.4f, 0.0f});     // a machine room
        r.obstacles.push_back({10.0f, 6.0f, 10.5f, 6.5f, 1.0f, 1.0f});    // a warm vent stack
        r.drains.push_back({-10.0f, 6.0f});                                  // an internal funnel in its sump
        const V3 trueWind = r.windLocal;
        auto leeOk = [trueWind](const RoofSite& q) {
            // downwind of the machine room (the scene's wind) the snow is sheltered, upwind it is not
            V3 c{0, 0, 5.5f}, w = trueWind;
            float lee = RoofCausesAt(q, c.x + w.x * 3.5f, c.z + w.z * 3.5f).shelter;
            float up = RoofCausesAt(q, c.x - w.x * 5.0f, c.z - w.z * 5.0f).shelter;
            float far = RoofCausesAt(q, c.x + w.x * 12.0f, c.z + w.z * 12.0f).shelter;
            return lee > 0.3f && lee > up + 0.15f && lee > far;
        };
        auto meltOk = [](const RoofSite& q) {
            return RoofCausesAt(q, 10.8f, 6.25f).melt > 0.4f && RoofCausesAt(q, 13.0f, 6.25f).melt < 0.05f;
        };
        Check(leeOk(r), "roof lee: no drift in the lee of the machine room");
        Check(meltOk(r), "roof melt: no ring round the warm stack, or one that reaches 2.5 m");
        RoofSite rev = r;
        rev.windLocal = -r.windLocal;
        Check(!leeOk(rev), "selftest roof lee: the wind blowing the other way passed");
        RoofSite cold = r;
        cold.obstacles[1].heat = 0.0f;
        Check(!meltOk(cold), "selftest roof melt: a cold stack passed");
        // the band in from the upwind (west) parapet is scoured thin, the open field keeps a packed cover, the lee of a
        // room drifts deep, and melt and wear only thin the snow
        auto depthAt = [](const RoofSite& q, float x, float z) {
            RoofSnowCauses k = RoofCausesAt(q, x, z);
            return SnowDepthFromCauses(k.shelter, k.exposure, k.melt, k.wear);
        };
        auto scourOk = [&](const RoofSite& q) { return depthAt(q, -18.5f, 6.0f) < 0.35f; };   // 1.5 m in from the west parapet
        float dBand = depthAt(r, -18.5f, 6.0f), dOpen = depthAt(r, -12.0f, 6.0f);
        float dLee = SnowDepthFromCauses(1, 0, 0, 0), dMelt = SnowDepthFromCauses(0.3f, 0.2f, 0.8f, 0.0f);
        std::printf("  roof depth: scour band %.3f, open %.3f, full lee %.3f, melted %.3f\n", dBand, dOpen, dLee, dMelt);
        Check(scourOk(r), "roof scour: no scoured band inside the upwind parapet");
        Check(!scourOk(rev), "selftest roof scour: the wind blowing the other way passed");
        Check(dOpen > 0.45f && dOpen < 1.0f && dLee > 2.0f && dMelt < SnowDepthFromCauses(0.3f, 0.2f, 0.0f, 0.0f),
              "snow depth: open field not a packed cover, lee not deepened, or melt not thinning");
        // the shader's reconstruction against the C++ reference, read back from the membrane's own triangles (the
        // parapet exact per pixel, the baked terms barycentric across each triangle), across the whole roof; points
        // under the room and the stack are never seen and skipped. The mutation interpolates the whole depth on the
        // uniform 0.5 m grid, as round 6 did.
        auto hiddenAt = [&](float x, float z) {
            for (const RoofObstacle& o : r.obstacles)
                if (x > o.x0 && x < o.x1 && z > o.z0 && z < o.z1) return true;
            return false;
        };
        auto bandError = [&](bool wholeDepthBaked) {
            Mesh m;
            MeshBuilder mb(m);
            if (!wholeDepthBaked) BuildRoofMembrane(mb, r);
            // triangles bucketed on a 0.5 m grid by their bounds
            const int bx = static_cast<int>(std::ceil((r.x1 - r.x0) / 0.5f)), bz = static_cast<int>(std::ceil((r.z1 - r.z0) / 0.5f));
            std::vector<std::vector<size_t>> bucket(static_cast<size_t>(bx * bz));
            auto cellX = [&](float x) { return std::clamp(static_cast<int>((x - r.x0) / 0.5f), 0, bx - 1); };
            auto cellZ = [&](float z) { return std::clamp(static_cast<int>((z - r.z0) / 0.5f), 0, bz - 1); };
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
            {
                float xa = 1e9f, xb = -1e9f, za = 1e9f, zb = -1e9f;
                for (int e = 0; e < 3; ++e)
                {
                    const auto& p = m.vertices[m.indices[t + e]].pos;
                    xa = std::min(xa, p.x); xb = std::max(xb, p.x); za = std::min(za, p.z); zb = std::max(zb, p.z);
                }
                for (int j = cellZ(za); j <= cellZ(zb); ++j)
                    for (int i = cellX(xa); i <= cellX(xb); ++i) bucket[static_cast<size_t>(j * bx + i)].push_back(t);
            }
            float worst = 0.0f;
            for (float z = r.z0 + 0.01f; z < r.z1 - 0.01f; z += 0.037f)
                for (float x = r.x0 + 0.01f; x < r.x1 - 0.01f; x += 0.041f)
                {
                    if (hiddenAt(x, z)) continue;
                    const RoofSnowCauses exact = RoofCausesAt(r, x, z);
                    float px = 0.0f;
                    if (wholeDepthBaked)
                    {
                        const float xc0 = r.x0 + std::floor((x - r.x0) / r.cell) * r.cell, zc0 = r.z0 + std::floor((z - r.z0) / r.cell) * r.cell;
                        const float tx = (x - xc0) / r.cell, tz = (z - zc0) / r.cell;
                        const float d00 = RoofCausesAt(r, xc0, zc0).relDepth, d10 = RoofCausesAt(r, xc0 + r.cell, zc0).relDepth;
                        const float d01 = RoofCausesAt(r, xc0, zc0 + r.cell).relDepth, d11 = RoofCausesAt(r, xc0 + r.cell, zc0 + r.cell).relDepth;
                        px = (d00 * (1 - tx) + d10 * tx) * (1 - tz) + (d01 * (1 - tx) + d11 * tx) * tz;
                    }
                    else
                    {
                        bool found = false;
                        for (size_t t : bucket[static_cast<size_t>(cellZ(z) * bx + cellX(x))])
                        {
                            const Vertex& A = m.vertices[m.indices[t]];
                            const Vertex& B = m.vertices[m.indices[t + 1]];
                            const Vertex& C = m.vertices[m.indices[t + 2]];
                            const float d = (B.pos.x - A.pos.x) * (C.pos.z - A.pos.z) - (C.pos.x - A.pos.x) * (B.pos.z - A.pos.z);
                            if (std::fabs(d) < 1e-9f) continue;
                            const float u = ((x - A.pos.x) * (C.pos.z - A.pos.z) - (C.pos.x - A.pos.x) * (z - A.pos.z)) / d;
                            const float v = ((B.pos.x - A.pos.x) * (z - A.pos.z) - (x - A.pos.x) * (B.pos.z - A.pos.z)) / d;
                            if (u < -1e-5f || v < -1e-5f || u + v > 1.0f + 1e-5f) continue;
                            const float sh = A.panelPos.x + u * (B.panelPos.x - A.panelPos.x) + v * (C.panelPos.x - A.panelPos.x);
                            const float kp = A.panelPos.y + u * (B.panelPos.y - A.panelPos.y) + v * (C.panelPos.y - A.panelPos.y);
                            px = RoofRelDepth(exact.parapet, sh, kp);
                            found = true;
                            break;
                        }
                        if (!found) return 99.0f;   // a hole in the membrane
                    }
                    worst = std::max(worst, std::fabs(px - exact.relDepth));
                }
            return worst;
        };
        // the membrane is watertight: every edge inside the rect is shared by exactly two triangles (no T-junctions
        // where a leaf meets a split neighbour); the mutation splits every leaf in two triangles, without the fans
        auto openEdges = [&](bool fan, size_t& tris) {
            Mesh m;
            MeshBuilder mb(m);
            BuildRoofMembrane(mb, r, fan);
            tris = m.indices.size() / 3;
            std::map<std::pair<uint64_t, uint64_t>, int> edges;
            auto key = [&](uint32_t id) {
                const auto& p = m.vertices[id].pos;
                return (static_cast<uint64_t>(std::lround(p.x * 1000.0f) + 100000) << 32) |
                       static_cast<uint64_t>(std::lround(p.z * 1000.0f) + 100000);
            };
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                for (int e = 0; e < 3; ++e)
                {
                    uint64_t a = key(m.indices[t + e]), c = key(m.indices[t + (e + 1) % 3]);
                    edges[{std::min(a, c), std::max(a, c)}]++;
                }
            int open = 0;
            for (const auto& [k, n] : edges)
            {
                if (n == 2) continue;
                const float ax = static_cast<float>(static_cast<int64_t>(k.first >> 32) - 100000) / 1000.0f;
                const float az = static_cast<float>(static_cast<int64_t>(k.first & 0xffffffffu) - 100000) / 1000.0f;
                const float bx = static_cast<float>(static_cast<int64_t>(k.second >> 32) - 100000) / 1000.0f;
                const float bz = static_cast<float>(static_cast<int64_t>(k.second & 0xffffffffu) - 100000) / 1000.0f;
                const bool border = (std::fabs(ax - bx) < 1e-3f && (std::fabs(ax - r.x0) < 2e-3f || std::fabs(ax - r.x1) < 2e-3f)) ||
                                    (std::fabs(az - bz) < 1e-3f && (std::fabs(az - r.z0) < 2e-3f || std::fabs(az - r.z1) < 2e-3f));
                if (!(border && n == 1)) ++open;
            }
            return open;
        };
        size_t trisZip = 0, trisPlain = 0;
        const int openZip = openEdges(true, trisZip), openPlain = openEdges(false, trisPlain);
        std::vector<RoofLeaf> leaves;
        RoofMembraneLeaves(r, leaves);
        float smallest = 1e9f;
        for (const RoofLeaf& l : leaves) smallest = std::min(smallest, l.x1 - l.x0);
        std::printf("  roof membrane: %zu leaves (smallest %.3f m), %zu tris (uniform grid %d); open edges %d, unfanned %d\n",
                    leaves.size(), smallest, trisZip,
                    2 * static_cast<int>((r.x1 - r.x0) / r.cell) * static_cast<int>((r.z1 - r.z0) / r.cell), openZip, openPlain);
        Check(openZip == 0, "roof membrane: an edge inside the roof not shared by two triangles (a T-junction or a hole)");
        Check(openPlain > 0, "selftest roof membrane: leaves without the fans passed (the check cannot see T-junctions)");
        // The sump (SP 17.13330.2017 5.1.25): the membrane dips 20 mm at the funnel, its triangles follow the dish within
        // 1.5 mm (sampled at each triangle's centroid and edge middles), and the details lie on it (laps 3 mm proud at
        // most). Mutations: the membrane left flat, and the details left at the roof's plane.
        {
            Mesh mm, dm;
            MeshBuilder mmb(mm), dmb(dm);
            BuildRoofMembrane(mmb, r);
            BuildRoofDetails(dmb, r);
            // a lap bead keeps the snow the membrane beside it keeps (sampled between its vertices, against the membrane's
            // own triangles). The mutation runs the beads straight for a metre, across the stack's melt ring.
            auto relAt = [&](float x, float z, float shelter, float keep) {
                return RoofRelDepth(RoofParapetAt(x, z, r.x0, r.x1, r.z0, r.z1, r.windLocal.x, r.windLocal.z, r.parapetH), shelter, keep);
            };
            auto membraneRel = [&](float x, float z) {
                for (size_t t = 0; t + 2 < mm.indices.size(); t += 3)
                {
                    const Vertex &A = mm.vertices[mm.indices[t]], &B = mm.vertices[mm.indices[t + 1]], &C = mm.vertices[mm.indices[t + 2]];
                    const float den = (B.pos.z - C.pos.z) * (A.pos.x - C.pos.x) + (C.pos.x - B.pos.x) * (A.pos.z - C.pos.z);
                    if (std::fabs(den) < 1e-9f) continue;
                    const float u = ((B.pos.z - C.pos.z) * (x - C.pos.x) + (C.pos.x - B.pos.x) * (z - C.pos.z)) / den;
                    const float v = ((C.pos.z - A.pos.z) * (x - C.pos.x) + (A.pos.x - C.pos.x) * (z - C.pos.z)) / den;
                    if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) continue;
                    const float w = 1.0f - u - v;
                    return relAt(x, z, u * A.panelPos.x + v * B.panelPos.x + w * C.panelPos.x,
                                 u * A.panelPos.y + v * B.panelPos.y + w * C.panelPos.y);
                }
                return -1.0f;
            };
            auto beadError = [&](const Mesh& m, size_t& samples) {
                float worst = 0.0f;
                samples = 0;
                for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                    for (int e = 0; e < 3; ++e)
                    {
                        const Vertex &A = m.vertices[m.indices[t + e]], &B = m.vertices[m.indices[t + (e + 1) % 3]];
                        // an edge along x, 3 mm up: the crest of a bead (or a patch's rim), near the warm stack
                        if (std::fabs(A.pos.z - B.pos.z) > 1e-4f || std::fabs(A.pos.y - B.pos.y) > 1e-4f) continue;
                        if (std::fabs(A.pos.y - r.y - 0.003f) > 5e-4f || std::fabs(A.pos.x - B.pos.x) > 1.01f) continue;
                        if (std::min(A.pos.x, B.pos.x) > 12.0f || std::max(A.pos.x, B.pos.x) < 8.5f) continue;
                        for (float q : {0.25f, 0.5f, 0.75f})
                        {
                            const float x = LerpF(A.pos.x, B.pos.x, q), z = A.pos.z;
                            if (std::fabs(x - 10.25f) < 0.27f && std::fabs(z - 6.25f) < 0.27f) continue;   // under the stack
                            const float rel = relAt(x, z, LerpF(A.panelPos.x, B.panelPos.x, q), LerpF(A.panelPos.y, B.panelPos.y, q));
                            worst = std::max(worst, std::fabs(rel - membraneRel(x, z)));
                            ++samples;
                        }
                    }
                return worst;
            };
            {
                Mesh sm;
                MeshBuilder smb(sm);
                BuildRoofDetails(smb, r, false);
                size_t nFine = 0, nPlain = 0;
                const float eFine = beadError(dm, nFine), ePlain = beadError(sm, nPlain);
                std::printf("  roof beads: relative depth off the membrane's by %.3f (%zu samples), plain 1 m runs %.3f; detail tris %zu, plain %zu\n",
                            eFine, nFine, ePlain, dm.indices.size() / 3, sm.indices.size() / 3);
                Check(nFine > 0 && eFine < 0.11f, "roof beads: a lap's snow differs from the membrane's beside it");
                Check(ePlain > 0.11f, "selftest roof beads: 1 m runs across the melt ring passed");
            }
            const RoofSite::Drain& dr = r.drains[0];
            auto inSump = [&](float x, float z) { return (x - dr.x) * (x - dr.x) + (z - dr.z) * (z - dr.z) < 0.75f * 0.75f; };
            auto dishError = [&](const Mesh& m) {
                float worst = 0.0f;
                for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                {
                    const auto& A = m.vertices[m.indices[t]].pos;
                    const auto& B = m.vertices[m.indices[t + 1]].pos;
                    const auto& C = m.vertices[m.indices[t + 2]].pos;
                    const float w[4][3] = {{1.f / 3, 1.f / 3, 1.f / 3}, {0.5f, 0.5f, 0}, {0, 0.5f, 0.5f}, {0.5f, 0, 0.5f}};
                    for (const auto& q : w)
                    {
                        const float x = q[0] * A.x + q[1] * B.x + q[2] * C.x, z = q[0] * A.z + q[1] * B.z + q[2] * C.z;
                        if (!inSump(x, z)) continue;
                        const float y = q[0] * A.y + q[1] * B.y + q[2] * C.y;
                        worst = std::max(worst, std::fabs(y - (r.y - RoofSumpDip(r, x, z))));
                    }
                }
                return worst;
            };
            float bottom = 1.0f;
            for (const auto& v : mm.vertices) bottom = std::min(bottom, v.pos.y);
            auto detailsOff = [&](const Mesh& m) {   // worst distance of a sump detail vertex outside [dish - 0.5 mm, dish + 4 mm]
                float worst = 0.0f;
                for (const auto& v : m.vertices)
                {
                    if (!inSump(v.pos.x, v.pos.z) || v.pos.y > r.y + 0.1f) continue;   // the parapet's upstand is far away
                    const float rel = v.pos.y - (r.y - RoofSumpDip(r, v.pos.x, v.pos.z));
                    worst = std::max(worst, std::max(-0.0005f - rel, rel - 0.004f));
                }
                return worst;
            };
            Mesh flat = mm, lifted = dm;
            for (auto& v : flat.vertices) v.pos.y = r.y;
            for (auto& v : lifted.vertices) v.pos.y += RoofSumpDip(r, v.pos.x, v.pos.z);
            size_t sumpDetail = 0;
            for (const auto& v : dm.vertices) sumpDetail += inSump(v.pos.x, v.pos.z) ? 1 : 0;
            const float eDish = dishError(mm), eFlat = dishError(flat), eDet = detailsOff(dm), eLift = detailsOff(lifted);
            std::printf("  roof sump: bottom %.4f m below, dish error %.4f m (flat %.4f), %zu detail verts in it, off by %.4f m (lifted %.4f)\n",
                        r.y - bottom, eDish, eFlat, sumpDetail, std::max(eDet, 0.0f), eLift);
            Check(std::fabs((r.y - bottom) - 0.02f) < 0.001f, "roof sump: the membrane does not dip 20 mm at the funnel");
            Check(eDish < 0.0015f, "roof sump: the membrane's triangles miss the dish by over 1.5 mm");
            Check(eFlat > 0.0015f, "selftest roof sump: a flat membrane passed");
            Check(sumpDetail > 0 && eDet <= 0.0f, "roof sump: a lap or patch floats over the dish or sinks into it");
            Check(eLift > 0.0f, "selftest roof sump: details left at the roof's plane passed");
            // the turned-up membrane (parapet and apron upstands, cants) keeps the scan's scale: on every steep
            // triangle the uv area matches the surface area (uv in metres). The mutation maps uv = (x, z) as the roof
            // does, which collapses up a vertical face (the round-9 streaks).
            auto uvScale = [&](const Mesh& m, bool plan) {
                float lo = 1e9f, hi = 0.0f;
                for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                {
                    const Vertex& A = m.vertices[m.indices[t]];
                    const Vertex& B = m.vertices[m.indices[t + 1]];
                    const Vertex& C = m.vertices[m.indices[t + 2]];
                    if (A.material != MAT_ROOF || std::fabs(A.normal.y) > 0.8f) continue;
                    const V3 pa{A.pos.x, A.pos.y, A.pos.z}, pb{B.pos.x, B.pos.y, B.pos.z}, pc{C.pos.x, C.pos.y, C.pos.z};
                    const float area = Length(Cross(pb - pa, pc - pa));
                    if (area < 1e-6f) continue;
                    auto U = [&](const Vertex& v) { return plan ? V3{v.pos.x, 0, v.pos.z} : V3{v.uv.x, 0, v.uv.y}; };
                    const float uvArea = Length(Cross(U(B) - U(A), U(C) - U(A)));
                    lo = std::min(lo, uvArea / area);
                    hi = std::max(hi, uvArea / area);
                }
                return std::make_pair(lo, hi);
            };
            const auto [sLo, sHi] = uvScale(dm, false);
            const auto [pLo, pHi] = uvScale(dm, true);
            std::printf("  roof upstands: uv / surface area %.2f-%.2f (plan uv: %.2f-%.2f)\n", sLo, sHi, pLo, pHi);
            // the cant unfolds 0.14 m of slope onto 0.2 m of plan (x1.41); vertical faces map 1:1
            Check(sLo > 0.9f && sHi < 1.5f, "roof upstands: the scan streaks or stretches up a turned-up face");
            Check(pLo < 0.5f, "selftest roof upstands: plan uv (x, z) on vertical faces passed");
        }
        const float eExact = bandError(false), eGrid = bandError(true);
        std::printf("  roof band: per-pixel error %.4f, whole-depth-baked error %.4f (relative depth)\n", eExact, eGrid);
        // a quarter of the cover transition at the scene's snow (0.14-0.57 relative depth, block_roof.cpp kLineTol)
        constexpr float kBandTol = 0.11f;
        Check(eExact < kBandTol, "roof band: the shader's reconstruction misses the C++ reference by over a quarter of the cover transition");
        // the mutation must fail the same check (not an arbitrary bar: smoother stack terms lowered it from 0.99)
        Check(eGrid > kBandTol, "selftest roof band: baking the whole depth on the grid passed (the check cannot see steps)");
        bool mono = SnowCoverFromDepth(0.0f, 0.5f) == 0.0f && SnowCoverFromDepth(0.2f, 0.0f) == 1.0f;
        for (float d = 0.0f; d < 0.1f; d += 0.002f)
            mono = mono && SnowCoverFromDepth(d + 0.002f, 0.5f) >= SnowCoverFromDepth(d, 0.5f);
        Check(mono, "snow cover: not 0 on bare roof, 1 under deep snow, and monotone in depth");
    }

    // ---- snow caps on ledges
    {
        SnowLedge sill;
        sill.back = {2.0f, 5.0f, 1.0f};
        sill.right = {0.6f, 0, 0.8f};
        sill.out = {0.8f, 0, -0.6f};
        sill.width = 1.5f;
        sill.depth = 0.184f;
        sill.settled = 0.12f;
        sill.over = 0.014f;
        SnowLedge broken = sill, rail = sill, canopy = sill, farSill = sill, farRail;
        broken.gap0 = 0.85f, broken.gap1 = 1.4f;
        rail.depth = 0.072f, rail.width = 2.7f, rail.openBack = true, rail.over = 0.0f;
        canopy.depth = 1.5f, canopy.width = 2.8f, canopy.settled = 0.157f, canopy.over = 0.0f, canopy.wander = 0.05f;
        farSill.coarse = true;
        farRail = rail, farRail.coarse = true;
        const std::pair<const char*, const SnowLedge*> cases[] = {{"sill", &sill}, {"broken sill", &broken}, {"rail", &rail},
                                                                  {"canopy", &canopy}, {"far sill", &farSill}, {"far rail", &farRail}};
        for (const auto& [name, l] : cases)
            for (int k = 0; k < 40; ++k)
            {
                SnowLedge s = *l;
                s.seed = (static_cast<float>(k) + 0.5f) / 40.0f;
                Mesh m;
                MeshBuilder mb(m);
                const size_t n = BuildLedgeCap(mb, s);
                const std::string f = LedgeCapFault(m, s);
                if (k == 0) std::printf("  ledge cap, %s: %zu triangles\n", name, n);
                if (!f.empty() || k == 0) Check(f.empty(), std::string("ledge cap, ") + name + ": " + f);
                if (k != 0) continue;
                Mesh up = m, in = m;
                for (auto& v : up.vertices) v.pos.y += 0.01f;
                for (auto& v : in.vertices) v.pos.x -= 0.02f * s.out.x, v.pos.z -= 0.02f * s.out.z;
                Check(!LedgeCapFault(up, s).empty(), std::string("selftest ledge cap: a lifted cap passed, ") + name);
                Check(!LedgeCapFault(in, s).empty(), std::string("selftest ledge cap: a cap pushed into the sash passed, ") + name);
            }
        {
            Mesh m;
            MeshBuilder mb(m);
            BuildLedgeCap(mb, sill);
            Check(!LedgeCapFault(m, broken).empty(), "selftest ledge cap: a whole cap passed as a broken one");
            float top = 0;
            for (const auto& v : m.vertices) top = std::max(top, v.pos.y - sill.back.y);
            std::printf("  ledge cap: %.0f mm crown on a 184 mm sill under 120 mm of fall\n", top * 1000.0f);
            Check(top > 0.08f && top < 0.12f, "ledge cap: 12 cm of fall does not leave a crown of 8 to 12 cm");
            Mesh none;
            MeshBuilder nb(none);
            SnowLedge noFall = sill;
            noFall.settled = 0.0f;
            Check(BuildLedgeCap(nb, noFall) == 0 && none.vertices.empty(), "ledge cap: a cap without snow");
        }
        Check(LedgeCausesOk([](float f, float h, float c, float m, float s) { return LedgeSnowDepth(f, h, c, m, s, 1.0f); }) &&
                  LedgeCausesOk([](float f, float h, float c, float m, float s) { return LedgeSnowDepth(f, h, c, m, s, 0.0f); }), "ledge causes: the depth does not follow them");
        Check(!LedgeCausesOk([](float f, float h, float c, float m, float s) { return LedgeSnowDepth(-f, h, c, m, s); }),
              "selftest ledge causes: a backwards wind passed");
        Check(!LedgeCausesOk([](float f, float h, float c, float, float s) { return LedgeSnowDepth(f, h, c, 0, s); }),
              "selftest ledge causes: no melt passed");
    }

    // ---- determinism
    bool same = a.mesh.vertices.size() == b.mesh.vertices.size() && a.mesh.indices == b.mesh.indices &&
                std::memcmp(a.mesh.vertices.data(), b.mesh.vertices.data(), a.mesh.vertices.size() * sizeof(Vertex)) == 0;
    Check(same, "deterministic: two builds of one porch differ");

    std::printf("rooftest: %d checks, %d failed (%zu porch triangles)\n", g_checks, g_fail, a.mesh.indices.size() / 3);
    return g_fail == 0 ? 0 : 1;
}

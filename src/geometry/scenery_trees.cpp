// scenery_trees.cpp - bare courtyard trees ([scenery] trees, tree_seed, tree_height_min/max).
//
// Three kinds, all grown by one recursive branch generator:
//   birch    slender, slightly leaning, many thin limbs that arch out and then droop, hanging twigs
//   linden   thicker trunk, upright rounded crown (poplar-like when `upright` is high)
//   pollard  topped stump: short fat trunk, knobbly "fists" at the cut ends, bundles of straight shoots
// A tree is first grown as a skeleton (polylines + radii), its cost counted, and regrown with fewer fine twigs if it
// exceeds its share of the budget; only then does StemMesher skin it: round smooth stems whose sides follow their radius
// and distance (BarkSides), one closed trunk whose foot swells into roots that run under the ground, collars where limbs
// leave the stem, furrows raised from the bark scan's own height map, and a cushion of snow where it would lie. What a
// vertex tells the shader is the contract in src/shared/bark_shared.h; the grain rule there turns scan, relief and snow.
// Placement: mostly along site.verges (6-12 m spacing, jittered), a few in the open courtyard.
#include "geometry/bark_relief.h"
#include "geometry/scenery_parts.h"
#include "shared/bark_shared.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sw::geo {

namespace {

constexpr float kMinBranchRadius = 0.013f; // no branch starts thinner than this
constexpr float kTipRadius = 0.005f;
constexpr int kTriangleBudget = 240000;    // decides how many fine twigs the crowns grow
constexpr int kMeshBudget = 270000;        // all trees as meshed: 240k, and 30k for smooth shoots within reach (treetest)

enum class Kind { Birch, Linden, Pollard };

struct Branch
{
    enum class Form { Stem, Trunk, Lump };   // Lump: pollard heads and burls, uneven and closed at both ends
    std::vector<V3> pts;
    std::vector<float> radii;
    int sides = 4;                   // cost weight of the crown's budget (Triangles); the mesh takes BarkSides
    bool capStart = false, capEnd = false;
    float vStart = 0;
    Form form = Form::Stem;
    // Where it leaves its parent (parentR = 0: nowhere): the parent's axis there and its radius.
    V3 parentAt, parentDir;
    float parentR = 0, parentT = 0;  // ... and the place along it, 0..1
    int parentLevel = -1;            // 0: a limb on the trunk, 1: a co-dominant leader, 2: anything on a limb
    void Leaves(V3 at, V3 dir, float r, float t, int level) { parentAt = at; parentDir = dir; parentR = r; parentT = t; parentLevel = level; }
};

// Per-level growth rules (level 1 = limbs on the trunk, 2 = branches, 3 = twigs, 4 = fine twigs).
struct LevelRule
{
    float density = 2;      // children per metre of parent
    float tStart = 0.2f;    // children only beyond this fraction of the parent
    float lenFrac = 0.5f;   // child length relative to the parent
    float angMin = 30, angMax = 50; // degrees off the parent axis
    float up = 0;           // tropism per metre: + bends toward +Y, - sags
    float sagLen = 0;       // extra sag per metre per metre of length (long limbs droop)
    float gnarl = 0.15f;    // random bend, radians per sqrt(metre)
    float segLen = 0.4f;
    float radRatio = 0.6f;  // max child base radius relative to the parent's local radius
    int sides = 4;
};

struct Species
{
    Kind kind = Kind::Birch;
    int bark = BARK_BIRCH;        // species code for the shader (bark_shared.h)
    float height = 12;
    float trunkR = 0.2f;
    float lean = 0.05f;           // radians
    float trunkGnarl = 0.05f;
    float trunkUp = 0.25f;        // straightening tropism of the trunk
    float topR = 0.3f;            // trunk tip radius relative to its base
    int forks = 0;                // co-dominant leaders splitting off the trunk (linden / poplar)
    float forkT = 0.5f;           // fork height relative to the tree height
    float forkAngMin = 20, forkAngMax = 36, forkUp = 0.15f;
    int levels = 4;
    LevelRule rule[5];
    float crownRound = 0;         // 0 conical envelope, 1 rounded
};

struct TreeGen
{
    Rng rng;
    Species sp;
    float density = 1;            // global scale on the finest levels (budget control)
    std::vector<Branch> out;
    struct Root { float az, reach; };   // direction round the trunk, length in trunk radii
    std::vector<Root> roots;

    const ScenerySite* site = nullptr;
    int bent = 0, clipped = 0;    // branches turned away from / stopped at a wall
    explicit TreeGen(uint64_t s) : rng(s) {}

    // Inside a building (footprint grown by 0.3 m, below roof + 1 m)? Returns the outward push if so.
    bool InBuilding(V3 p, V3* away) const
    {
        if (!site) return false;
        constexpr float m = 0.3f;
        for (const Footprint& f : site->footprints)
        {
            const Area& a = f.area;
            if (p.y > f.roofY + 1.0f || p.x < a.x0 - m || p.x > a.x1 + m || p.z < a.z0 - m || p.z > a.z1 + m) continue;
            if (away)
            {
                // Toward the nearest side of the (grown) footprint.
                float dx0 = p.x - (a.x0 - m), dx1 = (a.x1 + m) - p.x, dz0 = p.z - (a.z0 - m), dz1 = (a.z1 + m) - p.z;
                float mn = std::min({dx0, dx1, dz0, dz1});
                *away = mn == dx0 ? V3{-1, 0, 0} : mn == dx1 ? V3{1, 0, 0} : mn == dz0 ? V3{0, 0, -1} : V3{0, 0, 1};
            }
            return true;
        }
        return false;
    }

    V3 RandomBend(V3 dir, float amount)
    {
        V3 ax = Normalize(Cross(dir, rng.InSphere() + V3{0.0f, 0.001f, 0.0f}));
        return Normalize(Rotate(dir, ax, amount * (rng.Uniform() * 2.0f - 1.0f)));
    }

    // Grows one polyline from p0 along dir; returns the points. tropism/sag bend the direction per step.
    void GrowLine(V3 p0, V3 dir, float len, float segLen, float gnarl, float up, float sag,
                  std::vector<V3>& pts)
    {
        int n = std::max(2, static_cast<int>(std::ceil(len / segLen)));
        float step = len / static_cast<float>(n);
        pts.clear();
        pts.push_back(p0);
        V3 p = p0, d = dir;
        // Slowly varying bend axis gives gnarled but continuous curvature instead of zig-zag.
        V3 bendAx = AnyPerp(d);
        for (int i = 0; i < n; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(n);
            bendAx = Normalize(bendAx + rng.InSphere() * 0.9f);
            bendAx = Normalize(bendAx - d * Dot(bendAx, d));
            d = Normalize(Rotate(d, bendAx, gnarl * std::sqrt(step) * (0.4f + rng.Uniform())));
            float pull = (up - sag * len * t) * step;
            d = Normalize(d + V3{0, pull, 0});
            V3 away;
            if (InBuilding(p + d * step, &away))
            {
                // Branch reaching into a wall: bend it away; if that does not clear it, stop here.
                d = Normalize(d * 0.3f + away + V3{0, 0.4f, 0});
                ++bent;
                if (InBuilding(p + d * step, nullptr)) { ++clipped; break; }
            }
            p = p + d * step;
            pts.push_back(p);
        }
    }

    static float RadiusAt(const Branch& br, float t)
    {
        float f = t * static_cast<float>(br.pts.size() - 1);
        size_t i = std::min(static_cast<size_t>(f), br.pts.size() - 2);
        return LerpF(br.radii[i], br.radii[i + 1], f - static_cast<float>(i));
    }
    static V3 PointAt(const Branch& br, float t, V3* dir)
    {
        float f = t * static_cast<float>(br.pts.size() - 1);
        size_t i = std::min(static_cast<size_t>(f), br.pts.size() - 2);
        if (dir) *dir = Normalize(br.pts[i + 1] - br.pts[i]);
        return Lerp(br.pts[i], br.pts[i + 1], f - static_cast<float>(i));
    }

    void Taper(Branch& br, float r0, float r1, float power)
    {
        size_t n = br.pts.size();
        br.radii.resize(n);
        for (size_t i = 0; i < n; ++i)
        {
            float t = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
            br.radii[i] = std::max(kTipRadius, LerpF(r0, r1, std::pow(t, power)));
        }
    }

    // Children of `parent` at `level`; recursive.
    void Spawn(const Branch& parent, float parentLen, int level, float envelopeBias)
    {
        if (level > sp.levels || parent.pts.size() < 2) return;
        const LevelRule& R = sp.rule[level];
        float dens = R.density * (level >= sp.levels - 1 ? density : 1.0f);
        float span = parentLen * (1.0f - R.tStart);
        int count = static_cast<int>(span * dens + rng.Uniform());
        if (count <= 0) return;
        float az = rng.Range(0, 2 * kPi);
        for (int c = 0; c < count; ++c)
        {
            float t = R.tStart + (1.0f - R.tStart) * (static_cast<float>(c) + rng.Range(0.2f, 0.8f)) /
                                     static_cast<float>(count);
            t = std::min(t, 0.97f);
            V3 pdir;
            V3 base = PointAt(parent, t, &pdir);
            float pr = RadiusAt(parent, t);
            // Length: crown envelope for limbs on the trunk, shrinking toward the tip elsewhere.
            float u = (t - R.tStart) / (1.0f - R.tStart);
            float env;
            if (level == 1)
            {
                float cone = 0.25f + 0.75f * std::pow(1.0f - u, 0.75f);
                float round = 0.3f + 0.7f * std::sqrt(std::max(0.0f, std::sin(kPi * (0.12f + 0.88f * (1.0f - u) * 0.85f + 0.06f))));
                env = LerpF(cone, round, sp.crownRound) * envelopeBias;
            }
            else
                env = 1.0f - 0.55f * u;
            float len = parentLen * R.lenFrac * env * rng.Range(0.7f, 1.2f);
            if (len < 0.12f) continue;
            // da Vinci-ish: cross-section shared between the parent and its children; longer children thicker.
            float rr = pr * R.radRatio * rng.Range(0.8f, 1.0f) *
                       Clamp(std::pow(len / std::max(0.2f, parentLen * (1.0f - t)), 0.35f), 0.6f, 1.0f);
            if (rr < kMinBranchRadius)
            {
                // Twigs stop at ~1.5 cm: below that, only parents still thick enough get a minimum-size twig.
                if (pr < kMinBranchRadius * 1.15f) continue;
                rr = kMinBranchRadius;
            }
            // Phyllotaxis around the parent axis, then pitch off it.
            az += 2.39996f + rng.Range(-0.35f, 0.35f);
            V3 side = AnyPerp(pdir);
            side = Rotate(side, pdir, az);
            float ang = rng.Range(R.angMin, R.angMax) * (kPi / 180.0f);
            V3 dir = Normalize(pdir * std::cos(ang) + side * std::sin(ang));
            // Real side branches seldom start straight down: fold the worst ones sideways.
            if (dir.y < -0.35f) dir = Normalize(V3{dir.x, -dir.y * 0.3f, dir.z});
            Branch br;
            br.sides = R.sides;
            GrowLine(base, dir, len, R.segLen, R.gnarl, R.up, R.sagLen, br.pts);
            Taper(br, rr, level >= sp.levels ? kTipRadius * 1.4f : std::max(0.010f, rr * 0.3f), 0.8f);
            br.vStart = rng.Range(0, 3);
            br.Leaves(base, pdir, pr, t, level == 1 ? 0 : 2);
            out.push_back(br);
            Branch copy = out.back();
            Spawn(copy, len, level + 1, 1.0f);
        }
    }

    // Root flare: the directions and lengths of a few buttress roots; StemMesher swells the trunk's own foot along them.
    void Roots()
    {
        roots.clear();
        int n = rng.IRange(3, 5);
        float az = rng.Range(0, 2 * kPi);
        for (int i = 0; i < n; ++i)
        {
            az += 2 * kPi / static_cast<float>(n) + rng.Range(-0.4f, 0.4f);
            roots.push_back({az, rng.Range(2.5f, 4.0f)});
        }
    }

    void Trunk(V3 base, float height, float r0, float topR, bool capTop, Branch& trunk)
    {
        float leanAz = rng.Range(0, 2 * kPi);
        V3 dir = Normalize(V3{std::cos(leanAz) * std::sin(sp.lean), std::cos(sp.lean), std::sin(leanAz) * std::sin(sp.lean)});
        trunk.sides = 8;
        trunk.form = Branch::Form::Trunk;
        trunk.capEnd = capTop;
        // Short dense rings at the base for the flare, then normal segments.
        std::vector<V3> pts;
        V3 start = base + V3{0, -0.15f, 0};
        GrowLine(start, dir, height + 0.15f, 0.45f, sp.trunkGnarl, sp.trunkUp, 0.0f, pts);
        // Insert flare rings on the first segment.
        std::vector<V3> p2;
        p2.push_back(pts[0]);
        V3 d0 = Normalize(pts[1] - pts[0]);
        for (float h : {0.15f, 0.3f, 0.5f})
            if (h < Length(pts[1] - pts[0])) p2.push_back(pts[0] + d0 * h);
        for (size_t i = 1; i < pts.size(); ++i) p2.push_back(pts[i]);
        trunk.pts = p2;
        size_t n = trunk.pts.size();
        trunk.radii.resize(n);
        for (size_t i = 0; i < n; ++i)
        {
            float h = trunk.pts[i].y - base.y;
            float t = Clamp(h / height, 0.0f, 1.0f);
            trunk.radii[i] = std::max(kTipRadius, LerpF(r0, topR, std::pow(t, 0.85f)));   // the foot: StemMesher
        }
        trunk.vStart = rng.Range(0, 5);
    }

    // A knobbly pollard head: a fat lump plus burls, sprouting straight shoots.
    void Knob(V3 p, V3 dir, float r)
    {
        Branch k;
        k.sides = 7;
        k.form = Branch::Form::Lump;
        k.capStart = true;
        k.capEnd = true;
        V3 d = RandomBend(dir, 0.4f);
        k.pts = {p - d * (r * 0.2f), p + d * (r * 0.5f), p + d * (r * 1.1f), p + d * (r * 1.6f)};
        k.radii = {r * 0.95f, r * 1.35f, r * 1.3f, r * 0.85f};
        out.push_back(k);
        int burls = rng.IRange(1, 3);
        for (int i = 0; i < burls; ++i)
        {
            V3 bd = Normalize(RandomBend(d, 1.6f) + V3{0, 0.3f, 0});
            V3 bp = p + d * (r * rng.Range(0.3f, 1.2f));
            Branch b2;
            b2.sides = 6;
            b2.form = Branch::Form::Lump;
            b2.capEnd = true;
            b2.pts = {bp, bp + bd * (r * 0.9f), bp + bd * (r * 1.4f)};
            b2.radii = {r * 0.6f, r * 0.7f, r * 0.45f};
            out.push_back(b2);
        }
        // Water sprouts: long straight whips, mostly upright, a few with side twigs.
        int shoots = static_cast<int>(static_cast<float>(rng.IRange(10, 18)) * std::max(0.4f, density));
        V3 top = p + d * (r * 1.3f);
        for (int i = 0; i < shoots; ++i)
        {
            V3 sd = Normalize(RandomBend(V3{0, 1, 0}, 0.7f) + d * 0.5f);
            V3 sp0 = top + Normalize(rng.InSphere()) * (r * 0.8f);
            float len = rng.Range(1.2f, 3.6f);
            Branch s;
            s.sides = 4;
            GrowLine(sp0, sd, len, 0.45f, 0.12f, 0.35f, 0.0f, s.pts);
            Taper(s, rng.Range(0.016f, 0.028f), kTipRadius, 1.0f);
            out.push_back(s);
            if (rng.Chance(0.35f * density))
            {
                Branch copy = out.back();
                Spawn(copy, len, sp.levels, 1.0f);
            }
        }
    }

    void Grow(V3 base)
    {
        out.clear();
        bent = clipped = 0;
        if (sp.kind == Kind::Pollard)
        {
            Branch trunk;
            float h = sp.height;
            Trunk(base, h, sp.trunkR, sp.trunkR * 0.72f, true, trunk);
            out.push_back(trunk);
            Roots();
            V3 tdir;
            V3 top = PointAt(trunk, 1.0f, &tdir);
            // Knob on the cut top itself.
            Knob(top - tdir * 0.1f, tdir, sp.trunkR * 0.75f);
            // 2-4 stubby cut limbs.
            int limbs = rng.IRange(2, 4);
            float az = rng.Range(0, 2 * kPi);
            for (int i = 0; i < limbs; ++i)
            {
                az += 2 * kPi / static_cast<float>(limbs) + rng.Range(-0.5f, 0.5f);
                float t = rng.Range(0.78f, 0.95f);
                V3 pd;
                V3 p = PointAt(trunk, t, &pd);
                V3 side = Rotate(AnyPerp(pd), pd, az);
                float ang = rng.Range(28, 50) * (kPi / 180.0f);
                V3 dir = Normalize(pd * std::cos(ang) + side * std::sin(ang));
                float len = rng.Range(0.6f, 1.6f);
                float rr = RadiusAt(trunk, t) * rng.Range(0.5f, 0.68f);
                Branch limb;
                limb.sides = 7;
                GrowLine(p, dir, len, 0.3f, 0.25f, 0.2f, 0.0f, limb.pts);
                Taper(limb, rr, rr * 0.8f, 1.0f);
                limb.capEnd = true;
                limb.Leaves(p, pd, RadiusAt(trunk, t), t, 0);
                if (limb.pts.size() < 2) continue;
                V3 end = limb.pts.back();
                V3 ed = Normalize(limb.pts.back() - limb.pts[limb.pts.size() - 2]);
                out.push_back(limb);
                Knob(end - ed * (rr * 0.3f), ed, rr * 0.85f);
            }
            // Epicormic tufts lower on the trunk.
            int tufts = rng.IRange(1, 3);
            for (int i = 0; i < tufts; ++i)
            {
                float t = rng.Range(0.35f, 0.7f);
                V3 pd;
                V3 p = PointAt(trunk, t, &pd);
                V3 side = Rotate(AnyPerp(pd), pd, rng.Range(0, 2 * kPi));
                float rr = RadiusAt(trunk, t);
                V3 kp = p + side * (rr * 0.75f);
                Branch k;
                k.sides = 6;
                k.form = Branch::Form::Lump;
                k.capStart = k.capEnd = true;
                k.pts = {kp - side * (rr * 0.3f), kp + side * (rr * 0.2f), kp + side * (rr * 0.5f)};
                k.radii = {rr * 0.35f, rr * 0.42f, rr * 0.3f};
                out.push_back(k);
                int n = rng.IRange(2, 5);
                for (int j = 0; j < n; ++j)
                {
                    Branch s;
                    s.sides = 4;
                    V3 sd = Normalize(side * 0.6f + V3{0, 1, 0} + rng.InSphere() * 0.4f);
                    GrowLine(kp + side * (rr * 0.3f), sd, rng.Range(0.4f, 1.3f), 0.4f, 0.15f, 0.6f, 0.0f, s.pts);
                    Taper(s, 0.016f, kTipRadius, 1.0f);
                    out.push_back(s);
                }
            }
            return;
        }

        Branch trunk;
        // A forking tree's trunk ends a little above the fork; the leaders carry the crown.
        float trunkLen = sp.forks > 0 ? sp.height * (sp.forkT + 0.16f) : sp.height;
        Trunk(base, trunkLen, sp.trunkR, std::max(0.02f, sp.trunkR * sp.topR), false, trunk);
        out.push_back(trunk);
        Roots();
        // Co-dominant leaders: the vase-shaped split typical of mature urban lindens and poplars.
        float az = rng.Range(0, 2 * kPi);
        for (int f = 0; f < sp.forks; ++f)
        {
            float ht = sp.forkT + rng.Range(-0.05f, 0.08f);
            float t = Clamp(ht * sp.height / trunkLen, 0.0f, 0.97f);
            V3 pd;
            V3 p = PointAt(trunk, t, &pd);
            az += 2 * kPi / static_cast<float>(sp.forks) + rng.Range(-0.5f, 0.5f);
            V3 side = Rotate(AnyPerp(pd), pd, az);
            float ang = rng.Range(sp.forkAngMin, sp.forkAngMax) * (kPi / 180.0f);
            V3 dir = Normalize(pd * std::cos(ang) + side * std::sin(ang));
            float len = sp.height * (1.0f - ht) * rng.Range(0.85f, 1.05f);
            float rr = RadiusAt(trunk, t) * rng.Range(0.65f, 0.8f);
            Branch lead;
            lead.sides = 7;
            GrowLine(p, dir, len, 0.45f, sp.trunkGnarl * 1.8f, sp.forkUp, 0.0f, lead.pts);
            Taper(lead, rr, std::max(0.015f, rr * 0.3f), 0.9f);
            lead.vStart = rng.Range(0, 3);
            lead.Leaves(p, pd, RadiusAt(trunk, t), t, 1);
            out.push_back(lead);
            Branch lc = lead;
            Spawn(lc, len, 2, 1.0f);
        }
        Branch copy = trunk;
        const size_t limbs = out.size();
        Spawn(copy, trunkLen, 1, 1.0f);
        if (sp.forks > 0) TaperLeader(limbs);
    }

    // Above the fork the trunk of a forking tree is only its weakest leader: it thins to a shoot instead of ending as a
    // stump between the others. After Spawn, so the limbs (from index `limbs` on) keep the sizes they were grown with.
    void TaperLeader(size_t limbs)
    {
        Branch& trunk = out.front();
        float fork = 0;
        for (const Branch& b : out)
            if (b.parentR > 0 && b.parentLevel == 1) fork = std::max(fork, b.parentT);
        const Branch was = trunk;
        const float last = static_cast<float>(trunk.pts.size() - 1);
        for (size_t i = 0; i < trunk.pts.size(); ++i)
        {
            const float t = static_cast<float>(i) / last;
            const float r = RadiusAt(was, fork);
            if (t > fork) trunk.radii[i] = LerpF(0.62f * r, 0.10f * r, (t - fork) / std::max(1e-3f, 1.0f - fork));
        }
        for (size_t i = limbs; i < out.size(); ++i)
            if (out[i].parentLevel == 0 && out[i].parentR > 0)
            {
                const float r = RadiusAt(trunk, out[i].parentT), cap = 0.75f * r;
                const float k = std::min(1.0f, cap / out[i].radii.front());
                for (float& x : out[i].radii) x = std::max(std::min(x, kTipRadius), x * k);
                out[i].parentR = r;
            }
    }

    // The crown's cost in the budget: what the skeleton cost as the flat tubes it was tuned with. It only decides how many
    // fine twigs a tree may grow, so the crowns keep their shape whatever the mesher spends on them.
    size_t Triangles() const
    {
        size_t t = roots.size() * 20;
        for (const Branch& b : out)
        {
            if (b.pts.size() < 2) continue;
            t += static_cast<size_t>(b.sides) * 2 * (b.pts.size() - 1);
            if (b.capStart) t += static_cast<size_t>(b.sides);
            if (b.capEnd) t += static_cast<size_t>(b.sides);
        }
        return t;
    }
};

// Skins one tree's branches. Every stem is a chain of rings round a smoothed centre line; each ring has as many sides as
// its radius needs at the distance it can be seen from, and rings of different counts are zipped together.
class StemMesher
{
public:
    StemMesher(MeshBuilder& b, const TreeGen& g, float ground, float snow) : b_(b), g_(g), ground_(ground), snow_(snow) {}

    void Emit(const Branch& br)
    {
        if (br.pts.size() < 2) return;
        br_ = &br;
        Centre();
        Rings();
        if (rings_.size() < 2) return;
        Frames();
        while (Unfold()) Frames();
        lattice_ = BarkPickLattice(2.0f * kPi * refR_);
        const size_t firstIndex = b_.mesh().indices.size();
        std::vector<uint32_t> prev, cur;
        std::vector<V3> prevP, curP, prevN, curN;
        for (size_t j = 0; j < rings_.size(); ++j)
        {
            Skin(j, cur, curP, curN);
            if (j > 0) Zip(prev, prevP, prevN, cur, curP, curN);
            prev.swap(cur);
            prevP.swap(curP);
            prevN.swap(curN);
        }
        FaceNormals(firstIndex);
    }

private:
    struct Node { V3 p; float r, d; };
    struct Ring
    {
        V3 c, dir, ref, side;   // centre, axis, two unit vectors across it (angle a: ref cos a - side sin a)
        float r = 0, d = 0;     // radius without foot, collar and furrows; distance along the centre line
        int n = 3;
    };
    static constexpr float kFurrowTop = 3.0f;      // furrows are geometry below this height, faded out from 2.2 m
    static constexpr float kFurrowCell = 0.041f;   // vertex spacing round and along the furrowed foot (m)
    static constexpr float kFootZone = 1.2f;       // the root flare is spent by this height
    static constexpr float kRootDepth = 0.26f;     // the trunk's skin ends this far under the ground

    bool Is(Branch::Form f) const { return br_->form == f; }
    float Height(V3 p) const { return p.y - ground_; }
    bool Furrows() const { return refR_ > 0.09f; }
    float FurrowEnd() const { return g_.sp.bark == BARK_BIRCH ? 1.15f * BarkBirchFootHeight(b_.seed) : kFurrowTop; }

    // Shoots bend in straight pieces only above this height. Birch shoots hang where people pass, and their arcs show it most.
    float SmoothTop() const { return g_.sp.bark == BARK_BIRCH ? 7.0f : 4.0f; }

    // Smooth centre line: Hermite through the skeleton's points with chord-weighted tangents, sampled finely where the
    // stem is thick enough for a bend to show as a corner.
    void Centre()
    {
        std::vector<V3> p = br_->pts;
        const size_t n = p.size();
        c_.clear();
        // A branch the wall turned back has a corner sharper than its own thickness; rings would fold there. Ease it.
        for (int pass = 0; pass < 12; ++pass)
        {
            bool sharp = false;
            const std::vector<V3> was = p;
            for (size_t i = 1; i + 1 < n; ++i)
                if (Dot(Normalize(was[i] - was[i - 1]), Normalize(was[i + 1] - was[i])) < 0.87f)
                {
                    p[i] = was[i] * 0.4f + (was[i - 1] + was[i + 1]) * 0.3f;
                    sharp = true;
                }
            if (!sharp) break;
        }
        std::vector<V3> tan(n);
        for (size_t i = 0; i < n; ++i)
        {
            const V3 a = i > 0 ? p[i] - p[i - 1] : p[1] - p[0], b = i + 1 < n ? p[i + 1] - p[i] : a;
            const float la = std::max(Length(a), 1e-5f), lb = std::max(Length(b), 1e-5f);
            tan[i] = Normalize(a * (lb / la) + b * (la / lb));
        }
        float d = 0;
        if (Is(Branch::Form::Trunk))
        {   // down to the roots' depth, straight on
            const float under = std::max(0.0f, Height(p[0]) + kRootDepth);
            if (under > 0.01f) c_.push_back({p[0] - tan[0] * (under / std::max(0.5f, tan[0].y)), br_->radii[0], 0});
        }
        for (size_t i = 0; i + 1 < n; ++i)
        {
            const float len = Length(p[i + 1] - p[i]);
            int k = br_->radii[i] > 0.03f ? 8 : 1;
            if (k == 1 && Height(p[i]) < SmoothTop())
            {   // as many pieces as keep each corner under about 7 degrees
                const float turn = std::acos(Clamp(Dot(tan[i], tan[i + 1]), -1.0f, 1.0f));
                k = std::clamp(static_cast<int>(std::ceil(turn / 0.12f)), 1, 6);
            }
            for (int s = 0; s <= k; ++s)
            {
                if (s == k && i + 2 < n) break;
                const float t = static_cast<float>(s) / static_cast<float>(k), t2 = t * t, t3 = t2 * t;
                const V3 q = p[i] * (2 * t3 - 3 * t2 + 1) + tan[i] * (len * (t3 - 2 * t2 + t)) +
                             p[i + 1] * (-2 * t3 + 3 * t2) + tan[i + 1] * (len * (t3 - t2));
                if (!c_.empty()) d += Length(q - c_.back().p);
                c_.push_back({q, LerpF(br_->radii[i], br_->radii[i + 1], t), d});
            }
        }
        length_ = d;
    }
    void At(float d, V3& p, float& r) const
    {
        size_t i = 0;
        while (i + 2 < c_.size() && c_[i + 1].d < d) ++i;
        const float w = std::max(1e-6f, c_[i + 1].d - c_[i].d), t = Clamp((d - c_[i].d) / w, 0.0f, 1.0f);
        p = Lerp(c_[i].p, c_[i + 1].p, t);
        r = LerpF(c_[i].r, c_[i + 1].r, t);
    }

    void Rings()
    {
        rings_.clear();
        const bool trunk = Is(Branch::Form::Trunk), lump = Is(Branch::Form::Lump);
        refR_ = c_.front().r;
        if (trunk)
            for (const Node& q : c_)
                if (Height(q.p) >= 1.3f) { refR_ = q.r; break; }
        if (lump)
            for (const Node& q : c_) refR_ = std::max(refR_, q.r);
        // The collar: where the limb comes out of its parent's bark, and how far down it can start unseen.
        surface_ = collar_ = neck_ = 0;
        float start = 0;
        const float baseR = c_.front().r;
        if (br_->parentR > 0 && !lump)
        {
            const float sn = std::max(0.3f, Length(Cross(Normalize(br_->pts[1] - br_->pts[0]), br_->parentDir)));
            surface_ = std::min(br_->parentR / sn, 0.6f * length_);
            collar_ = 0.42f * RfSmooth(0.45f, 0.75f, sn);   // a co-dominant leader parts from the trunk without a collar
            // The first ring is open: it must lie wholly inside the parent, its outer rim too (a pollard's limb is nearly as
            // thick as its trunk, and a ring just under the bark would stand out at both sides as a plank).
            const float rim = std::min(0.78f * br_->parentR, (1.0f + collar_) * baseR) * std::sqrt(std::max(0.0f, 1.0f - sn * sn));
            const float inside = std::max(0.0f, 0.88f * br_->parentR - rim);
            if (baseR > 0.03f) start = std::min(std::max(0.0f, surface_ - 0.8f * baseR - 0.25f * br_->parentR), inside / sn);
            neck_ = 0.6f * br_->parentR / sn;
        }
        std::vector<float> at;
        if (baseR <= 0.03f && !trunk && !lump)
            for (const Node& q : c_) at.push_back(q.d);
        else
        {
            float d = start;
            while (d < length_ - 0.02f)
            {
                at.push_back(d);
                V3 p;
                float r;
                At(d, p, r);
                const float h = Height(p);
                float step = Clamp(9.0f * r, 0.18f, 0.45f);
                if (lump) step = 0.35f * refR_;
                else if (trunk && Furrows() && h < kFurrowTop) step = h < FurrowEnd() ? 1.3f * kFurrowCell : 0.16f;
                // Closer rings through a bend, so it reads as a curve and not as a mitre.
                const bool fine = g_.sp.bark == BARK_BIRCH && h < SmoothTop();
                for (int half = 0; half < (fine ? 3 : 2) && !lump; ++half)
                {
                    V3 q1, q2, q3;
                    float unused;
                    At(d + 0.05f * step, q1, unused);
                    At(d + step, q2, unused);
                    At(d + 1.05f * step, q3, unused);
                    if (Dot(Normalize(q1 - p), Normalize(q3 - q2)) < (fine ? 0.98f : 0.90f)) step *= 0.5f;
                }
                if (trunk && h < kFootZone) step = std::min(step, h < 0.22f ? 0.032f : 0.06f);
                if (surface_ > 0 && baseR > 0.04f && d < surface_ + 2.2f * baseR) step = 0.75f * baseR;
                d += step;
            }
            at.push_back(length_);
        }
        for (float d : at)
        {
            Ring q;
            At(d, q.c, q.r);
            q.d = d;
            // Grows out of its parent: never wider than it where the two start, so no open end shows beside it.
            if (br_->parentR > 0 && !lump) q.r = std::min(q.r, (0.78f * br_->parentR + 0.35f * std::max(0.0f, d - neck_)) / Collar(d));
            rings_.push_back(q);
        }
        if (rings_.size() < 2) return;
        // Closed ends: a dome instead of a flat cut (what is cut flat sits inside a pollard's head).
        auto dome = [&](bool end) {
            const Ring e = end ? rings_.back() : rings_.front();
            const V3 out = end ? Normalize(rings_.back().c - rings_[rings_.size() - 2].c) : Normalize(rings_[0].c - rings_[1].c);
            const float kD[3] = {0.40f, 0.68f, 0.80f}, kR[3] = {0.84f, 0.45f, 0.03f};
            for (int i = 0; i < 3; ++i)
            {
                Ring q = e;
                q.c = e.c + out * (e.r * kD[i]);
                q.r = e.r * kR[i];
                q.d = e.d + (end ? 1.0f : -1.0f) * e.r * kD[i];
                if (end) rings_.push_back(q);
                else rings_.insert(rings_.begin(), q);
            }
        };
        if (br_->capStart) dome(false);
        if (br_->capEnd) dome(true);
        else if (!trunk || rings_.back().r < 0.05f) rings_.back().r *= 0.5f;   // a shoot ends in a blunt bud, 2-3 mm wide
        // Sides: what the radius needs at this height, kept while it is not a quarter too many.
        int n = 0;
        for (Ring& q : rings_)
        {
            const float h = Height(q.c);
            int need = BarkSides((refR_ > 0.05f ? 1.08f : 1.0f) * q.r * Collar(q.d), h);   // 1.08: the stem is out of round
            if (lump) need = std::max(BarkSides(1.3f * refR_, h), 9);
            if (trunk && Furrows() && h < FurrowEnd()) need = std::max(need, static_cast<int>(2.0f * kPi * refR_ / kFurrowCell));
            if (trunk && h < kFootZone) need = std::max(need, 30);
            if (trunk && h < 0.35f) need = std::max(need, static_cast<int>(2.0f * kPi * 1.6f * refR_ / 0.05f));   // the roots' tips
            if (need > n || need * 4 < n * 3) n = need;
            q.n = n;
        }
    }

    void Frames()
    {
        const size_t n = rings_.size();
        for (size_t i = 0; i < n; ++i)
        {
            const V3 a = rings_[i > 0 ? i - 1 : 0].c, c = rings_[std::min(i + 1, n - 1)].c;
            V3 dir = Normalize(c - a);
            // The foot stands level whatever the trunk's lean, so its roots enter the ground together.
            if (Is(Branch::Form::Trunk)) dir = Normalize(Lerp({0, 1, 0}, dir, RfSmooth(0.1f, 1.0f, Height(rings_[i].c))));
            rings_[i].dir = dir;
            V3 ref = i == 0 ? AnyPerp(dir) : rings_[i - 1].ref;
            ref = ref - dir * Dot(ref, dir);
            rings_[i].ref = Length(ref) > 1e-4f ? Normalize(ref) : AnyPerp(dir);
            rings_[i].side = Cross(dir, rings_[i].ref);
        }
    }

    // Two neighbouring rings cross on the inside of a bend tighter than the stem is thick: drop the later one (the last ring
    // stays and takes the one before it). True if a ring went.
    bool Unfold()
    {
        for (size_t i = 1; i < rings_.size() && rings_.size() > 2; ++i)
        {
            const Ring &a = rings_[i - 1], &q = rings_[i];
            const float gap = std::min(Dot(q.c - a.c, a.dir), Dot(q.c - a.c, q.dir));
            if (gap > 1.6f * std::max(a.r, q.r) * Length(q.dir - a.dir)) continue;
            rings_.erase(rings_.begin() + static_cast<ptrdiff_t>(i + 1 < rings_.size() ? i : i - 1));
            return true;
        }
        return false;
    }

    // In a tight bend or a crotch a few smooth normals point behind one of their triangles: lean those toward it.
    void FaceNormals(size_t firstIndex)
    {
        Mesh& m = b_.mesh();
        auto v3 = [](float3 v) { return V3{v.x, v.y, v.z}; };
        for (int pass = 0; pass < 4; ++pass)
            for (size_t t = firstIndex; t + 2 < m.indices.size(); t += 3)
            {
                Vertex* v[3] = {&m.vertices[m.indices[t]], &m.vertices[m.indices[t + 1]], &m.vertices[m.indices[t + 2]]};
                const V3 face = Normalize(Cross(v3(v[1]->pos) - v3(v[0]->pos), v3(v[2]->pos) - v3(v[0]->pos)));
                for (Vertex* q : v)
                {
                    const V3 n = v3(q->normal);
                    const float d = Dot(n, face);
                    if (d >= 0.03f) continue;
                    const V3 k = Normalize(n + face * (0.08f - d));
                    const V3 T = Normalize(v3(q->tangent) - k * Dot(v3(q->tangent), k));
                    V3 B = Cross(k, T);
                    if (Dot(B, v3(q->bitangent)) < 0) B = -B;
                    q->normal = {k.x, k.y, k.z};
                    q->tangent = {T.x, T.y, T.z};
                    q->bitangent = {B.x, B.y, B.z};
                }
            }
    }

    // Swelling of a limb where it leaves the stem (branch collar), 1 away from it.
    float Collar(float d) const
    {
        if (surface_ <= 0 || c_.front().r <= 0.02f) return 1.0f;
        return 1.0f + collar_ * std::exp(-std::max(0.0f, d - surface_) / (1.1f * c_.front().r));
    }
    // Radius of ring q at angle a (radians) without furrows and snow: out-of-round stems, the root flare, lumps.
    float Radius(const Ring& q, float a) const
    {
        float r = q.r * Collar(q.d);
        if (Is(Branch::Form::Lump))
        {
            const V3 p = (q.c + (q.ref * std::cos(a) - q.side * std::sin(a)) * q.r) * (0.9f / refR_);
            return r * (0.80f + 0.40f * BarkNoise(p.x, p.y, p.z));
        }
        if (refR_ > 0.05f)
        {
            const float amp = g_.sp.bark == BARK_BIRCH ? 0.018f : (g_.sp.bark == BARK_POLLARD ? 0.06f : 0.035f);
            const float ph = 2.0f * kPi * b_.seed + 3.0f * br_->vStart;
            r *= 1.0f + amp * (std::sin(2 * a + ph + 0.35f * q.d) + 0.7f * std::sin(3 * a - 1.7f * ph + 0.5f * q.d) +
                               0.4f * std::sin(5 * a + 2.3f * ph - 0.4f * q.d));
        }
        const float h = Height(q.c), r0 = g_.sp.trunkR;
        if (Is(Branch::Form::Trunk) && h < kFootZone)
        {
            float swell = 0.20f * std::exp(-std::max(h, -0.12f) / (0.95f * r0));
            const float width = LerpF(0.30f, 0.55f, RfSmooth(0.0f, 2.6f * r0, h));   // narrower as the root leaves the trunk
            const float low = std::max(h, -0.05f);
            for (const TreeGen::Root& root : g_.roots)
            {
                const float da = std::remainder(a - root.az, 2.0f * kPi) / width;
                const float reach = 0.42f + 0.30f * (root.reach - 2.5f);
                // A buttress up the trunk, and a root that flattens out as it goes under, so the ground cuts it at a slant.
                swell += reach * (0.50f * std::exp(-low / (0.80f * r0)) + 0.75f * std::exp(-low / (0.13f * r0))) * std::exp(-da * da);
            }
            r *= 1.0f + std::min(swell, 2.0f) * (1.0f - RfSmooth(0.8f * kFootZone, kFootZone, h));
        }
        return r;
    }
    V3 Point(const Ring& q, float a) const { return q.c + (q.ref * std::cos(a) - q.side * std::sin(a)) * Radius(q, a); }

    void Skin(size_t j, std::vector<uint32_t>& ids, std::vector<V3>& pos, std::vector<V3>& nrm)
    {
        const Ring& q = rings_[j];
        const Ring& lo = rings_[j > 0 ? j - 1 : 0];
        const Ring& hi = rings_[std::min(j + 1, rings_.size() - 1)];
        const int bark = g_.sp.bark;
        ids.clear();
        pos.clear();
        nrm.clear();
        // A polygon in its circle is too narrow: grown to the circle's mean width it is off by half the sagitta, each way
        // (BarkSides counts on this).
        const float fn = static_cast<float>(q.n);
        const float widen = kPi / (fn * std::sin(kPi / fn));
        for (int k = 0; k <= q.n; ++k)
        {
            const float turn = static_cast<float>(k) / fn;
            const float a = 2.0f * kPi * static_cast<float>(k % q.n) / fn;
            const V3 radial = q.ref * std::cos(a) - q.side * std::sin(a);
            const float rad = Radius(q, a);
            V3 p = q.c + radial * (rad * widen);
            // The smooth surface's own normal from its two tangents.
            const V3 around = Normalize(Point(q, a + 0.04f) - Point(q, a - 0.04f));
            const V3 along = Point(hi, a) - Point(lo, a);
            V3 n = Length(along) > 1e-5f ? Normalize(Cross(along, around)) : radial;
            if (Dot(n, radial) < 0) n = -n;
            float pocket = 0;
            if (surface_ > 0 && c_.front().r > 0.02f)
            {   // the collar melts into the stem it grows from; the crotch above it shelters snow
                const float past = std::max(0.0f, q.d - surface_) / c_.front().r;
                V3 out = p - br_->parentAt;
                out = out - br_->parentDir * Dot(out, br_->parentDir);
                if (Length(out) > 1e-4f)
                {
                    out = Normalize(out);   // less in the crotch, where the two surfaces face each other
                    n = Normalize(Lerp(n, out, 0.55f * std::exp(-past / 0.5f) * Clamp(Dot(n, out) + 0.25f, 0.0f, 1.0f)));
                }
                pocket = std::exp(-past / 2.0f) * RfSmooth(0.02f, 0.05f, c_.front().r);
            }
            const float h = Height(p);
            const float t = br_->vStart + q.d - Slack(j, a);
            float lift = 0;
            if (Is(Branch::Form::Trunk) && Furrows() && h < kFurrowTop)
            {
                const float mask = BarkFurrowMask(bark, b_.seed, h, q.r, {p.x, p.y, p.z}) * (1.0f - RfSmooth(2.2f, kFurrowTop, h));
                const float2 uv = BarkScanUv(turn, t, lattice_, b_.seed);
                lift = mask * lattice_.w * BARK_SCAN_HEIGHT * (BarkRelief(uv.x, uv.y) - BARK_SCAN_HMEAN);
            }
            if (q.r > 0.04f)
            {   // no cushion on the part of a limb that is still inside its parent
                const float out = surface_ > 0 ? RfSmooth(surface_, surface_ + 1.2f * c_.front().r, q.d) : 1.0f;
                lift += out * BarkSnowDepth({n.x, n.y, n.z}, pocket, rad, h, {p.x, p.y, p.z}, snow_);
            }
            p = p + n * lift;
            const V3 T = Normalize(around - n * Dot(around, n));
            V3 B = Cross(n, T);
            if (Dot(B, q.dir) < 0) B = -B;
            const uint32_t id = b_.EmitUV(p, n, T, B, turn * 2.0f * kPi * refR_, t);
            Vertex& v = b_.mesh().vertices[id];
            // A burl is as old as the stem it swells from, whatever its own size.
            v.panelPos = {Is(Branch::Form::Lump) ? std::max(rad, 0.16f) : rad, pocket};
            v.panelSize = {static_cast<float>(bark), refR_};
            v.windowRect = lattice_;
            ids.push_back(id);
            pos.push_back(p);
            nrm.push_back(n);
        }
    }
    // On a root the skin runs outward as well as down: the bark's length along it is longer than the drop in height.
    // Metres to take off t so the scan is not stretched there.
    float Slack(size_t j, float a) const
    {
        if (!Is(Branch::Form::Trunk) || Height(rings_[j].c) > kFootZone) return 0;
        float extra = 0;
        V3 p = Point(rings_[j], a);
        for (size_t i = j; i + 1 < rings_.size() && Height(rings_[i].c) <= kFootZone; ++i)
        {
            const V3 up = Point(rings_[i + 1], a);
            extra += Length(up - p) - (rings_[i + 1].d - rings_[i].d);
            p = up;
        }
        return extra;
    }

    // Triangles between two rings with any number of sides: always advance the ring that lags behind.
    void Zip(const std::vector<uint32_t>& A, const std::vector<V3>& pa, const std::vector<V3>& na,
             const std::vector<uint32_t>& B, const std::vector<V3>& pb, const std::vector<V3>& nb)
    {
        const size_t n = A.size() - 1, m = B.size() - 1;
        size_t i = 0, k = 0;
        while (i < n || k < m)
        {
            if (k == m || (i < n && (i + 1) * m <= (k + 1) * n))
            {
                b_.Tri(A[i], A[i + 1], B[k], pa[i], pa[i + 1], pb[k], na[i] + na[i + 1] + nb[k]);
                ++i;
            }
            else
            {
                b_.Tri(A[i], B[k + 1], B[k], pa[i], pb[k + 1], pb[k], na[i] + nb[k + 1] + nb[k]);
                ++k;
            }
        }
    }

    MeshBuilder& b_;
    const TreeGen& g_;
    float ground_ = 0, snow_ = 0;
    const Branch* br_ = nullptr;
    std::vector<Node> c_;
    std::vector<Ring> rings_;
    float length_ = 0, refR_ = 0, surface_ = 0, collar_ = 0, neck_ = 0;
    float4 lattice_{};
};

Species MakeSpecies(Kind kind, Rng& r, float hMin, float hMax)
{
    Species s;
    s.kind = kind;
    LevelRule* L = s.rule;
    switch (kind)
    {
    case Kind::Birch:
        s.height = r.Range(hMin + 1.0f, LerpF(hMin, hMax, 0.72f));
        s.trunkR = s.height * r.Range(0.012f, 0.015f);
        s.lean = r.Range(0.04f, 0.13f);
        s.trunkGnarl = 0.05f;
        s.trunkUp = 0.06f;
        s.topR = 0.25f;
        s.levels = 4;
        s.crownRound = 0.2f;
        //      dens  tStart lenFr angMin angMax up     sag     gnarl  seg    radR   sides
        L[1] = {3.0f, 0.32f, 0.44f, 45, 70, 0.40f, 0.09f, 0.30f, 0.40f, 0.55f, 6};
        L[2] = {3.2f, 0.10f, 0.50f, 30, 55, 0.0f, 0.30f, 0.40f, 0.30f, 0.75f, 5};
        L[3] = {5.0f, 0.08f, 0.70f, 15, 35, -1.6f, 0.9f, 0.25f, 0.25f, 0.80f, 4};
        L[4] = {4.0f, 0.10f, 0.55f, 15, 30, -2.2f, 0.5f, 0.20f, 0.22f, 0.85f, 4};
        break;
    case Kind::Linden:
    {
        float upright = r.Uniform(); // 0 linden, 1 poplar
        s.height = r.Range(LerpF(hMin, hMax, 0.4f), LerpF(hMin, hMax, 0.92f));
        s.trunkR = s.height * r.Range(0.019f, 0.025f);
        s.lean = r.Range(0.0f, 0.05f);
        s.trunkGnarl = 0.08f;
        s.trunkUp = 0.3f;
        s.topR = 0.55f;
        s.forks = r.IRange(2, 4);
        s.forkT = LerpF(0.36f, 0.26f, upright) + r.Range(-0.04f, 0.04f);
        s.forkAngMin = LerpF(26, 12, upright);
        s.forkAngMax = LerpF(42, 24, upright);
        s.forkUp = LerpF(0.12f, 0.3f, upright);
        s.bark = upright > 0.5f ? BARK_POPLAR : BARK_LINDEN;
        s.levels = 4;
        s.crownRound = 1.0f - upright * 0.7f;
        float amin = LerpF(38, 24, upright), amax = LerpF(60, 40, upright);
        L[1] = {1.2f, 0.45f, 0.55f, 40, 65, 0.25f, 0.03f, 0.40f, 0.45f, 0.5f, 6};
        L[2] = {LerpF(1.8f, 2.4f, upright), 0.12f, LerpF(0.45f, 0.36f, upright), amin, amax,
                LerpF(0.25f, 0.5f, upright), 0.03f, 0.45f, 0.40f, 0.65f, 6};
        L[3] = {3.2f, 0.12f, 0.50f, 30, 52, 0.25f, 0.06f, 0.50f, 0.30f, 0.75f, 4};
        L[4] = {3.6f, 0.12f, 0.45f, 30, 55, 0.2f, 0.05f, 0.45f, 0.22f, 0.85f, 4};
        break;
    }
    case Kind::Pollard:
        s.bark = BARK_POLLARD;
        s.height = r.Range(3.6f, 5.4f);
        s.trunkR = r.Range(0.24f, 0.34f);
        s.lean = r.Range(0.02f, 0.09f);
        s.trunkGnarl = 0.12f;
        s.trunkUp = 0.5f;
        s.levels = 4;
        L[4] = {2.5f, 0.2f, 0.3f, 30, 50, 0.4f, 0.0f, 0.3f, 0.25f, 0.8f, 4};
        break;
    }
    return s;
}

float AreaDistance(const Area& a, float x, float z)
{
    float dx = std::max({a.x0 - x, 0.0f, x - a.x1});
    float dz = std::max({a.z0 - z, 0.0f, z - a.z1});
    return std::sqrt(dx * dx + dz * dz);
}

bool InArea(const Area& a, float x, float z, float m)
{
    return x >= a.x0 - m && x <= a.x1 + m && z >= a.z0 - m && z <= a.z1 + m;
}

struct Spot { float x, z; bool verge; };

bool SpotOk(const ScenerySite& site, const std::vector<Spot>& placed, float x, float z, float minSpacing)
{
    if (!InArea(site.courtyard, x, z, -2.0f)) return false;
    if (SiteBlocked(site, x, z, 1.5f)) return false;
    for (const Footprint& f : site.footprints)
        if (AreaDistance(f.area, x, z) < 2.5f) return false;
    float pdx = x - site.playground.x, pdz = z - site.playground.z;
    if (pdx * pdx + pdz * pdz < 4.0f * 4.0f) return false;
    for (const V3& e : site.entrances)
    {
        float dx = x - e.x, dz = z - e.z;
        if (dx * dx + dz * dz < 4.0f * 4.0f) return false;
        // Directly in front of the door: a corridor along the facade normal of the nearest block.
        const Footprint* best = nullptr;
        float bd = 1e30f;
        for (const Footprint& f : site.footprints)
        {
            float d = AreaDistance(f.area, e.x, e.z);
            if (d < bd) { bd = d; best = &f; }
        }
        if (best)
        {
            V3 n = best->courtyardDir;
            float along = dx * n.x + dz * n.z;
            float lateral = std::fabs(dx * n.z - dz * n.x);
            if (along > 0 && along < 12.0f && lateral < 3.0f) return false;
        }
    }
    for (const Spot& s : placed)
    {
        float dx = x - s.x, dz = z - s.z;
        if (dx * dx + dz * dz < minSpacing * minSpacing) return false;
    }
    return true;
}

} // namespace

// Trunk positions (x, 0, z) the trees use; also called by tools/treetest.cpp.
std::vector<V3> PlaceTrees(const Config& cfg, const ScenerySite& site);
std::vector<V3> PlaceTrees(const Config& cfg, const ScenerySite& site)
{
    const int count = std::max(0, cfg.Int("scenery", "trees", 14));
    const uint64_t seed = static_cast<uint64_t>(cfg.Int("scenery", "tree_seed", 7));
    Rng rng(HashU(seed, 0x7EE5));
    std::vector<Spot> placed;
    if (count == 0) return {};

    // Verge candidates: walk the long axis of each strip with 6-12 m steps. Where the strip itself is
    // too close to the facade (2.5 m rule) or the drive lane, the row moves outward, away from the
    // facade, to the first free line: the tree row along the lane that lines most such courtyards.
    std::vector<Spot> cands;
    for (size_t vi = 0; vi < site.verges.size(); ++vi)
    {
        const Area& v = site.verges[vi];
        bool alongX = (v.x1 - v.x0) >= (v.z1 - v.z0);
        float a0 = alongX ? v.x0 : v.z0, a1 = alongX ? v.x1 : v.z1;
        float c0 = alongX ? v.z0 : v.x0, c1 = alongX ? v.z1 : v.x1;
        // Outward = away from the nearest footprint centre.
        float vc = 0.5f * (c0 + c1), out = 1.0f, best = 1e30f;
        for (const Footprint& f : site.footprints)
        {
            float fc = alongX ? 0.5f * (f.area.z0 + f.area.z1) : 0.5f * (f.area.x0 + f.area.x1);
            float fa = alongX ? 0.5f * (f.area.x0 + f.area.x1) : 0.5f * (f.area.z0 + f.area.z1);
            float d = std::fabs(fc - vc) + std::fabs(fa - 0.5f * (a0 + a1));
            if (d < best) { best = d; out = vc >= fc ? 1.0f : -1.0f; }
        }
        float pos = a0 + rng.Range(1.0f, 5.0f);
        while (pos < a1 - 1.0f)
        {
            bool done = false;
            for (int band = 0; band < 14 && !done; ++band)
                for (int attempt = 0; attempt < 4 && !done; ++attempt)
                {
                    float cross = band == 0 ? LerpF(c0, c1, rng.Range(0.2f, 0.8f))
                                            : (out > 0 ? c1 : c0) + out * (static_cast<float>(band) + rng.Range(-0.4f, 0.4f));
                    float along = pos + rng.Range(-1.2f, 1.2f);
                    float x = alongX ? along : cross, z = alongX ? cross : along;
                    if (SpotOk(site, cands, x, z, 5.5f))
                    {
                        cands.push_back({x, z, true});
                        done = true;
                    }
                }
            pos += rng.Range(6.0f, 12.0f);
        }
    }
    // Shuffle, then rank: the main block's courtyard side first (that is what the camera sees), then
    // the rest near the main block, then everything else.
    for (size_t i = cands.size(); i > 1; --i) std::swap(cands[i - 1], cands[static_cast<size_t>(rng.NextU64() % i)]);
    std::stable_sort(cands.begin(), cands.end(), [&](const Spot& a, const Spot& b) {
        auto key = [&](const Spot& s) {
            if (site.footprints.empty()) return 0;
            const Footprint& f = site.footprints[0];
            float d = AreaDistance(f.area, s.x, s.z);
            float cxm = 0.5f * (f.area.x0 + f.area.x1), czm = 0.5f * (f.area.z0 + f.area.z1);
            bool front = (s.x - cxm) * f.courtyardDir.x + (s.z - czm) * f.courtyardDir.z > 0;
            return (front && d < 30.0f) ? 0 : (d < 30.0f ? 1 : 2);
        };
        return key(a) < key(b);
    });

    int openWanted = std::max(1, count / 4);
    int vergeWanted = count - openWanted;
    // The camera works the main block's courtyard side: at most a couple of trees go elsewhere.
    int elsewhere = 0;
    const int elsewhereMax = std::max(1, count / 7);
    for (const Spot& c : cands)
    {
        if (static_cast<int>(placed.size()) >= vergeWanted) break;
        bool front = true;
        if (!site.footprints.empty())
        {
            const Footprint& f = site.footprints[0];
            float cxm = 0.5f * (f.area.x0 + f.area.x1), czm = 0.5f * (f.area.z0 + f.area.z1);
            front = (c.x - cxm) * f.courtyardDir.x + (c.z - czm) * f.courtyardDir.z > 0 && AreaDistance(f.area, c.x, c.z) < 30.0f;
        }
        if (!front && elsewhere >= elsewhereMax) continue;
        if (SpotOk(site, placed, c.x, c.z, 5.5f))
        {
            placed.push_back(c);
            if (!front) ++elsewhere;
        }
    }
    // Open courtyard: the rest (and whatever the verges could not hold), kept away from the middle road.
    const Area& cy = site.courtyard;
    float cx0 = cy.x0, cx1 = cy.x1, cz0 = cy.z0, cz1 = cy.z1;
    if (!site.footprints.empty())
    {
        // Bias toward the part of the courtyard in front of the main block (within ~45 m).
        const Footprint& m = site.footprints[0];
        float fx0 = m.area.x0 - 15, fx1 = m.area.x1 + 15;
        cx0 = std::max(cx0, fx0);
        cx1 = std::min(cx1, fx1);
        float fz = m.courtyardDir.z < 0 ? m.area.z0 : m.area.z1;
        if (m.courtyardDir.z < 0) { cz1 = std::min(cz1, fz); cz0 = std::max(cz0, fz - 45.0f); }
        else { cz0 = std::max(cz0, fz); cz1 = std::min(cz1, fz + 45.0f); }
        if (cx0 >= cx1 || cz0 >= cz1) { cx0 = cy.x0; cx1 = cy.x1; cz0 = cy.z0; cz1 = cy.z1; }
    }
    for (int attempt = 0; attempt < 4000 && static_cast<int>(placed.size()) < count; ++attempt)
    {
        float x = rng.Range(cx0, cx1), z = rng.Range(cz0, cz1);
        float spacing = attempt < 2000 ? 9.0f : 5.0f;
        if (SpotOk(site, placed, x, z, spacing)) placed.push_back({x, z, false});
    }
    // Still short (tiny site)? Accept any free spot.
    for (int attempt = 0; attempt < 4000 && static_cast<int>(placed.size()) < count; ++attempt)
    {
        float x = rng.Range(cy.x0, cy.x1), z = rng.Range(cy.z0, cy.z1);
        if (SpotOk(site, placed, x, z, 4.0f)) placed.push_back({x, z, false});
    }
    std::vector<V3> res;
    for (const Spot& s : placed) res.push_back({s.x, site.groundY, s.z});
    return res;
}

void BuildTrees(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene)
{
    (void)scene;
    b.xf = Xform{};
    b.material = MAT_BARK;
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    b.uOff = b.vOff = 0;

    const std::vector<V3> spots = PlaceTrees(cfg, site);
    if (spots.empty()) return;
    const uint64_t seed = static_cast<uint64_t>(cfg.Int("scenery", "tree_seed", 7));
    const float hMin = cfg.Num("scenery", "tree_height_min", 8.0f);
    const float hMax = std::max(hMin + 0.5f, cfg.Num("scenery", "tree_height_max", 16.0f));
    const int pollards = std::clamp(cfg.Int("scenery", "tree_pollards", 2), 0, static_cast<int>(spots.size()));
    const size_t perTree = static_cast<size_t>(kTriangleBudget) / spots.size();

    // Kinds: the pollards go to verge spots near the main block (pruned by the housing office),
    // the rest alternate birch / linden-poplar with a seeded shuffle.
    std::vector<Kind> kinds(spots.size(), Kind::Birch);
    Rng kr(HashU(seed, 0xC1D5));
    for (size_t i = 0; i < kinds.size(); ++i) kinds[i] = (i % 2 == 0) ? Kind::Birch : Kind::Linden;
    for (size_t i = kinds.size(); i > 1; --i) std::swap(kinds[i - 1], kinds[static_cast<size_t>(kr.NextU64() % i)]);
    for (int p = 0; p < pollards; ++p)
        kinds[static_cast<size_t>(p) * 3 % kinds.size()] = Kind::Pollard;

    const float snow = cfg.Num("weather", "snow", 0.0f);
    int bent = 0, clipped = 0;
    const size_t tri0 = b.mesh().indices.size() / 3;
    for (size_t i = 0; i < spots.size(); ++i)
    {
        Rng sr(HashU(seed, 0x5BEC, i));
        Species sp = MakeSpecies(kinds[i], sr, hMin, hMax);
        uint64_t growSeed = HashU(seed, 0x6A0E, i);
        TreeGen g(growSeed);
        g.sp = sp;
        g.site = &site;
        g.Grow(spots[i]);
        // Over budget: regrow with fewer fine twigs (same seed, so the big shape stays similar).
        for (int pass = 0; pass < 12 && g.Triangles() > perTree; ++pass)
        {
            g.density *= 0.8f * std::sqrt(static_cast<float>(perTree) / static_cast<float>(g.Triangles()));
            if (pass >= 4 && g.sp.levels > 2) { --g.sp.levels; g.density = 1.0f; } // drop the finest level
            g.rng = Rng(growSeed);
            g.Grow(spots[i]);
        }
        b.seed = Hash01(seed, 0x5EED, i);
        const float ground = site.groundAt ? site.groundAt(spots[i].x, spots[i].z) : spots[i].y;
        StemMesher mesher(b, g, ground, snow);
        for (const Branch& br : g.out) mesher.Emit(br);
        bent += g.bent;
        clipped += g.clipped;
    }
    const size_t emitted = b.mesh().indices.size() / 3 - tri0;
    std::printf("[trees] %zu trees (%d pollarded), %zu triangles (budget %d); %d branch steps bent away from walls, %d stopped\n",
                spots.size(), pollards, emitted, kMeshBudget, bent, clipped);
}

} // namespace sw::geo

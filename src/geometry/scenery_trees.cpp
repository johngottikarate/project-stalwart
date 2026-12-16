// scenery_trees.cpp - bare courtyard trees ([scenery] trees, tree_seed, tree_height_min/max).
//
// Three kinds, all grown by one recursive branch generator:
//   birch    slender, slightly leaning, many thin limbs that arch out and then droop, hanging twigs
//   linden   thicker trunk, upright rounded crown (poplar-like when `upright` is high)
//   pollard  topped stump: short fat trunk, knobbly "fists" at the cut ends, bundles of straight shoots
// A tree is first grown as a skeleton (polylines + radii), its triangle cost counted, and regrown with
// fewer fine twigs if it exceeds its share of the budget; only then is it emitted as tapered Tubes.
// Placement: mostly along site.verges (6-12 m spacing, jittered), a few in the open courtyard.
#include "geometry/scenery_parts.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sw::geo {

namespace {

constexpr float kMinBranchRadius = 0.013f; // no branch starts thinner than this
constexpr float kTipRadius = 0.005f;
constexpr int kTriangleBudget = 240000;    // all trees together (hard limit is 250k)

enum class Kind { Birch, Linden, Pollard };

struct Branch
{
    std::vector<V3> pts;
    std::vector<float> radii;
    int sides = 4;
    bool capStart = false, capEnd = false;
    float vStart = 0;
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
            out.push_back(br);
            Branch copy = out.back();
            Spawn(copy, len, level + 1, 1.0f);
        }
    }

    // Root flare: a few short buttress roots that dive into the ground.
    void Roots(V3 base, float r0)
    {
        int n = rng.IRange(3, 5);
        float az = rng.Range(0, 2 * kPi);
        for (int i = 0; i < n; ++i)
        {
            az += 2 * kPi / static_cast<float>(n) + rng.Range(-0.4f, 0.4f);
            V3 d{std::cos(az), 0, std::sin(az)};
            float len = r0 * rng.Range(2.5f, 4.0f);
            Branch br;
            br.sides = 5;
            V3 p0 = base + V3{0, r0 * 0.9f, 0};
            br.pts = {p0, p0 + d * (len * 0.4f) + V3{0, -r0 * 0.45f, 0}, p0 + d * len + V3{0, -r0 * 1.3f, 0}};
            br.radii = {r0 * 0.55f, r0 * 0.35f, r0 * 0.12f};
            out.push_back(br);
        }
    }

    void Trunk(V3 base, float height, float r0, float topR, bool capTop, Branch& trunk)
    {
        float leanAz = rng.Range(0, 2 * kPi);
        V3 dir = Normalize(V3{std::cos(leanAz) * std::sin(sp.lean), std::cos(sp.lean), std::sin(leanAz) * std::sin(sp.lean)});
        trunk.sides = 8;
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
            float r = LerpF(r0, topR, std::pow(t, 0.85f));
            r *= 1.0f + 0.7f * std::exp(-std::max(0.0f, h + 0.15f) / 0.28f); // flare
            trunk.radii[i] = std::max(kTipRadius, r);
        }
        trunk.vStart = rng.Range(0, 5);
    }

    // A knobbly pollard head: a fat lump plus burls, sprouting straight shoots.
    void Knob(V3 p, V3 dir, float r)
    {
        Branch k;
        k.sides = 7;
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
            Roots(base, sp.trunkR);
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
        Roots(base, sp.trunkR);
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
            out.push_back(lead);
            Branch lc = lead;
            Spawn(lc, len, 2, 1.0f);
        }
        Branch copy = trunk;
        Spawn(copy, trunkLen, 1, 1.0f);
    }

    size_t Triangles() const
    {
        size_t t = 0;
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

    size_t totalTris = 0;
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
        for (const Branch& br : g.out)
            b.Tube(br.pts, br.radii, br.sides, br.capStart, br.capEnd, br.vStart);
        totalTris += g.Triangles();
        bent += g.bent;
        clipped += g.clipped;
    }
    const size_t emitted = b.mesh().indices.size() / 3 - tri0;
    std::printf("[trees] %zu trees (%d pollarded), %zu triangles (budget %d); %d branch steps bent away from walls, %d stopped\n",
                spots.size(), pollards, emitted, kTriangleBudget, bent, clipped);
    (void)totalTris;
}

} // namespace sw::geo

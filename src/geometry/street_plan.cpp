// street_plan.cpp - PlanStreet / FinishStreetPlan and the analytic design heights (street track).
//
// Every dimension below is a named default that [street] can override. The references behind them are
// in docs/agent-reports/street.md:
//   - SNiP 2.07.01-89* p. 2.9*: drives at facades with entrances 5.5 m, dead ends <= 150 m with a turning
//     area; sidewalks raised 0.15 m above the drive; crossings at one level with ramps. Table 8*: secondary
//     drive lane 3.5 m, main drive 2 x 2.75 m. p. 6.22*: curb radii 5-8 m.
//   - SNiP 2.07.01-89* Appendix 1 item 2*: fire access drive 5-8 m from the wall (buildings up to 10 floors).
//   - SanPiN 42-128-4690-88 p. 2.2.3: container pads 20-100 m from dwellings, play and rest areas.
//   - GOST 6665-91: road curb BR 100.30.15 (1.0 x 0.30 x 0.15 m), garden curb BR 100.20.8.
//   - turning areas 12 x 12 m (15 x 15 m for refuse vehicles); GAZ-53 based body trucks (53M, KO-413),
//     6.4 x 2.38 m; VAZ-2101 4.07 x 1.61 m.
// World frame: the main block must face -Z (facing_degrees 0); the plan is laid out from its frame
// (local x along the facade, "out" = distance from the courtyard facade).
#include "geometry/street.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sw::geo {
namespace {

constexpr float kTwoPi = 2.0f * kPi;

float SmoothStep01(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

bool InA(const Area& a, float x, float z, float m = 0.0f)
{
    return x >= a.x0 - m && x <= a.x1 + m && z >= a.z0 - m && z <= a.z1 + m;
}

float ADist(const Area& a, float x, float z)
{
    const float dx = std::max({a.x0 - x, 0.0f, x - a.x1});
    const float dz = std::max({a.z0 - z, 0.0f, z - a.z1});
    return std::sqrt(dx * dx + dz * dz);
}

Area Rect(float x0, float z0, float x1, float z1)
{
    return {std::min(x0, x1), std::min(z0, z1), std::max(x0, x1), std::max(z0, z1)};
}

float SegDist(V3 a, V3 b, float x, float z)
{
    const float dx = b.x - a.x, dz = b.z - a.z, l2 = dx * dx + dz * dz;
    const float t = l2 > 1e-8f ? Clamp(((x - a.x) * dx + (z - a.z) * dz) / l2, 0.0f, 1.0f) : 0.0f;
    const float ex = x - (a.x + t * dx), ez = z - (a.z + t * dz);
    return std::sqrt(ex * ex + ez * ez);
}

// Periodic cosine sag between the low points (0 at every low, `sag` midway).
float Sag(const std::vector<float>& lows, float sag, float a)
{
    if (lows.empty() || sag == 0.0f) return 0.0f;
    float t;
    if (lows.size() == 1)
        t = (a - lows[0]) / 40.0f;
    else if (a <= lows.front())
        t = (a - lows.front()) / (lows[1] - lows[0]);
    else if (a >= lows.back())
        t = (a - lows.back()) / (lows.back() - lows[lows.size() - 2]);
    else
    {
        size_t i = 0;
        while (i + 2 < lows.size() && a > lows[i + 1]) ++i;
        t = (a - lows[i]) / (lows[i + 1] - lows[i]);
    }
    t -= std::floor(t);
    return sag * 0.5f * (1.0f - std::cos(kTwoPi * t));
}

float SurfaceH(const StreetPlan::Surface& s, float x, float z)
{
    const float along = s.axis == 0 ? x : z;
    const float lat = Clamp(s.axis == 0 ? z : x, s.latLo, s.latHi);
    return s.base - s.crossFall * std::fabs(lat - s.highLat) + Sag(s.lows, s.sag, along);
}

// Arc points (centre c, radius r) from angle a0 to a1 (degrees, 0 = +x, 90 = +z), about every `step` metres.
std::vector<V3> Arc(V3 c, float r, float a0, float a1, float step, bool skipFirst = false)
{
    std::vector<V3> out;
    const float len = std::fabs(a1 - a0) * kPi / 180.0f * r;
    const int n = std::max(2, static_cast<int>(std::ceil(len / step)));
    for (int i = skipFirst ? 1 : 0; i <= n; ++i)
    {
        const float a = (a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(n)) * kPi / 180.0f;
        out.push_back({c.x + r * std::cos(a), 0, c.z + r * std::sin(a)});
    }
    return out;
}

void Append(std::vector<V3>& dst, const std::vector<V3>& src)
{
    for (const V3& p : src)
        if (dst.empty() || Length(p - dst.back()) > 1e-3f) dst.push_back(p);
}

// Straight run from the last point to p, resampled about every `step` metres (paths are tested segment by segment).
void LineTo(std::vector<V3>& pts, V3 p, float step)
{
    if (pts.empty())
    {
        pts.push_back(p);
        return;
    }
    const V3 a = pts.back();
    const float len = Length(p - a);
    const int n = std::max(1, static_cast<int>(std::ceil(len / step)));
    for (int i = 1; i <= n; ++i) pts.push_back(Lerp(a, p, static_cast<float>(i) / static_cast<float>(n)));
}

SceneGeometry::LayoutBox Box(const std::string& name, const std::string& kind, V3 c, V3 h, float yaw = 0)
{
    SceneGeometry::LayoutBox b;
    b.name = name;
    b.kind = kind;
    b.center = {c.x, c.y, c.z};
    b.halfExtent = {h.x, h.y, h.z};
    b.yawDegrees = yaw;
    return b;
}

} // namespace

// ============================================================================================ queries
bool StreetPlan::IsHard(float x, float z) const
{
    for (const Surface& s : surfaces)
        if (InA(s.area, x, z)) return true;
    for (const Fillet& f : fillets)
        if (InA(f.box, x, z))
        {
            const float dx = x - f.c.x, dz = z - f.c.z;
            return dx * dx + dz * dz > f.r * f.r;
        }
    return false;
}

float StreetPlan::HardDist(float x, float z) const
{
    if (IsHard(x, z)) return 0.0f;
    float d = 1e30f;
    for (const Surface& s : surfaces) d = std::min(d, ADist(s.area, x, z));
    for (const Fillet& f : fillets)
        if (InA(f.box, x, z))
        {
            const float r = std::sqrt((x - f.c.x) * (x - f.c.x) + (z - f.c.z) * (z - f.c.z));
            d = std::min(d, f.r - r);
        }
    return std::max(d, 0.0f);
}

bool StreetPlan::DesignY(float x, float z, float R, float& y) const
{
    float acc = 0, ws = 0;
    for (const Surface& s : surfaces)
    {
        const float d = ADist(s.area, x, z);
        if (d >= R) continue;
        const float w = std::max(1.0f - SmoothStep01(d / R), 1e-5f);
        acc += w * SurfaceH(s, x, z);
        ws += w;
    }
    if (ws <= 0.0f) return false;
    y = acc / ws;
    return true;
}

// ---- settled water bowls (street.h) ---------------------------------------------------------------------------
float PuddleShape::S(float theta) const
{
    float s = 1.0f;
    for (int k = 0; k < kHarmonics; ++k) s += amp[k] * std::cos(static_cast<float>(k + 2) * theta + phase[k]);
    return s;
}

float PuddleShape::MaxS() const
{
    float m = 1.0f;
    for (int k = 0; k < kHarmonics; ++k) m += amp[k];
    return m;   // a bound (the harmonics rarely peak together)
}

PuddleShape PuddleShapeFor(V3 centre)
{
    // splitmix64 from the centre's bits: stable while the dip stays put, independent of ids and list order.
    uint32_t bx, bz;
    std::memcpy(&bx, &centre.x, 4);
    std::memcpy(&bz, &centre.z, 4);
    uint64_t s = (static_cast<uint64_t>(bx) << 32) ^ bz;
    auto next = [&s]() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<float>((z ^ (z >> 31)) >> 40) / 16777216.0f;   // [0, 1)
    };
    PuddleShape o;
    const float lo[PuddleShape::kHarmonics] = {0.05f, 0.03f, 0.015f}, hi[PuddleShape::kHarmonics] = {0.10f, 0.06f, 0.035f};
    for (int k = 0; k < PuddleShape::kHarmonics; ++k)
    {
        o.amp[k] = lo[k] + (hi[k] - lo[k]) * next();
        o.phase[k] = 6.28318531f * next();
    }
    return o;
}

float PolarChordError(const std::function<float(float)>& R, int n)
{
    constexpr float kTau = 6.28318531f;
    float worst = 0;
    for (int i = 0; i < n; ++i)
    {
        const float t0 = kTau * static_cast<float>(i) / static_cast<float>(n);
        const float t1 = kTau * static_cast<float>(i + 1) / static_cast<float>(n);
        const float r0 = R(t0), r1 = R(t1);
        const float ax = r0 * std::cos(t0), az = r0 * std::sin(t0);
        const float ex = r1 * std::cos(t1) - ax, ez = r1 * std::sin(t1) - az, len = std::hypot(ex, ez);
        for (int j = 1; j < 8; ++j)
        {   // the curve between two rim vertices, against the chord's line
            const float t = t0 + (t1 - t0) * static_cast<float>(j) / 8.0f, r = R(t);
            const float px = r * std::cos(t) - ax, pz = r * std::sin(t) - az;
            worst = std::max(worst, std::fabs(px * ez - pz * ex) / std::max(len, 1e-9f));
        }
    }
    return worst;
}

int PolarSegments(const std::function<float(float)>& R, float maxError)
{
    // Start from the circle of the largest radius (sagitta r (1 - cos(pi / n)) <= e), then add vertices until the
    // lobes, which bend tighter than that circle, are within the bound too.
    float rMax = 0;
    for (int i = 0; i < 256; ++i) rMax = std::max(rMax, R(6.28318531f * static_cast<float>(i) / 256.0f));
    const float c = std::clamp(1.0f - maxError / std::max(rMax, 1e-6f), -1.0f, 1.0f);
    int n = std::max(8, static_cast<int>(std::ceil(3.14159265f / std::max(std::acos(c), 1e-4f))));
    n = (n + 3) / 4 * 4;
    while (n < 4096 && PolarChordError(R, n) > maxError) n += 4;
    return n;
}

float StreetPlan::Dip::Q(float x, float z) const
{
    const float dx = x - c.x, dz = z - c.z, rho2 = dx * dx + dz * dz;
    if (!water) return rho2 / (r * r);
    if (rho2 >= r * r * shape.MaxS() * shape.MaxS()) return rho2 / (r * r);   // outside every lobe: skip the cosines
    const float re = r * shape.S(std::atan2(dz, dx));
    return rho2 / (re * re);
}

float StreetPlan::Dip::RimR(float theta) const
{
    if (rim.empty()) return 0;
    const int n = static_cast<int>(rim.size());
    float u = theta / 6.28318531f;
    u = (u - std::floor(u)) * static_cast<float>(n);
    const int i = static_cast<int>(u) % n;
    const float t = u - std::floor(u);
    const float p0 = rim[static_cast<size_t>((i + n - 1) % n)], p1 = rim[static_cast<size_t>(i)];
    const float p2 = rim[static_cast<size_t>((i + 1) % n)], p3 = rim[static_cast<size_t>((i + 2) % n)];
    return p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
}

// Depression below the design surface. An inlet dip is the plain settled bowl depth (1 - q)^2. A water dip settles
// level ("birdbath"): toward its centre the bowl also loses the road's fall (design - designC), so its floor holds
// water on a cross-falling drive instead of draining down it, and its radius follows the dip's lobes.
float StreetPlan::DipDrop(float x, float z, float design) const
{
    float h = 0;
    for (const Dip& d : dips)
    {
        const float q = d.Q(x, z);
        if (q >= 1.0f) continue;
        const float w = (1.0f - q) * (1.0f - q);
        h += d.depth * w;
        if (d.water) h += (design - d.designC) * w;
    }
    return h;
}

float StreetPlan::DipDepth(float x, float z) const
{
    float y = 0;
    if (!DesignY(x, z, 1.5f, y)) DesignY(x, z, 6.0f, y);
    return DipDrop(x, z, y);
}

float StreetPlan::DriveY(float x, float z) const
{
    float y = 0;
    if (!DesignY(x, z, 1.5f, y)) DesignY(x, z, 6.0f, y);
    return y - DipDrop(x, z, y);
}

float StreetPlan::WaterShore(const Dip& d, float theta, float rise) const
{
    const float cx = std::cos(theta), cz = std::sin(theta), target = d.level + rise;
    const float rMax = d.r * d.shape.MaxS();
    float lo = 0, hi = -1;
    for (float rho = 0.005f; rho <= rMax; rho += 0.005f)
    {
        if (DriveY(d.c.x + cx * rho, d.c.z + cz * rho) >= target)
        {
            hi = rho;
            break;
        }
        lo = rho;
    }
    if (hi < 0) return rMax;   // never rises above the water on this ray (FinishStreetPlan keeps the level below)
    for (int it = 0; it < 18; ++it)
    {
        const float m = 0.5f * (lo + hi);
        (DriveY(d.c.x + cx * m, d.c.z + cz * m) >= target ? hi : lo) = m;
    }
    return hi;
}

bool StreetPlan::NeedsFineGround(const Area& cell) const
{
    for (const Dip& d : dips)
    {
        if (!d.water) continue;
        const float R = d.r * d.shape.MaxS();
        const float nx = std::clamp(d.c.x, cell.x0, cell.x1), nz = std::clamp(d.c.z, cell.z0, cell.z1);
        if (std::hypot(nx - d.c.x, nz - d.c.z) < R) return true;
    }
    return false;
}

float StreetPlan::FineGroundBlend(float x, float z) const
{
    float b = 1.0f;
    for (const Dip& d : dips)
    {
        if (!d.water) continue;
        const float q = d.Q(x, z);
        const float t = std::clamp((q - kPuddleSmoothQIn) / (kPuddleSmoothQOut - kPuddleSmoothQIn), 0.0f, 1.0f);
        b = std::min(b, t * t * (3.0f - 2.0f * t));
    }
    return b;
}

// Distance outside a snow store's footprint (negative inside): a bank is its a-b segment widened by half its width
// (rounded ends, as the mound's tapered ends are), a corner pile a disc of half its width around a.
static float SnowStoreDist(const StreetPlan::Pile& p, float x, float z)
{
    const float R = 0.5f * p.width;
    if (p.corner) return std::hypot(x - p.a.x, z - p.a.z) - R;
    const V3 ab = p.b - p.a;
    const float l2 = std::max(Dot(ab, ab), 1e-8f);
    const float t = Clamp(((x - p.a.x) * ab.x + (z - p.a.z) * ab.z) / l2, 0.0f, 1.0f);
    return std::hypot(x - (p.a.x + ab.x * t), z - (p.a.z + ab.z * t)) - R;
}

float StreetPlan::SnowSkirt(float x, float z) const
{
    float d = 1e9f;
    for (const Pile& p : snow) d = std::min(d, SnowStoreDist(p, x, z));
    // A linear ramp (1 at the footprint, 0 at the reach, past 1 under the store): beside a straight bank the distance
    // is linear in x and z, so a coarse ground triangle interpolates it exactly and the shader shapes it per pixel.
    return Clamp(1.0f - d / kSnowSkirtReach, 0.0f, 3.0f);
}

bool StreetPlan::NeedsSnowGround(const Area& cell) const
{
    // The cell's nearest point to each store's centre line; a margin of one fine cell keeps the mask's support inside.
    for (const Pile& p : snow)
    {
        const V3 a = p.a, b = p.corner ? p.a : p.b;
        const float reach = 0.5f * p.width + kSnowSkirtReach + kSnowFineCell;
        // A cell well under the store (every corner 0.3 m inside its footprint) has mask 1 throughout and is hidden:
        // it stays coarse.
        if (SnowStoreDist(p, cell.x0, cell.z0) < -0.3f && SnowStoreDist(p, cell.x1, cell.z0) < -0.3f &&
            SnowStoreDist(p, cell.x0, cell.z1) < -0.3f && SnowStoreDist(p, cell.x1, cell.z1) < -0.3f)
            return false;
        if (cell.x1 < std::min(a.x, b.x) - reach || cell.x0 > std::max(a.x, b.x) + reach ||
            cell.z1 < std::min(a.z, b.z) - reach || cell.z0 > std::max(a.z, b.z) + reach)
            continue;
        // Segment-rectangle distance by sampling the segment (stores are short; 5 cm steps).
        const float len = Length(b - a);
        const int n = std::max(1, static_cast<int>(len / 0.05f));
        for (int k = 0; k <= n; ++k)
        {
            const V3 q = a + (b - a) * (static_cast<float>(k) / static_cast<float>(n));
            const float nx = Clamp(q.x, cell.x0, cell.x1), nz = Clamp(q.z, cell.z0, cell.z1);
            if (std::hypot(nx - q.x, nz - q.z) < reach) return true;
        }
    }
    return false;
}

float StreetPlan::Drop(float x, float z) const
{
    float d = 0;
    for (const StreetPlan::DropCurb& k : drops)
    {
        const V3 ab = k.b - k.a;
        const float l2 = std::max(Dot(ab, ab), 1e-8f);
        const float t = Clamp(((x - k.a.x) * ab.x + (z - k.a.z) * ab.z) / l2, 0.0f, 1.0f);
        const V3 q = k.a + ab * t;
        const float dist = std::sqrt((x - q.x) * (x - q.x) + (z - q.z) * (z - q.z));
        const float w = 1.0f - std::max(0.0f, dist - k.core) / std::max(k.ramp, 0.05f);
        if (w <= 0.0f) continue;
        // Exactly down to the gutter in front of the nearest core point (+ droppedExposure).
        float top = 0;
        DesignY(x, z, 6.0f, top);
        const float gutter = DriveY(q.x + k.n.x * 0.15f, q.z + k.n.z * 0.15f);
        d = std::max(d, w * std::max(0.0f, top + curbExposure - (gutter + droppedExposure)));
    }
    return d;
}

float StreetPlan::SidewalkY(float x, float z) const
{
    float y = 0;
    DesignY(x, z, 6.0f, y);
    return y + sidewalkRise - Drop(x, z);
}

float StreetPlan::SlabTop(const Slab& s, float z) const
{
    const float t = Clamp((z - s.zA) / (s.zB - s.zA), 0.0f, 1.0f);
    return LerpF(s.yA, s.yB, t);
}

float StreetPlan::CurbTopY(float x, float z, int type) const
{
    if (type == 1) return SidewalkY(x, z) + gardenCurbProud;
    float y = 0;
    DesignY(x, z, 6.0f, y);
    return y + curbExposure - Drop(x, z);
}

// ============================================================================================ plan
std::shared_ptr<StreetPlan> PlanStreet(const Config& cfg, const std::vector<BlockInfo>& blocks, const Area& ground)
{
    auto plan = std::make_shared<StreetPlan>();
    StreetPlan& P = *plan;
    const char* S = "street";
    if (cfg.Int(S, "enabled", 1) == 0 || blocks.empty()) return plan;
    const BlockInfo& main = blocks[0];
    if (std::fabs(main.xf.c - 1.0f) > 1e-4f)
    {
        std::printf("[street] warning: the street plan needs [block.main] facing_degrees = 0; street disabled\n");
        return plan;
    }
    P.enabled = true;
    const V3 O = main.xf.t;                  // block origin (courtyard facade centre, ground)
    const float hl = 0.5f * main.length;
    auto W = [&](float lx, float out) { return V3{O.x + lx, 0, O.z - out}; };   // block-local x / out -> world
    auto Wz = [&](float out) { return O.z - out; };

    // ---- cross-section parameters ([street], defaults from the references)
    P.curbExposure = cfg.Num(S, "curb_exposure", 0.15f);
    P.droppedExposure = cfg.Num(S, "dropped_exposure", 0.015f);
    P.sidewalkRise = cfg.Num(S, "sidewalk_rise", 0.15f);
    const float curbW = 0.15f;                                   // BR 100.30.15 thickness
    const float nearOut = cfg.Num(S, "drive_near", 5.0f);        // facade -> near curb face (fire access 5-8 m)
    const float driveW = cfg.Num(S, "drive_width", 5.5f);        // two-lane drive at facades with entrances
    const float farOut = nearOut + driveW;
    const float walkW = cfg.Num(S, "sidewalk_width", 1.5f);
    const float swOut0 = nearOut - curbW, swOut1 = swOut0 - walkW; // frontage sidewalk (out), 4.85 .. 3.35
    const float cf = cfg.Num(S, "drive_cross_fall", 0.015f);
    const float driveHigh = cfg.Num(S, "drive_datum", 0.03f);
    const float mouthR = cfg.Num(S, "mouth_radius", 6.0f);
    P.streetX = O.x + cfg.Num(S, "street_offset", 58.0f);       // centreline, from the block origin
    const float cw = cfg.Num(S, "carriageway", 7.0f);
    const float stripW = cfg.Num(S, "lawn_strip", 2.0f);       // west curb face -> sidewalk (lamps, snow)
    const float stW = cfg.Num(S, "street_sidewalk", 2.25f);
    const float xWC = P.streetX - 0.5f * cw, xEC = P.streetX + 0.5f * cw;  // curb faces
    const float swW1 = xWC - stripW, swW0 = swW1 - stW;                    // west sidewalk x range (50.25 .. 52.5)
    const float swE0 = xEC + curbW, swE1 = swE0 + stW;                      // east sidewalk
    const float zMin = ground.z0 + 0.5f, zMax = ground.z1 - 0.5f;
    const float2 taSize = cfg.Vec2(S, "turning_area", {18.0f, 16.0f}); // >= 15 x 15 m for refuse trucks
    const float driveWestX = O.x - hl - cfg.Num(S, "drive_west_overrun", 20.0f);  // east edge of the turning area
    const float taX1 = driveWestX, taX0 = taX1 - taSize.x;
    const float taZc = Wz(0.5f * (nearOut + farOut));
    const float taZ0 = taZc - 0.5f * taSize.y, taZ1 = taZc + 0.5f * taSize.y;

    // ---- carriageway surfaces
    std::vector<float> driveLows = cfg.List(S, "drive_lows");
    if (driveLows.empty()) driveLows = {-65, -38, -12, 12, 39};
    for (float& v : driveLows) v += O.x;
    std::sort(driveLows.begin(), driveLows.end());
    const float driveSag = cfg.Num(S, "drive_sag", 0.06f);       // 5 permille gutter grade over ~13 m
    {
        StreetPlan::Surface d;
        d.name = "courtyard_drive";
        d.area = Rect(taX1, Wz(farOut), xWC, Wz(nearOut));
        d.axis = 0;
        d.highLat = Wz(nearOut);
        d.base = driveHigh;
        d.crossFall = cf;
        d.latLo = d.area.z0 - 1.0f;
        d.latHi = d.area.z1 + 1.0f;
        d.lows = driveLows;
        d.sag = driveSag;
        P.surfaces.push_back(d);
        // Turning area: same cross-fall, continuing south (its south gutter is the lowest line).
        StreetPlan::Surface t = d;
        t.name = "turning_area";
        t.area = Rect(taX0, taZ0, taX1, taZ1);
        t.highLat = taZ1;
        t.base = driveHigh + cf * (taZ1 - Wz(nearOut));
        t.latLo = taZ0 - 1.0f;
        t.latHi = taZ1 + 1.0f;
        P.surfaces.push_back(t);
    }
    // Parking pockets (perpendicular bays) on the far side, rising 1 % away from the drive gutter.
    std::vector<float> pk = cfg.List(S, "pockets");
    // Pocket A is 8 m: three 2.5 m bays plus 0.5 m given to the end bay against the west curb, so a car turning
    // nose-in (swept band 2.7 m at R 5) clears the pocket curb (end stalls beside a curb or wall are widened).
    if (pk.size() < 2) pk = {15.0f, 23.0f, 28.0f, 35.5f};
    const float pocketD = cfg.Num(S, "pocket_depth", 5.0f), bayW = cfg.Num(S, "bay_width", 2.5f);
    const float gutterBase = driveHigh - cf * driveW;
    for (size_t i = 0; i + 1 < pk.size(); i += 2)
    {
        StreetPlan::Surface p;
        p.name = "parking_pocket_" + std::string(1, static_cast<char>('A' + i / 2));
        p.area = Rect(O.x + pk[i], Wz(farOut + pocketD), O.x + pk[i + 1], Wz(farOut));
        p.axis = 0;
        p.highLat = Wz(farOut);
        p.base = gutterBase;
        p.crossFall = -0.01f;
        p.latLo = p.area.z0 - 1.0f;
        p.latHi = p.area.z1 + 1.0f;
        p.lows = driveLows;
        p.sag = driveSag;
        P.surfaces.push_back(p);
        const int nb = std::max(1, static_cast<int>(std::floor((pk[i + 1] - pk[i]) / bayW + 1e-3f)));
        const float extra = std::max(0.0f, (pk[i + 1] - pk[i]) - bayW * static_cast<float>(nb));   // to the west end bay
        for (int k = 0; k < nb; ++k)
        {
            StreetPlan::Bay b;
            b.name = p.name.substr(std::string("parking_pocket_").size()) + std::to_string(k);
            const float w = k == 0 ? bayW + extra : bayW;
            const float x0 = p.area.x0 + (k == 0 ? 0.0f : extra + bayW * static_cast<float>(k));
            b.c = {x0 + 0.5f * w, 0, 0.5f * (p.area.z0 + p.area.z1)};
            b.yawDeg = 90.0f;   // nose-in toward the back curb (Frame yaw: local +X = -Z)
            b.halfLen = 0.5f * pocketD;
            b.halfWid = 0.5f * w;
            P.bays.push_back(b);
        }
    }
    {
        // The public street: crowned, 2 % to both gutters.
        StreetPlan::Surface s;
        s.name = "public_street";
        s.area = Rect(xWC, zMin, xEC, zMax);
        s.axis = 1;
        s.highLat = P.streetX;
        s.base = cfg.Num(S, "street_crown", 0.05f);
        s.crossFall = cfg.Num(S, "street_cross_fall", 0.02f);
        s.latLo = xWC - 1.0f;
        s.latHi = xEC + 1.0f;
        const float z0 = cfg.Num(S, "street_low_z0", -80.0f), sp = cfg.Num(S, "street_low_spacing", 45.0f);
        for (float z = z0; z <= zMax + sp; z += sp) s.lows.push_back(z);
        for (float z = z0 - sp; z >= zMin - sp; z -= sp) s.lows.insert(s.lows.begin(), z);
        s.sag = cfg.Num(S, "street_sag", 0.1f);
        P.surfaces.push_back(s);
    }
    // Curb fillets at the drive mouth (lawn corners).
    const V3 fN{xWC - mouthR, 0, Wz(nearOut) + mouthR}, fS{xWC - mouthR, 0, Wz(farOut) - mouthR};
    P.fillets.push_back({fN, mouthR, Rect(fN.x, Wz(nearOut), xWC, fN.z)});
    P.fillets.push_back({fS, mouthR, Rect(fS.x, fS.z, xWC, Wz(farOut))});

    // ---- curbs (lawn on the left of the direction of travel)
    {
        StreetPlan::Curb c;
        c.name = "courtyard_loop";
        c.type = 0;
        auto& v = c.pts;
        v.push_back({xWC, 0, zMin});
        v.push_back({xWC, 0, fS.z});
        Append(v, Arc(fS, mouthR, 0.0f, 90.0f, 0.5f));                 // south fillet, ends at (fS.x, farZ)
        const float fz = Wz(farOut), bz = Wz(farOut + pocketD);
        for (size_t i = pk.size(); i >= 2; i -= 2)
        {
            const float x0 = O.x + pk[i - 2], x1 = O.x + pk[i - 1];
            v.push_back({x1, 0, fz});
            v.push_back({x1, 0, bz});
            v.push_back({x0, 0, bz});
            v.push_back({x0, 0, fz});
        }
        v.push_back({taX1, 0, fz});
        v.push_back({taX1, 0, taZ0});
        v.push_back({taX0, 0, taZ0});
        v.push_back({taX0, 0, taZ1});
        v.push_back({taX1, 0, taZ1});
        v.push_back({taX1, 0, Wz(nearOut)});
        v.push_back({fN.x, 0, Wz(nearOut)});
        Append(v, Arc(fN, mouthR, -90.0f, 0.0f, 0.5f));               // north fillet, ends at (xWC, fN.z)
        v.push_back({xWC, 0, zMax});
        P.curbs.push_back(c);
        StreetPlan::Curb e;
        e.name = "street_east";
        e.pts = {{xEC, 0, zMax}, {xEC, 0, zMin}};
        P.curbs.push_back(e);
    }
    const float frontX0 = O.x - hl - cfg.Num(S, "sidewalk_west_overrun", 6.0f);
    {
        // Garden curbs on the sidewalks' lawn edges (face line = sidewalk edge).
        auto garden = [&](const std::string& n, std::vector<V3> pts) {
            StreetPlan::Curb c;
            c.name = n;
            c.type = 1;
            c.pts = std::move(pts);
            P.curbs.push_back(c);
        };
        const float zArcW = fN.z - std::sqrt(std::max(0.0f, (mouthR - curbW) * (mouthR - curbW) - (swW0 - fN.x) * (swW0 - fN.x)));
        (void)zArcW;
        garden("frontage_lawn_edge", {{frontX0, 0, Wz(swOut0)}, {frontX0, 0, Wz(swOut1)}, {swW0, 0, Wz(swOut1)}, {swW0, 0, zMax}});
        const float zA = fN.z - std::sqrt(std::max(0.0f, (mouthR - curbW) * (mouthR - curbW) - (swW1 - fN.x) * (swW1 - fN.x)));
        garden("street_west_strip_edge_n", {{swW1, 0, zMax}, {swW1, 0, zA}});
        const float zB = fS.z + std::sqrt(std::max(0.0f, (mouthR - curbW) * (mouthR - curbW) - (swW0 - fS.x) * (swW0 - fS.x)));
        garden("street_west_lawn_edge_s", {{swW0, 0, zMin}, {swW0, 0, zB}});
        const float zC = fS.z + std::sqrt(std::max(0.0f, (mouthR - curbW) * (mouthR - curbW) - (swW1 - fS.x) * (swW1 - fS.x)));
        garden("street_west_strip_edge_s", {{swW1, 0, zC}, {swW1, 0, zMin}});
        garden("street_east_lawn_edge", {{swE1, 0, zMax}, {swE1, 0, zMin}});
        // Returns closing the raised front lawn (verge) at the block ends.
        garden("verge_return_w", {{O.x - hl, 0, Wz(swOut1)}, {O.x - hl, 0, Wz(0)}});
        garden("verge_return_e", {{O.x + hl, 0, Wz(0)}, {O.x + hl, 0, Wz(swOut1)}});
    }

    // ---- sidewalks
    {
        const float rIn = mouthR - curbW;   // the back of the fillet curb
        auto add = [&](const std::string& n, Area r, bool clip, V3 c, uint32_t walls) {
            StreetPlan::Sidewalk s;
            s.name = n;
            s.rect = r;
            s.clip = clip;
            s.clipC = c;
            s.clipR = rIn;
            s.walls = walls;
            P.sidewalks.push_back(s);
        };
        add("frontage", Rect(frontX0, Wz(swOut0), fN.x, Wz(swOut1)), false, {}, 1 | 4 | 8);
        add("frontage_corner", Rect(fN.x, Wz(swOut0), swW0, Wz(swOut1)), true, fN, 4 | 8);
        add("street_west_n_corner", Rect(swW0, Wz(swOut0) - 2.0f, swW1, fN.z), true, fN, 2);
        add("street_west_n", Rect(swW0, fN.z, swW1, zMax), false, {}, 1 | 2 | 8);
        add("street_west_s_corner", Rect(swW0, fS.z, swW1, Wz(farOut) + 0.5f), true, fS, 1 | 2);
        add("street_west_s", Rect(swW0, zMin, swW1, fS.z), false, {}, 1 | 2 | 4);
        add("street_east", Rect(swE0, zMin, swE1, zMax), false, {}, 15);
    }
    P.frontLawn = Rect(O.x - hl, Wz(swOut1), O.x + hl, Wz(0));

    // ---- dropped curbs on the accessible route: the west sidewalk crosses the drive mouth
    {
        auto arcZ = [&](V3 c, float x, float sgn) {
            return c.z + sgn * std::sqrt(std::max(0.0f, mouthR * mouthR - (x - c.x) * (x - c.x)));
        };
        // The fillet curb runs diagonally across the sidewalk here, so a core laid along the curb would tilt the
        // ramp sideways (layoutcheck measured 2.8 % cross slope). The core is laid square to the walking line
        // instead, through the curb face at the sidewalk centre, with a 0.6 m flat landing either side of it; the
        // ramps then fall straight along the route. ~0.155 m over 6 m = 2.6 %, plus the sidewalk's own grade
        // (< 1 %), stays under 5 % even with the 15 mm lip inside the same metre (SNiP 35-01-2001 3.3).
        const float ramp = cfg.Num(S, "crossing_ramp", 6.0f);
        const float core = cfg.Num(S, "crossing_landing", 0.6f);
        const float xm = 0.5f * (swW0 + swW1);
        const float zN = arcZ(fN, xm, -1), zS = arcZ(fS, xm, 1);
        P.drops.push_back({"mouth_north", {swW0, 0, zN}, {swW1, 0, zN}, ramp, 0, core});
        P.drops.push_back({"mouth_south", {swW0, 0, zS}, {swW1, 0, zS}, ramp, 0, core});
    }

    // ---- the refuse container pad behind the turning area's west curb (flush, dropped curb). The rear-loading
    // truck (53M on GAZ-53A) ends its three-point turn reversing toward it, so the containers are rolled ~1 m.
    {
        const float2 pad = cfg.Vec2(S, "bin_pad_size", {7.0f, 3.5f});            // along the curb, depth
        const float cz = taZc + cfg.Num(S, "bin_pad_shift", 0.8f);
        P.binPad.valid = true;
        P.binPad.halfW = 0.5f * pad.x;
        P.binPad.halfD = 0.5f * pad.y;
        P.binPad.c = {taX0 - curbW - P.binPad.halfD, 0, cz};
        P.binPad.yawDeg = 90.0f;    // open side (life Frame local +Z) faces +X, the turning area
        P.drops.push_back({"bin_pad_edge", {taX0, 0, cz - P.binPad.halfW}, {taX0, 0, cz + P.binPad.halfW}, 0.8f, 0});
    }
    // Drop depths: the curb at the core comes down to gutter + droppedExposure.
    for (StreetPlan::DropCurb& d : P.drops)
    {
        const V3 m = (d.a + d.b) * 0.5f;
        const V3 along = Normalize(d.b - d.a);
        // The carriageway side of the core: whichever normal points onto hard ground.
        V3 n{-along.z, 0, along.x};
        if (!P.IsHard(m.x + n.x * 0.3f, m.z + n.z * 0.3f)) n = -n;
        d.n = n;
        float top = 0;
        P.DesignY(m.x, m.z, 6.0f, top);
        const float gutter = P.DriveY(m.x + n.x * 0.15f, m.z + n.z * 0.15f);
        d.depth = std::max(0.0f, top + P.curbExposure - (gutter + P.droppedExposure));
    }
    // The pad is level, 5 mm above the dropped curb in front of it (bins roll straight out onto the asphalt).
    {
        StreetPlan::BinPad& bp = P.binPad;
        bp.c.y = P.DriveY(taX0 + 0.1f, bp.c.z) + P.droppedExposure + 0.005f;
        StreetPlan::Slab s;
        s.name = "bin_pad";
        s.rect = Rect(bp.c.x - bp.halfD, bp.c.z - bp.halfW, taX0 - curbW, bp.c.z + bp.halfW);
        s.zA = s.rect.z0;
        s.zB = s.rect.z1;
        s.yA = s.yB = bp.c.y;
        P.slabs.push_back(s);
    }

    // ---- the hero porch
    {
        std::vector<float> porchSecs = cfg.List("block.main", "street_porch");
        const int sec = porchSecs.empty() ? -1 : static_cast<int>(porchSecs[0]);
        if (sec >= 0 && sec < static_cast<int>(main.entranceX.size()))
        {
            StreetPlan::Porch& p = P.porch;
            p.valid = true;
            const float cu = main.entranceX[static_cast<size_t>(sec)];
            p.out = {0, 0, -1};
            p.along = {1, 0, 0};
            p.door = {O.x + cu, cfg.Num(S, "porch_sill", 0.45f), O.z + 0.05f};
            p.sill = p.door.y;
            p.towerFront = 0.3f;
            p.landingDepth = cfg.Num(S, "porch_landing", 1.5f);
            p.width = cfg.Num(S, "porch_width", 2.6f);
            p.tread = cfg.Num(S, "porch_tread", 0.35f);
            p.sidewalkOut = swOut1;
            const float edgeY = P.SidewalkY(p.door.x, Wz(swOut1) - 0.05f);
            p.pathTop = edgeY + 0.01f;   // the porch path falls 1 cm to the sidewalk
            const float rise = p.sill - p.pathTop;
            p.risers = std::max(1, static_cast<int>(std::ceil(rise / cfg.Num(S, "porch_max_riser", 0.15f) - 1e-3f)));
            p.riser = rise / static_cast<float>(p.risers);
            p.footOut = p.towerFront + p.landingDepth + p.tread * static_cast<float>(p.risers - 1);
            p.canopyOut = p.towerFront + p.landingDepth + cfg.Num(S, "canopy_overhang", 0.25f);
            StreetPlan::Slab s;
            s.name = "porch_path";
            s.rect = Rect(p.door.x - 0.9f, Wz(p.sidewalkOut), p.door.x + 0.9f, Wz(p.footOut));
            s.zA = Wz(p.sidewalkOut);
            s.yA = edgeY;
            s.zB = Wz(p.footOut);
            s.yB = p.pathTop;
            P.slabs.push_back(s);
        }
        // The other entrances: block_gen's steps end 2.0 m out with a 0.15 m riser; a cast path runs from there
        // to the sidewalk.
        const float stepsOut = cfg.Num(S, "entrance_steps_out", 2.0f), stepTop = cfg.Num(S, "entrance_step_top", 0.15f);
        for (size_t k = 0; k < main.entranceX.size(); ++k)
        {
            if (static_cast<int>(k) == sec) continue;
            const float ex = O.x + main.entranceX[k];
            StreetPlan::Slab s;
            s.name = "entrance_path_" + std::to_string(k);
            s.rect = Rect(ex - 0.8f, Wz(swOut1), ex + 0.8f, Wz(stepsOut));
            s.zA = Wz(swOut1);
            s.yA = P.SidewalkY(ex, Wz(swOut1) - 0.05f);
            s.zB = Wz(stepsOut);
            s.yB = stepTop;   // meets the lowest step flush (about 2 % up to the sidewalk)
            P.slabs.push_back(s);
        }
    }

    // ---- public street lamps (concrete poles in the west lawn strip, arm over the carriageway)
    {
        const float sp = cfg.Num(S, "lamp_spacing", 35.0f), z0 = cfg.Num(S, "lamp_z0", -75.0f);
        const float lx = xWC - curbW - 0.5f * (stripW - curbW);
        const float2 litZ = cfg.Vec2(S, "lamp_lit_z", {-80.0f, 70.0f});
        const int dead = cfg.Int(S, "lamp_dead_index", 3);
        int idx = 0;
        for (float z = z0; z < zMax - 2.0f; z += sp)
        {
            float zz = z;
            for (int t = 0; t < 30 && P.HardDist(lx, zz) < 0.6f; ++t) zz += 1.0f;  // step out of the mouth
            StreetPlan::Lamp l;
            l.base = {lx, 0, zz};
            l.armDir = {1, 0, 0};
            l.lit = zz >= litZ.x && zz <= litZ.y && idx != dead;
            P.lamps.push_back(l);
            ++idx;
        }
    }

    // ---- storm inlets at the gutter low points
    {
        const float fz = Wz(farOut);
        for (float x : driveLows)
        {
            bool inPocket = false;
            for (size_t i = 0; i + 1 < pk.size(); i += 2) inPocket |= x > O.x + pk[i] - 1.0f && x < O.x + pk[i + 1] + 1.0f;
            if (x > taX0 && x < taX1)
                P.inlets.push_back({{Clamp(x, taX0 + 1.0f, taX1 - 1.0f), 0, taZ0 + 0.38f}, {1, 0, 0}});
            else if (!inPocket && x > taX1 + 1.0f && x < fS.x - 1.0f)
                P.inlets.push_back({{x, 0, fz + 0.38f}, {1, 0, 0}});
        }
        for (float z : P.surfaces[P.surfaces.size() - 1].lows)
        {
            if (z < zMin + 2.0f || z > zMax - 2.0f) continue;
            if (z > fS.z - 1.0f && z < fN.z + 1.0f) continue;   // not in the mouth
            P.inlets.push_back({{xWC + 0.38f, 0, z}, {0, 0, 1}});
            P.inlets.push_back({{xEC - 0.38f, 0, z}, {0, 0, 1}});
        }
        // Each grate sits in a small dish so water runs into it.
        for (const StreetPlan::Inlet& in : P.inlets) P.dips.push_back({in.c, 0.8f, 0.025f, false});
    }

    // ---- areas the trees, props and courtyard life must keep off (and the ground grid follows)
    for (const StreetPlan::Surface& s : P.surfaces) P.hardAreas.push_back(s.area);
    for (const StreetPlan::Fillet& f : P.fillets) P.hardAreas.push_back(f.box);
    for (const StreetPlan::Sidewalk& s : P.sidewalks) P.hardAreas.push_back(s.rect);
    P.hardAreas.push_back(Rect(swW1, zMin, xWC, zMax));                   // west lawn strip (lamps, snow)
    for (const StreetPlan::Slab& s : P.slabs) P.hardAreas.push_back(s.rect);
    if (P.porch.valid)
    {
        const float hw = cfg.Num(S, "porch_area_half_width", 3.9f);
        P.hardAreas.push_back(Rect(P.porch.door.x - hw, Wz(0), P.porch.door.x + hw, Wz(swOut1)));
    }
    {
        // An informal space on the lawn east of the pockets where one car is always left (rutted earth).
        const float3 lb = cfg.Vec3(S, "lawn_bay", {40.0f, 0.0f, 13.2f});   // x, yaw offset, out
        StreetPlan::Bay b;
        b.name = "lawn0";
        b.c = {O.x + lb.x, 0, Wz(lb.z)};
        b.yawDeg = 90.0f + lb.y + 7.0f;
        b.halfLen = 2.4f;
        b.halfWid = 1.2f;
        b.lawn = true;
        P.bays.push_back(b);
        P.hardAreas.push_back(Rect(b.c.x - 1.6f, b.c.z - 2.7f, b.c.x + 1.6f, b.c.z + 2.7f));
    }
    std::printf("[street] plan: street x %.1f, drive %.1f..%.1f m out, turning area %.0f x %.0f, %zu bays, %zu inlets, %zu lamps\n",
                P.streetX, nearOut, farOut, taSize.x, taSize.y, P.bays.size(), P.inlets.size(), P.lamps.size());
    return plan;
}

// ============================================================================================ finish
void FinishStreetPlan(const Config& cfg, const std::vector<BlockInfo>& blocks, const ScenerySite& site, StreetPlan& P)
{
    if (!P.enabled) return;
    const char* S = "street";
    const BlockInfo& main = blocks[0];
    const V3 O = main.xf.t;
    auto Wz = [&](float out) { return O.z - out; };
    Rng rng(static_cast<uint64_t>(cfg.Int(S, "seed", 1986)));
    const StreetPlan::Surface& drive = P.surfaces[0];
    const StreetPlan::Surface& ta = P.surfaces[1];
    const StreetPlan::Surface& street = P.surfaces.back();
    const float nearZ = drive.area.z1, farZ = drive.area.z0;
    const StreetPlan::Fillet& fN = P.fillets[0];
    const StreetPlan::Fillet& fS = P.fillets[1];

    // keep_clear camera corridors: no snow stores inside them.
    std::vector<Area> corridors;
    std::vector<float> kc = cfg.List("scenery", "keep_clear");
    for (size_t i = 0; i + 3 < kc.size(); i += 4) corridors.push_back(Rect(kc[i], kc[i + 1], kc[i + 2], kc[i + 3]));

    // ---- snow stores: ploughed banks along a line, split where something must pass through.
    struct Gap { float a0, a1; };
    auto bank = [&](const std::string& name, V3 a, V3 b, float width, float hMin, float hMax, std::vector<Gap> gaps) {
        const V3 dir = Normalize(b - a);
        const float len = Length(b - a);
        const V3 side{-dir.z, 0, dir.x};
        // Walkways crossing the bank line.
        for (const ScenerySite::Walkway& w : site.walkways)
            for (size_t i = 1; i < w.pts.size(); ++i)
            {
                const V3 p = w.pts[i - 1], q = w.pts[i];
                // Intersection of segment p-q with the bank centre line (2D).
                const V3 r = q - p;
                const float den = r.x * dir.z - r.z * dir.x;
                if (std::fabs(den) < 1e-6f) continue;
                const V3 ap = p - a;
                const float t = (ap.x * dir.z - ap.z * dir.x) / -den;   // along p-q
                const float s = (ap.x * r.z - ap.z * r.x) / -den;       // along the bank
                if (t < -0.05f || t > 1.05f) continue;
                const float h = 0.5f * w.width + 0.5f * width + 0.5f;
                gaps.push_back({s - h, s + h});
            }
        // Corridors and inlets.
        for (float s = 0; s <= len; s += 0.25f)
        {
            const V3 c = a + dir * s;
            bool bad = false;
            for (const Area& k : corridors)
                bad |= InA(k, c.x, c.z, 0.5f * width + 0.3f);
            for (const StreetPlan::Inlet& in : P.inlets) bad |= SegDist(in.c, in.c, c.x, c.z) < 1.4f + 0.5f * width;
            if (bad) gaps.push_back({s - 0.3f, s + 0.3f});
        }
        std::sort(gaps.begin(), gaps.end(), [](const Gap& g, const Gap& h) { return g.a0 < h.a0; });
        float s0 = 0;
        int piece = 0;
        auto emit = [&](float u0, float u1) {
            if (u1 - u0 < 2.5f) return;
            const bool cut0 = u0 > 0.01f, cut1 = u1 < len - 0.01f;   // ends at a gap were dug through
            StreetPlan::Pile p;
            p.name = name + "_" + std::to_string(piece++);
            p.a = a + dir * u0;
            p.b = a + dir * u1;
            p.width = width;
            p.height = rng.Range(hMin, hMax);
            p.shovel0 = cut0;
            p.shovel1 = cut1;
            P.snow.push_back(p);
        };
        for (const Gap& g : gaps)
        {
            if (g.a1 <= s0) continue;
            emit(s0, std::min(g.a0, len));
            s0 = std::max(s0, g.a1);
        }
        emit(s0, len);
        (void)side;
    };
    auto pocketGaps = [&](float off) {
        std::vector<Gap> g;
        for (size_t i = 2; i < P.surfaces.size(); ++i)
            if (P.surfaces[i].name.rfind("parking_pocket_", 0) == 0)
                g.push_back({P.surfaces[i].area.x0 - off - 0.4f, P.surfaces[i].area.x1 - off + 0.4f});
        for (const StreetPlan::Bay& b : P.bays)
            if (b.lawn) g.push_back({b.c.x - off - 2.0f, b.c.x - off + 2.0f});
        return g;
    };
    // 1. Behind the far curb of the drive (the plough pushes snow off the carriageway).
    {
        const float zc = farZ - 0.15f - 0.85f;
        const float x0 = drive.area.x0 + 1.0f, x1 = fS.c.x - 0.5f;
        bank("bank_drive_far", {x0, 0, zc}, {x1, 0, zc}, 1.5f, 0.45f, 0.75f, pocketGaps(x0));
    }
    // 2. The west lawn strip of the street (gaps at lamps), and the east lawn behind the sidewalk.
    {
        const float sx = 0.5f * (P.sidewalks[3].rect.x1 + street.area.x0 - 0.15f);
        std::vector<Gap> g;
        for (const StreetPlan::Lamp& l : P.lamps) g.push_back({l.base.z - street.area.z0 - 4.0f - 1.2f, l.base.z - street.area.z0 - 4.0f + 1.2f});
        for (float z = street.area.z0 + 30.0f; z < street.area.z1; z += 28.0f)
            g.push_back({z - street.area.z0 - 4.0f - 0.8f, z - street.area.z0 - 4.0f + 0.8f});   // people climb through
        const float zs0 = street.area.z0 + 4.0f;
        bank("bank_street_strip_s", {sx, 0, zs0}, {sx, 0, fS.c.z - 1.0f}, 1.35f, 0.5f, 0.85f, g);
        std::vector<Gap> g2;
        for (const StreetPlan::Lamp& l : P.lamps) g2.push_back({l.base.z - fN.c.z - 1.0f - 1.2f, l.base.z - fN.c.z - 1.0f + 1.2f});
        for (float z = fN.c.z + 26.0f; z < street.area.z1; z += 28.0f) g2.push_back({z - fN.c.z - 1.0f - 0.8f, z - fN.c.z - 1.0f + 0.8f});
        bank("bank_street_strip_n", {sx, 0, fN.c.z + 1.0f}, {sx, 0, street.area.z1 - 4.0f}, 1.35f, 0.5f, 0.85f, g2);
        const float ex = P.sidewalks.back().rect.x1 + 0.08f + 0.75f;
        bank("bank_street_east", {ex, 0, street.area.z1 - 4.0f}, {ex, 0, street.area.z0 + 4.0f}, 1.2f, 0.3f, 0.5f, {});
    }
    // 3. Shovelled off the frontage sidewalk onto the front lawn: low, broken at every entrance path.
    {
        const float zc = P.frontLawn.z0 + 0.55f;
        const float x0 = P.frontLawn.x0 + 0.6f, x1 = P.frontLawn.x1 - 0.6f;
        std::vector<Gap> g;
        for (float ex : main.entranceX) g.push_back({O.x + ex - x0 - 1.6f, O.x + ex - x0 + 1.6f});
        if (P.porch.valid) g.push_back({P.porch.door.x - x0 - 4.2f, P.porch.door.x - x0 + 4.2f});
        bank("bank_front_lawn", {x0, 0, zc}, {x1, 0, zc}, 0.8f, 0.22f, 0.32f, g);
    }
    // 4. Corner piles where the plough turns: the mouth corners and the turning area's free corners.
    auto pile = [&](const std::string& n, V3 c, float r, float h) {
        StreetPlan::Pile p;
        p.name = n;
        p.a = p.b = c;
        p.width = 2.0f * r;
        p.height = h;
        p.corner = true;
        P.snow.push_back(p);
    };
    {
        const float3 nw = cfg.Vec3(S, "pile_ta_nw", {1.7f, 1.25f, 1.6f});   // inset x, height, inset z
        pile("pile_turning_nw", {ta.area.x0 + nw.x, 0, ta.area.z1 - nw.z}, 1.5f, nw.y);
        pile("pile_turning_sw", {ta.area.x0 + 1.6f, 0, ta.area.z0 + 1.5f}, 1.4f, 1.05f);
        // Mouth corners (lawn side of the fillets, clear of the sidewalk): what the blade pushed off the drive as it turned,
        // a wide low ridge along the drive, not a heap (a dome of 1.6 m read as a boulder).
        auto ridge = [&](const std::string& n, V3 end, float len, float width, float h) {
            StreetPlan::Pile p;
            p.name = n;
            p.a = end - V3{len, 0, 0};
            p.b = end;
            p.width = width;
            p.height = h;
            p.low = true;
            P.snow.push_back(p);
        };
        ridge("pile_mouth_s", {fS.c.x + 0.85f, 0, fS.c.z + 3.6f}, 4.2f, 2.0f, 0.42f);
        ridge("pile_mouth_n", {fN.c.x + 0.85f, 0, fN.c.z - 2.4f}, 4.0f, 1.9f, 0.36f);
    }

    // ---- puddles in settled asphalt and asphalt repairs (block-local x, out)
    {
        std::vector<float> pd = cfg.List(S, "puddles");   // x, out, radius per puddle (block frame)
        if (pd.size() < 3) pd = {10.8f, 6.6f, 1.5f, 44.0f, 9.7f, 1.5f, 21.0f, 9.4f, 1.2f, -63.0f, 9.0f, 2.3f};
        // Ids follow the [street] puddles list order (puddle_1, puddle_2, ...), so they change only with the config.
        const size_t firstPuddle = P.dips.size();
        for (size_t i = 0; i + 2 < pd.size(); i += 3)
            P.dips.push_back({{O.x + pd[i], 0, Wz(pd[i + 1])}, pd[i + 2], 0.03f + 0.01f * rng.Uniform(), true,
                              "puddle_" + std::to_string(i / 3 + 1)});
        // One along the street's west gutter between two lows (the gutter has settled there).
        P.dips.push_back({{street.area.x0 + 0.9f, 0, cfg.Num(S, "street_puddle_z", -57.0f)}, 1.6f, 0.035f, true,
                          "street_gutter"});
        // The listed puddle nearest the hero door is the one on the walk to entrance_2: the mirrored-puddle hero
        // candidate (docs/design/puddles-ppr.md). It keeps the readable id whatever its place in the list.
        if (P.porch.valid)
        {
            size_t best = P.dips.size();
            float bestD = 1e30f;
            for (size_t i = firstPuddle; i + 1 < P.dips.size(); ++i)
            {
                const float d = std::hypot(P.dips[i].c.x - P.porch.door.x, P.dips[i].c.z - P.porch.door.z);
                if (d < bestD) bestD = d, best = i;
            }
            if (best < P.dips.size()) P.dips[best].id = "entrance_2_approach";
        }
        // Water bowls: shape and levelling first (DriveY depends on them), then the water level, then the rim.
        for (StreetPlan::Dip& d : P.dips)
        {
            if (!d.water) continue;
            d.shape = PuddleShapeFor(d.c);
            if (!P.DesignY(d.c.x, d.c.z, 1.5f, d.designC)) P.DesignY(d.c.x, d.c.z, 6.0f, d.designC);
        }
        for (StreetPlan::Dip& d : P.dips)
        {
            if (!d.water) continue;
            // The level fills 55 % of the depth unless the bowl spills lower: the spill height is the lowest of the
            // highest ground met along each ray to the bowl's edge; the water stays 3 mm under it.
            float spill = 1e30f;
            for (int i = 0; i < 360; ++i)
            {
                const float a = 6.28318531f * static_cast<float>(i) / 360.0f, ca = std::cos(a), sa = std::sin(a);
                const float edge = d.r * d.shape.S(a);
                float top = -1e30f;
                for (float rho = 0.0f; rho <= edge; rho += 0.01f) top = std::max(top, P.DriveY(d.c.x + ca * rho, d.c.z + sa * rho));
                spill = std::min(spill, top);
            }
            const float bottom = P.DriveY(d.c.x, d.c.z);
            d.level = std::min(bottom + 0.55f * d.depth, spill - 0.003f);
            d.rim.resize(StreetPlan::Dip::kRimSamples);
            for (int i = 0; i < StreetPlan::Dip::kRimSamples; ++i)
                d.rim[static_cast<size_t>(i)] =
                    P.WaterShore(d, 6.28318531f * static_cast<float>(i) / static_cast<float>(StreetPlan::Dip::kRimSamples), kPuddleRimRise);
        }
        std::vector<float> pt = cfg.List(S, "patches");   // x, out, half x, half z, yaw (block frame)
        if (pt.size() < 5) pt = {0.5f, 8.4f, 1.1f, 0.7f, 4.0f, 26.0f, 7.2f, 1.5f, 0.55f, -2.0f, -20.0f, 9.0f, 0.8f, 0.5f, 9.0f,
                                 -66.0f, 4.5f, 1.3f, 1.0f, 3.0f};
        for (size_t i = 0; i + 4 < pt.size(); i += 5)
            P.patches.push_back({{O.x + pt[i], 0, Wz(pt[i + 1])}, pt[i + 2], pt[i + 3], pt[i + 4]});
        P.patches.push_back({{street.area.x0 + 3.2f, 0, -25.0f}, 2.0f, 1.3f, 1.5f});
        P.patches.push_back({{street.area.x1 - 2.1f, 0, 18.0f}, 0.6f, 0.6f, -4.0f});
    }

    // ---- a desire line trodden across the lawn by the block's east end (frontage -> street sidewalk north)
    {
        const float3 d0 = cfg.Vec3(S, "desire_from", {40.0f, 0.0f, 3.35f});   // block x, -, out
        const StreetPlan::Sidewalk& sn = P.sidewalks[3];
        const V3 a{O.x + d0.x, 0, Wz(d0.z) + 0.1f}, c{sn.rect.x0 - 0.1f, 0, cfg.Num(S, "desire_to_z", 8.0f)};
        const V3 m = Lerp(a, c, 0.5f) + V3{0.6f, 0, -0.5f};
        std::vector<V3> line;
        LineTo(line, a, 0.5f);
        LineTo(line, m, 0.5f);
        LineTo(line, c, 0.5f);
        P.desireLines.push_back(line);
    }

    // ============================================================ validation records
    P.boxes.clear();
    P.paths.clear();
    for (const StreetPlan::Bay& b : P.bays)
        P.boxes.push_back(Box("parking_bay_" + b.name, "parking_bay", {b.c.x, 0.8f, b.c.z}, {b.halfWid, 0.8f, b.halfLen}, b.yawDeg - 90.0f));
    if (P.binPad.valid)
        P.boxes.push_back(Box("bin_area", "bin_area", {P.binPad.c.x, P.binPad.c.y + 0.8f, P.binPad.c.z}, {P.binPad.halfD, 0.8f, P.binPad.halfW}));
    for (const StreetPlan::Pile& p : P.snow)
    {
        const V3 c = (p.a + p.b) * 0.5f;
        const float len = Length(p.b - p.a);
        const V3 d = len > 1e-3f ? (p.b - p.a) * (1.0f / len) : V3{1, 0, 0};
        const float yaw = std::atan2(-d.z, d.x) * 180.0f / kPi;   // LayoutBox yaw: local x along the bank
        P.boxes.push_back(Box("snow_store_" + p.name, "snow_store", {c.x, 0.5f * p.height, c.z},
                              {0.5f * len + 0.5f * p.width, 0.5f * p.height, 0.5f * p.width}, yaw));
    }
    const StreetPlan::Porch& pc = P.porch;
    if (pc.valid)
    {
        const float lo = pc.towerFront, l1 = pc.towerFront + pc.landingDepth;
        P.boxes.push_back(Box("porch_landing_clearance", "clearance", {pc.door.x, pc.sill + 1.05f, Wz(0.5f * (lo + l1))},
                              {0.75f, 1.0f, 0.5f * (l1 - lo) - 0.05f}));
        P.boxes.push_back(Box("porch_bench", "furniture", {pc.door.x - 2.75f, 0.47f, Wz(2.35f)}, {0.95f, 0.47f, 0.35f}));   // y set on the ground by BuildStreet
        P.boxes.push_back(Box("porch_litter_bin", "furniture", {pc.door.x + 1.75f, 0.295f, Wz(2.55f)}, {0.27f, 0.295f, 0.27f}));
    }

    auto path = [&](const std::string& name, const std::string& kind, std::vector<V3> pts, float width, float clear) {
        SceneGeometry::LayoutPath lp;
        lp.name = name;
        lp.kind = kind;
        for (const V3& p : pts) lp.points.push_back({p.x, p.y, p.z});
        lp.width = width;
        lp.clearHeight = clear;
        P.paths.push_back(lp);
    };
    auto onGround = [&](std::vector<V3> pts) {
        for (V3& p : pts) p.y = P.DriveY(p.x, p.z);
        return pts;
    };
    const float stLaneW = 0.5f * (street.area.x0 + street.highLat), stLaneE = 0.5f * (street.area.x1 + street.highLat);
    // ---- walking route: south on the street's west sidewalk -> across the drive mouth -> frontage -> porch -> door
    std::vector<V3> walk;
    {
        const StreetPlan::Sidewalk& ss = P.sidewalks[5];
        const float wx = 0.5f * (ss.rect.x0 + ss.rect.x1);
        const float zStart = cfg.Num(S, "route_start_z", -45.0f);
        const float frontZ = cfg.Num(S, "route_frontage_out", 3.95f);
        auto walkY = [&](float x, float z) {
            for (const StreetPlan::Sidewalk& s : P.sidewalks)
            {
                if (!InA(s.rect, x, z)) continue;
                if (s.clip && (x - s.clipC.x) * (x - s.clipC.x) + (z - s.clipC.z) * (z - s.clipC.z) > s.clipR * s.clipR) continue;
                return P.SidewalkY(x, z);
            }
            if (P.IsHard(x, z)) return P.DriveY(x, z);
            return P.CurbTopY(x, z, 0);   // on a (dropped) curb stone
        };
        std::vector<V3> xz;
        LineTo(xz, {wx, 0, zStart}, 0.5f);
        LineTo(xz, {wx, 0, Wz(frontZ)}, 0.25f);
        if (pc.valid)
        {
            LineTo(xz, {pc.door.x, 0, Wz(frontZ)}, 0.5f);
            LineTo(xz, {pc.door.x, 0, Wz(pc.sidewalkOut)}, 0.25f);
        }
        for (V3 p : xz)
        {
            p.y = walkY(p.x, p.z);
            walk.push_back(p);
        }
        std::vector<V3> acc = walk;
        if (pc.valid)
        {
            // Porch path (falls 1 cm to the sidewalk), the steps (riser pairs), the landing, the threshold.
            // The accessible (pram) route ends at the foot of the pram rails, one tread in front of the lowest
            // riser: from there the pram is pushed up the rails, which no level-route check can express.
            const float x = pc.door.x;
            const float railFoot = pc.footOut + pc.tread + 0.05f;
            auto pathY = [&](float o) {
                const float t = (pc.sidewalkOut - o) / (pc.sidewalkOut - pc.footOut);
                return LerpF(P.SidewalkY(x, Wz(pc.sidewalkOut) - 0.05f), pc.pathTop, t);
            };
            for (float o = pc.sidewalkOut - 0.25f; o > pc.footOut + 0.01f; o -= 0.25f)
            {
                const V3 q{x, pathY(o), Wz(o)};
                walk.push_back(q);
                if (o > railFoot + 0.01f) acc.push_back(q);
            }
            walk.push_back({x, pc.pathTop, Wz(pc.footOut)});
            acc.push_back({x, pathY(railFoot), Wz(railFoot)});
            float o = pc.footOut, y = pc.pathTop;
            for (int r = 0; r < pc.risers; ++r)
            {
                y += pc.riser;
                walk.push_back({x, y, Wz(o)});
                const float next = r + 1 < pc.risers ? o - pc.tread : pc.towerFront;
                walk.push_back({x, y, Wz(next)});
                o = next;
            }
            // Ends at the threshold in the recess, 8 cm in front of the facade plane: block_gen's plinth face
            // (an upward ledge at 1.2 m, z -0.01..0.04) crosses the recess there (geometry-track defect, see the
            // report), and the door leaf stands at +0.1.
            walk.push_back({x, pc.sill, Wz(cfg.Num(S, "route_door_out", 0.08f))});
        }
        path("walk_street_to_entrance_2", "walk", walk, 1.0f, 2.1f);
        path("accessible_street_to_porch_2", "accessible", acc, 1.2f, 2.1f); // ends at the foot of the pram rails
    }
    // ---- car: northbound on the street, left into the drive, along the inbound lane, nose-in to bay A0
    if (!P.bays.empty())
    {
        const StreetPlan::Bay& b = P.bays[0];
        const float laneZ = nearZ - 0.5f * (nearZ - farZ) * 0.5f;   // inbound (north) lane centre
        const float R1 = cfg.Num(S, "car_turn_radius", 5.5f), R2 = cfg.Num(S, "car_bay_radius", 5.0f);
        std::vector<V3> c;
        LineTo(c, {stLaneE, 0, cfg.Num(S, "car_start_z", -32.0f)}, 0.5f);
        LineTo(c, {stLaneE, 0, laneZ - R1}, 0.5f);
        Append(c, Arc({stLaneE - R1, 0, laneZ - R1}, R1, 0.0f, 90.0f, 0.4f, true));
        LineTo(c, {b.c.x + R2, 0, laneZ}, 0.5f);
        Append(c, Arc({b.c.x + R2, 0, laneZ - R2}, R2, 90.0f, 180.0f, 0.4f, true));
        LineTo(c, {b.c.x, 0, b.c.z - 0.2f}, 0.25f);
        path("car_street_to_bay_" + b.name, "car", onGround(c), cfg.Num(S, "car_swept_width", 2.7f), 1.6f);
    }
    // ---- refuse truck: southbound, right into the drive, to the turning area, three-point turn, out north
    {
        const float zT = nearZ - cfg.Num(S, "truck_lane_offset", 1.95f);   // truck centre line in the drive
        const float Rin = fN.c.z - zT;                                     // around the north fillet
        const float Rt = cfg.Num(S, "truck_turn_radius", 8.0f);   // centreline; outer body ~9.2 m
        // Swept band: GAZ-53A body 2.38 m + off-tracking R - sqrt(R^2 - L^2) = 1.0 m at R 7.9 m (L 3.70 m) + 2 x 0.2 m.
        const float truckW = cfg.Num(S, "truck_swept_width", 3.8f);
        std::vector<V3> in;
        LineTo(in, {fN.c.x + Rin, 0, cfg.Num(S, "truck_start_z", 40.0f)}, 0.5f);
        LineTo(in, {fN.c.x + Rin, 0, fN.c.z}, 0.5f);
        Append(in, Arc(fN.c, Rin, 0.0f, -90.0f, 0.4f, true));
        const float xs = ta.area.x1 - 0.5f;
        LineTo(in, {xs, 0, zT}, 0.5f);
        path("refuse_truck_in", "refuse_truck", onGround(in), truckW, 3.5f);
        // Forward left (west -> south), reverse (rear swings north-west, nose ends east), then out.
        const V3 c1{xs, 0, zT - Rt};
        path("refuse_truck_turn_forward", "refuse_truck", onGround(Arc(c1, Rt, 90.0f, 180.0f, 0.4f)), truckW, 3.5f);
        const V3 c2{xs - 2.0f * Rt, 0, zT - Rt};
        path("refuse_truck_turn_reverse", "refuse_truck", onGround(Arc(c2, Rt, 0.0f, 90.0f, 0.4f)), truckW, 3.5f);
        const float Rout = cfg.Num(S, "truck_out_radius", 9.0f);
        // The left turn onto the street ends 0.1 m inside the east curb with the full swept band; the truck then
        // runs straight on in the northbound lane, where the band is only the body plus 0.3 m margins.
        const float xo = std::min(stLaneE, street.area.x1 - 0.5f * truckW - 0.1f);
        std::vector<V3> out;
        LineTo(out, {xs - 2.0f * Rt, 0, zT}, 0.5f);
        LineTo(out, {xo - Rout, 0, zT}, 0.5f);
        Append(out, Arc({xo - Rout, 0, zT + Rout}, Rout, -90.0f, 0.0f, 0.4f, true));
        path("refuse_truck_out", "refuse_truck", onGround(out), truckW, 3.5f);
        std::vector<V3> north;
        LineTo(north, {xo, 0, zT + Rout}, 0.5f);
        LineTo(north, {xo, 0, cfg.Num(S, "truck_end_z", 40.0f)}, 0.5f);   // 0.25 m west of the lane centre
        path("refuse_truck_out_north", "refuse_truck", onGround(north), cfg.Num(S, "truck_straight_width", 3.0f), 3.5f);
        (void)stLaneW;
    }
    // ---- fire access: the whole drive, kerb to kerb
    {
        std::vector<V3> f;
        const float zc = 0.5f * (nearZ + farZ);
        LineTo(f, {fS.c.x, 0, zc}, 0.5f);
        LineTo(f, {drive.area.x0 + 0.5f, 0, zc}, 1.0f);
        path("fire_access_drive", "fire_access", onGround(f), nearZ - farZ - 0.1f, 4.5f);
    }
    (void)Wz;
}

} // namespace sw::geo

// street_snow.cpp - the ground's snow from its causes (street_snow.h has the plan and the references).
#include "geometry/street_snow.h"
#include "geometry/block_gen.h"
#include "geometry/car_model.h"
#include "geometry/geo_util.h"
#include "geometry/scenery_parts.h"
#include "shared/roof_shared.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <queue>
#include <utility>
#include <thread>

namespace sw::geo {
namespace {

float Sat(float x) { return std::clamp(x, 0.0f, 1.0f); }
float Smooth(float a, float b, float x)
{
    const float t = Sat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// Tunables, each from a cause (the report cites them).
constexpr float kWindReach = 25.0f;       // m: the Sx search; a yard's fetch, not Tabler's 30 H (supply-limited, solid blocks)
constexpr float kWindHalfAngle = 12.0f;   // deg: five rays over -12..+12 around the wind (Winstral: a +-15 deg window)
constexpr int kWindRays = 5;
constexpr float kScourMinHeight = 3.0f;   // m: a face that throws a horseshoe vortex (a car or a fence does not)
constexpr float kCoverMinHeight = 1.8f;   // m: canopies, balconies and crowns intercept; car roofs (1.4-1.5 m) do not
constexpr float kFallSlant = 0.35f;       // m of downwind drift per m of fall: light snow at ~1 m/s in a 0.35 m/s yard breeze
constexpr float kRasterTop = 14.0f;       // m above the ground: higher geometry cannot shelter within the reach that matters

struct Seg { float ax, az, bx, bz, halfWidth, wear = 0.85f; };

float SegDist(float px, float pz, float ax, float az, float bx, float bz)
{
    const float dx = bx - ax, dz = bz - az;
    const float l2 = dx * dx + dz * dz;
    const float t = l2 > 0.0f ? Sat(((px - ax) * dx + (pz - az) * dz) / l2) : 0.0f;
    const float ex = ax + t * dx - px, ez = az + t * dz - pz;
    return std::sqrt(ex * ex + ez * ez);
}

// Distance from p to a block's plan rectangle (0 inside); block-local x in [-length/2, length/2], z in [0, depth].
float BlockDist(const BlockInfo& bl, float x, float z)
{
    const V3 l = bl.xf.InvPoint({x, bl.xf.t.y, z});
    const float dx = std::max(std::fabs(l.x) - 0.5f * bl.length, 0.0f);
    const float dz = std::max({-l.z, l.z - bl.depth, 0.0f});
    return std::sqrt(dx * dx + dz * dz);
}

struct Grid
{
    float x0 = 0, z0 = 0, inv = kSnowGroundCellsPerM;
    int w = 0, h = 0;
    size_t Idx(int i, int j) const { return static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i); }
    float Cx(int i) const { return x0 + (static_cast<float>(i) + 0.5f) / inv; }
    float Cz(int j) const { return z0 + (static_cast<float>(j) + 0.5f) / inv; }
    int I(float x) const { return static_cast<int>(std::floor((x - x0) * inv)); }
    int J(float z) const { return static_cast<int>(std::floor((z - z0) * inv)); }
    bool In(int i, int j) const { return i >= 0 && j >= 0 && i < w && j < h; }
};

// Rows [0, h) split over the hardware threads; each row is written by one thread only (deterministic).
void ParallelRows(int h, const std::function<void(int, int)>& rows)
{
    const unsigned n = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    const int per = (h + static_cast<int>(n) - 1) / static_cast<int>(n);
    for (unsigned k = 0; k < n; ++k)
    {
        const int a = static_cast<int>(k) * per, b = std::min(h, a + per);
        if (a < b) pool.emplace_back(rows, a, b);
    }
    for (std::thread& t : pool) t.join();
}

void Box3(const Grid& G, std::vector<float>& f)
{
    std::vector<float> o(f.size());
    ParallelRows(G.h, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < G.w; ++i)
            {
                float s = 0;
                int n = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di)
                        if (G.In(i + di, j + dj))
                        {
                            s += f[G.Idx(i + di, j + dj)];
                            ++n;
                        }
                o[G.Idx(i, j)] = s / static_cast<float>(n);
            }
    });
    f.swap(o);
}

uint8_t Unorm8(float v) { return static_cast<uint8_t>(Sat(v) * 255.0f + 0.5f); }

} // namespace

bool CarMovedSinceSnow(const CarBuild& c)
{
    return c.state == CarState::Parked && Hash01(0x5A0Eu, static_cast<uint64_t>(std::lround(c.origin.x * 100.0f)) & 0xFFFFFFu,
                                                 static_cast<uint64_t>(std::lround(c.origin.z * 100.0f)) & 0xFFFFFFu) < 0.5f;
}

bool IsGroundVertex(const Vertex& v, float groundY)
{
    if ((v.flags & (VF_NO_SNOW | VF_INDOOR | VF_VEHICLE | VF_FACADE)) != 0u) return false;
    if (v.material != MAT_ASPHALT && v.material != MAT_DIRT && v.material != MAT_PAVING && v.material != MAT_CONCRETE) return false;
    // Earth reaches higher than the rest: the yard's low mounds (scenery_props.cpp BuildMound, up to 0.45 m plus unevenness).
    return v.normal.y > 0.7f && std::fabs(v.pos.y - groundY) < (v.material == MAT_DIRT ? 0.56f : 0.3f);
}

// The way people take from a to b over cells they can stand on: the shortest grid path that keeps `clear` metres from what
// is `blocked`, pulled straight where the view is free, its corners rounded by habit. Within kDoor of either end only the
// blocked cells themselves are avoided (a door, a bin). Empty when there is no way.
constexpr float kDoor = 1.5f;
std::vector<V3> WalkRoute(const Grid& G, const std::vector<uint8_t>& blocked, V3 a, V3 b, float clear)
{
    const int pad = static_cast<int>(6.0f * G.inv);
    const int i0 = std::max(0, G.I(std::min(a.x, b.x)) - pad), i1 = std::min(G.w - 1, G.I(std::max(a.x, b.x)) + pad);
    const int j0 = std::max(0, G.J(std::min(a.z, b.z)) - pad), j1 = std::min(G.h - 1, G.J(std::max(a.z, b.z)) + pad);
    const int w = i1 - i0 + 1, h = j1 - j0 + 1, reach = static_cast<int>(std::ceil(clear * G.inv));
    if (w < 2 || h < 2) return {};
    std::vector<uint8_t> shut(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    auto At = [&](int i, int j) { return static_cast<size_t>(j - j0) * static_cast<size_t>(w) + static_cast<size_t>(i - i0); };
    auto nearEnd = [&](float x, float z) { return std::min(std::hypot(x - a.x, z - a.z), std::hypot(x - b.x, z - b.z)) < kDoor; };
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
        {
            const bool end = nearEnd(G.Cx(i), G.Cz(j));
            for (int dj = -reach; dj <= reach && !shut[At(i, j)]; ++dj)
                for (int di = -reach; di <= reach; ++di)
                    if (G.In(i + di, j + dj) && blocked[G.Idx(i + di, j + dj)] != 0 &&
                        (end ? di == 0 && dj == 0 : std::hypot(static_cast<float>(di), static_cast<float>(dj)) <= clear * G.inv))
                    {
                        shut[At(i, j)] = 1;
                        break;
                    }
        }
    const int ai = std::clamp(G.I(a.x), i0, i1), aj = std::clamp(G.J(a.z), j0, j1), bi = std::clamp(G.I(b.x), i0, i1), bj = std::clamp(G.J(b.z), j0, j1);
    shut[At(ai, aj)] = shut[At(bi, bj)] = 0;
    std::vector<float> cost(shut.size(), 1e30f);
    std::vector<int> from(shut.size(), -1);
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    const int start = static_cast<int>(At(ai, aj)), goal = static_cast<int>(At(bi, bj));
    cost[static_cast<size_t>(start)] = 0.0f;
    open.push({0.0f, start});
    while (!open.empty())
    {
        const auto [c, n] = open.top();
        open.pop();
        if (n == goal) break;
        if (c > cost[static_cast<size_t>(n)]) continue;
        const int ni = n % w, nj = n / w;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di)
            {
                const int qi = ni + di, qj = nj + dj;
                if ((di == 0 && dj == 0) || qi < 0 || qj < 0 || qi >= w || qj >= h) continue;
                const int q = qj * w + qi;
                const float nc = c + (di != 0 && dj != 0 ? 1.41421f : 1.0f);
                if (shut[static_cast<size_t>(q)] != 0 || nc >= cost[static_cast<size_t>(q)]) continue;
                cost[static_cast<size_t>(q)] = nc;
                from[static_cast<size_t>(q)] = n;
                open.push({nc, q});
            }
    }
    if (goal != start && from[static_cast<size_t>(goal)] < 0) return {};
    std::vector<V3> cells;
    for (int n = goal; n >= 0; n = from[static_cast<size_t>(n)]) cells.push_back({G.Cx(i0 + n % w), 0.0f, G.Cz(j0 + n / w)});
    std::reverse(cells.begin(), cells.end());
    cells.front() = {a.x, 0.0f, a.z};
    cells.back() = {b.x, 0.0f, b.z};
    auto freeView = [&](const V3& p, const V3& q) {
        const int n = std::max(1, static_cast<int>(std::ceil(std::hypot(q.x - p.x, q.z - p.z) * G.inv * 2.0f)));
        for (int k = 0; k <= n; ++k)
        {
            const float t = static_cast<float>(k) / static_cast<float>(n);
            const int i = G.I(p.x + (q.x - p.x) * t), j = G.J(p.z + (q.z - p.z) * t);
            if (i < i0 || i > i1 || j < j0 || j > j1 || shut[At(i, j)] != 0) return false;
        }
        return true;
    };
    std::vector<V3> bends{cells.front()};
    for (size_t k = 0; k + 1 < cells.size();)
    {
        size_t far = k + 1;
        for (size_t q = k + 2; q < cells.size(); ++q)
            if (freeView(cells[k], cells[q])) far = q;
        bends.push_back(cells[far]);
        k = far;
    }
    std::vector<V3> line{bends.front()};
    for (size_t k = 0; k + 1 < bends.size(); ++k)
    {
        const V3 d = bends[k + 1] - bends[k];
        const int n = std::max(1, static_cast<int>(std::lround(std::hypot(d.x, d.z) / 0.5f)));
        for (int q = 1; q <= n; ++q) line.push_back(bends[k] + d * (static_cast<float>(q) / static_cast<float>(n)));
    }
    for (int pass = 0; pass < 6; ++pass)   // round the corners where there is room for it
    {
        std::vector<V3> soft = line;
        for (size_t k = 1; k + 1 < line.size(); ++k) soft[k] = line[k] * 0.5f + (line[k - 1] + line[k + 1]) * 0.25f;
        for (size_t k = 1; k + 1 < line.size(); ++k)
            if (freeView(soft[k], line[k - 1]) && freeView(soft[k], line[k + 1])) line[k] = soft[k];
    }
    return line;
}

SnowGroundStats BakeGroundSnow(const ScenerySite& site, const std::vector<BlockInfo>& blocks, const std::vector<CarBuild>& cars,
                               size_t firstVertex, SceneGeometry& scene)
{
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    SnowGroundStats st;
    std::vector<Vertex>& V = scene.mesh.vertices;
    const std::vector<uint32_t>& I = scene.mesh.indices;
    auto groundAt = [&](float x, float z) { return site.groundAt ? site.groundAt(x, z) : site.groundY; };

    // ---- the ground: VF_GROUND by a geometric rule, and the map's extent from it
    float mnx = 1e30f, mnz = 1e30f, mxx = -1e30f, mxz = -1e30f;
    for (size_t i = firstVertex; i < V.size(); ++i)
    {
        Vertex& v = V[i];
        if (v.normal.y <= 0.7f || !IsGroundVertex(v, groundAt(v.pos.x, v.pos.z))) continue;
        v.flags |= VF_GROUND;
        ++st.groundVerts;
        mnx = std::min(mnx, v.pos.x);
        mxx = std::max(mxx, v.pos.x);
        mnz = std::min(mnz, v.pos.z);
        mxz = std::max(mxz, v.pos.z);
    }
    if (st.groundVerts == 0) return st;
    Grid G;
    G.x0 = std::floor(mnx) - 1.0f;
    G.z0 = std::floor(mnz) - 1.0f;
    G.w = static_cast<int>(std::ceil((mxx + 1.0f - G.x0) * G.inv));
    G.h = static_cast<int>(std::ceil((mxz + 1.0f - G.z0) * G.inv));
    const size_t N = static_cast<size_t>(G.w) * static_cast<size_t>(G.h);

    const double groundS = std::chrono::duration<double>(Clock::now() - t0).count();
    std::vector<float> gnd(N);
    ParallelRows(G.h, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < G.w; ++i) gnd[G.Idx(i, j)] = groundAt(G.Cx(i), G.Cz(j));
    });

    // ---- raster from above: what stands on the ground (height), what covers it (fall interception), what it is made of
    std::vector<float> top(N, 0.0f), low(N, 1e9f), coverRaw(N, 0.0f), coverH(N, 0.0f);   // low: lowest geometry above the ground
    std::vector<float> humpH(N, 0.0f);    // and how high it is
    std::vector<uint8_t> hump(N, 0);      // earth more than 8 cm over the ground (a mound): nobody walks over it
    std::vector<uint8_t> surface(N, 0);   // 0 unknown, 1 soft (earth, lawn), 2 shovelled (paving, cast slabs, curbs), 3 driven (asphalt)
    const auto tr0 = Clock::now();
    const float conservative = 0.18f;     // m: half a texel's diagonal, so a fence or a wall seen edge-on still lands
    // Candidates first (one pass), then row bands in parallel: each band walks the candidates that reach it and writes
    // only its own rows, in the same triangle order as a serial pass (so the result does not depend on the threads).
    struct Cand { uint32_t t; int i0, i1, j0, j1; };
    std::vector<Cand> cands;
    for (size_t t = 0; t + 2 < I.size(); t += 3)
    {
        const Vertex& a = V[I[t]];
        const Vertex& b = V[I[t + 1]];
        const Vertex& c = V[I[t + 2]];
        if ((a.flags & VF_INDOOR) != 0u || a.material == MAT_GLASSWARE || (a.material == MAT_GLASS && (a.flags & VF_REAL_INTERIOR) != 0u))
            continue;
        if (std::min({a.pos.y, b.pos.y, c.pos.y}) > site.groundY + kRasterTop) continue;
        const bool ground = (a.flags & b.flags & c.flags & VF_GROUND) != 0u;
        const float pad = ground ? 0.0f : conservative;
        const int i0 = std::max(0, G.I(std::min({a.pos.x, b.pos.x, c.pos.x}) - pad)), i1 = std::min(G.w - 1, G.I(std::max({a.pos.x, b.pos.x, c.pos.x}) + pad));
        const int j0 = std::max(0, G.J(std::min({a.pos.z, b.pos.z, c.pos.z}) - pad)), j1 = std::min(G.h - 1, G.J(std::max({a.pos.z, b.pos.z, c.pos.z}) + pad));
        if (i0 > i1 || j0 > j1) continue;
        cands.push_back({static_cast<uint32_t>(t), i0, i1, j0, j1});
    }
    st.rasterTris = cands.size();
    ParallelRows(G.h, [&](int band0, int band1) {
    for (const Cand& cd : cands)
    {
        if (cd.j1 < band0 || cd.j0 >= band1) continue;
        const Vertex& a = V[I[cd.t]];
        const Vertex& b = V[I[cd.t + 1]];
        const Vertex& c = V[I[cd.t + 2]];
        const float maxY = std::max({a.pos.y, b.pos.y, c.pos.y});
        const bool ground = (a.flags & b.flags & c.flags & VF_GROUND) != 0u;
        const int i0 = cd.i0, i1 = cd.i1, j0 = std::max(cd.j0, band0), j1 = std::min(cd.j1, band1 - 1);
        // Plan barycentrics; a face seen edge-on from above (a wall, a fence) has none and takes its top.
        const float e1x = b.pos.x - a.pos.x, e1z = b.pos.z - a.pos.z, e2x = c.pos.x - a.pos.x, e2z = c.pos.z - a.pos.z;
        const float det = e1x * e2z - e2x * e1z;
        const float nlen = std::sqrt(det * det + std::pow((b.pos.y - a.pos.y) * e2z - (c.pos.y - a.pos.y) * e1z, 2.0f) +
                                     std::pow((b.pos.y - a.pos.y) * e2x - (c.pos.y - a.pos.y) * e1x, 2.0f));
        const float upness = nlen > 0.0f ? std::fabs(det) / nlen : 0.0f;   // |face normal . y|
        const bool flat = upness > 0.2f;
        const bool facesUp = flat && det != 0.0f;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
            {
                const float px = G.Cx(i), pz = G.Cz(j);
                float u = 0, w = 0;
                bool inside = false;
                if (flat)
                {
                    u = ((px - a.pos.x) * e2z - e2x * (pz - a.pos.z)) / det;
                    w = (e1x * (pz - a.pos.z) - (px - a.pos.x) * e1z) / det;
                    inside = u >= 0.0f && w >= 0.0f && u + w <= 1.0f;
                }
                if (ground)
                {
                    if (!inside) continue;
                    const uint8_t s = a.material == MAT_ASPHALT ? 3 : a.material == MAT_DIRT ? 1 : 2;
                    surface[G.Idx(i, j)] = std::max(surface[G.Idx(i, j)], s);
                    const float rise = a.pos.y + u * (b.pos.y - a.pos.y) + w * (c.pos.y - a.pos.y) - gnd[G.Idx(i, j)];
                    if (s == 1 && rise > 0.08f) hump[G.Idx(i, j)] = 1, humpH[G.Idx(i, j)] = std::max(humpH[G.Idx(i, j)], rise);
                    continue;
                }
                if (!inside)
                {
                    const float d = std::min({SegDist(px, pz, a.pos.x, a.pos.z, b.pos.x, b.pos.z), SegDist(px, pz, b.pos.x, b.pos.z, c.pos.x, c.pos.z),
                                              SegDist(px, pz, c.pos.x, c.pos.z, a.pos.x, a.pos.z)});
                    if (d > conservative) continue;
                }
                const size_t k = G.Idx(i, j);
                const float y = flat && inside ? a.pos.y + u * (b.pos.y - a.pos.y) + w * (c.pos.y - a.pos.y) : maxY;
                const float above = y - gnd[k];
                if (above <= 0.05f) continue;
                top[k] = std::max(top[k], std::min(above, 40.0f));
                low[k] = std::min(low[k], std::min({a.pos.y, b.pos.y, c.pos.y}) - gnd[k]);
                if (facesUp && inside && above >= kCoverMinHeight && (a.flags & VF_VEHICLE) == 0u)
                {
                    const float cv = a.material == MAT_BARK ? 0.25f : 1.0f;   // a bare crown lets most of the fall through
                    if (cv > coverRaw[k] || (cv == coverRaw[k] && above < coverH[k]))
                    {
                        coverRaw[k] = cv;
                        coverH[k] = above;
                    }
                }
            }
    }
    });
    // The blocks are solid from the ground to the roof (their raster is only the walls: the rooms inside are VF_INDOOR).
    for (const BlockInfo& bl : blocks)
        for (int j = 0; j < G.h; ++j)
            for (int i = 0; i < G.w; ++i)
                if (BlockDist(bl, G.Cx(i), G.Cz(j)) <= 0.0f)
                {
                    const size_t k = G.Idx(i, j);
                    top[k] = std::max(top[k], bl.roofY - gnd[k]);
                    low[k] = 0.0f;
                }
    // What the wind sees: a body standing on the ground is solid, an elevated one (a crown, a canopy) lets most of the
    // wind under it, and a thin one (a lamp post, a trunk, a fence wire) barely slows it. Solid fraction over 3 x 3
    // texels (0.75 m), squared: a pole keeps 1 %, a car or a kiosk all of its height.
    std::vector<float> wall(N, 0.0f);
    ParallelRows(G.h, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < G.w; ++i)
            {
                float f = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di)
                        if (G.In(i + di, j + dj))
                        {
                            const size_t q = G.Idx(i + di, j + dj);
                            f += top[q] <= 0.3f ? 0.0f : low[q] < 1.0f ? 1.0f : 0.3f;
                        }
                f /= 9.0f;
                wall[G.Idx(i, j)] = top[G.Idx(i, j)] * f * f;
            }
    });
    st.rasterSeconds = std::chrono::duration<double>(Clock::now() - tr0).count();

    // Cover: falling snow slants downwind, so a canopy's dry patch lies downwind of it by its height times the slant.
    std::vector<float> cover(N, 0.0f);
    for (int j = 0; j < G.h; ++j)
        for (int i = 0; i < G.w; ++i)
        {
            const size_t k = G.Idx(i, j);
            if (coverRaw[k] <= 0.0f) continue;
            const float s = coverH[k] * kFallSlant;
            const int ti = G.I(G.Cx(i) + SCENE_WIND_TO_X * s), tj = G.J(G.Cz(j) + SCENE_WIND_TO_Z * s);
            if (G.In(ti, tj)) cover[G.Idx(ti, tj)] = std::max(cover[G.Idx(ti, tj)], coverRaw[k]);
        }
    Box3(G, cover);

    // ---- wind: Winstral Sx (mean over three rays of the steepest upwind obstruction) and the windward-foot scour
    const auto tw0 = Clock::now();
    std::vector<float> shelter(N, 0.0f), exposure(N, 0.0f);
    float rays[kWindRays][2];
    for (int r = 0; r < kWindRays; ++r)
    {
        const float a = (2.0f * static_cast<float>(r) / static_cast<float>(kWindRays - 1) - 1.0f) * kWindHalfAngle * (3.14159265f / 180.0f);
        rays[r][0] = -(SCENE_WIND_TO_X * std::cos(a) - SCENE_WIND_TO_Z * std::sin(a));   // upwind
        rays[r][1] = -(SCENE_WIND_TO_X * std::sin(a) + SCENE_WIND_TO_Z * std::cos(a));
    }
    ParallelRows(G.h, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < G.w; ++i)
            {
                const size_t k = G.Idx(i, j);
                const float px = G.Cx(i), pz = G.Cz(j), gp = gnd[k] + 0.05f;
                float sx = 0;
                for (const auto& ray : rays)
                {
                    float best = -1.0f;
                    for (float d = 0.375f; d <= kWindReach; d += std::max(0.25f, d * 0.08f))
                    {
                        const int qi = G.I(px + ray[0] * d), qj = G.J(pz + ray[1] * d);
                        if (!G.In(qi, qj)) break;   // past the map: open ground, nothing higher
                        const size_t q = G.Idx(qi, qj);
                        best = std::max(best, (gnd[q] + wall[q] - gp) / d * (1.0f - Smooth(0.5f * kWindReach, kWindReach, d)));
                    }
                    sx += best;
                }
                sx /= static_cast<float>(kWindRays);
                float scour = 0;
                for (float d = 0.25f; d <= 4.0f; d += 0.25f)
                {
                    const int qi = G.I(px + SCENE_WIND_TO_X * d), qj = G.J(pz + SCENE_WIND_TO_Z * d);
                    if (!G.In(qi, qj)) break;
                    const size_t q = G.Idx(qi, qj);
                    const float hq = wall[q];
                    if (hq < kScourMinHeight || low[q] > 0.5f) continue;   // a face down to the ground, not a crown
                    const float width = 0.8f + 0.05f * hq;   // the bare strip grows with the face (O'Rourke: the trapped eddy)
                    scour = 1.0f - Smooth(0.4f * width, width, d);
                    break;
                }
                shelter[k] = Smooth(0.05f, 1.2f, sx);   // deepest against the lee wall, thinning out over a few heights
                exposure[k] = std::max(0.3f * (1.0f - Smooth(0.0f, 0.06f, sx)), scour);   // open, wind-swept ground keeps a thin crust
            }
    });
    st.windSeconds = std::chrono::duration<double>(Clock::now() - tw0).count();

    // ---- heat: plinths over warm basements, and the heating mains from the street to each block's thermal entry
    std::vector<Seg> mains;
    {
        // One trunk along x between the blocks, entering from the street at the east edge; a branch to each block's
        // thermal entry (ITP), mid-block in the basement on the facade that faces the trunk, beside a stair bay rather
        // than under its porch.
        std::vector<V3> entries;
        float zs = 0;
        for (const BlockInfo& bl : blocks) zs += bl.xf.Point({0.0f, 0.0f, 0.5f * bl.depth}).z;
        if (!blocks.empty())
        {
            zs /= static_cast<float>(blocks.size());
            if (blocks.size() == 1 && !site.footprints.empty()) zs += 16.0f * site.footprints[0].courtyardDir.z;
        }
        for (const BlockInfo& bl : blocks)
        {
            float lx = 0.0f;
            for (float ex : bl.entranceX)
                if (std::fabs(ex - lx) < 2.5f) lx = ex + 3.0f;
            const V3 front = bl.xf.Point({lx, 0.0f, -0.5f}), back = bl.xf.Point({lx, 0.0f, bl.depth + 0.5f});
            entries.push_back(std::fabs(front.z - zs) < std::fabs(back.z - zs) ? front : back);
        }
        if (!entries.empty())
        {
            float xmin = 1e30f;
            for (const V3& e : entries) xmin = std::min(xmin, e.x);
            const float xs = site.courtyard.x1;
            auto clear = [&](float ax, float az, float bx, float bz) {
                const float len = std::hypot(bx - ax, bz - az);
                for (float s = 1.0f; s < len - 1.0f; s += 1.0f)
                    for (const BlockInfo& bl : blocks)
                        if (BlockDist(bl, ax + (bx - ax) * s / len, az + (bz - az) * s / len) <= 0.0f) return false;
                return true;
            };
            auto add = [&](float ax, float az, float bx, float bz) {
                mains.push_back({ax, az, bx, bz, 0.6f});
                SceneGeometry::LayoutPath p;
                p.name = "heating_main_" + std::to_string(mains.size());
                p.kind = "heating_main";
                p.width = 1.2f;
                p.clearHeight = 0.01f;   // buried about a metre down: nothing to keep clear above it
                p.points = {{ax, groundAt(ax, az), az}, {bx, groundAt(bx, bz), bz}};
                scene.layoutPaths.push_back(p);
            };
            if (clear(xs, zs, xmin, zs)) add(xs, zs, xmin, zs);
            for (const V3& e : entries)
                if (clear(e.x, zs, e.x, e.z)) add(e.x, zs, e.x, e.z);
            st.heatingMains = mains.size();
        }
    }

    // ---- wear: trodden lines across soft ground (layout walk paths, worn walkways, desire lines), cars
    auto forBox = [&](float x0, float z0, float x1, float z1, const std::function<void(size_t, float, float)>& fn) {
        const int i0 = std::max(0, G.I(x0)), i1 = std::min(G.w - 1, G.I(x1)), j0 = std::max(0, G.J(z0)), j1 = std::min(G.h - 1, G.J(z1));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) fn(G.Idx(i, j), G.Cx(i), G.Cz(j));
    };
    std::vector<Seg> trodden;
    for (const SceneGeometry::LayoutPath& p : scene.layoutPaths)
        if (p.kind == "walk")
            for (size_t s = 0; s + 1 < p.points.size(); ++s)
                trodden.push_back({p.points[s].x, p.points[s].z, p.points[s + 1].x, p.points[s + 1].z, 0.35f});
    for (const ScenerySite::Walkway& wk : site.walkways)
        if (wk.worn)
            for (size_t s = 0; s + 1 < wk.pts.size(); ++s)
                trodden.push_back({wk.pts[s].x, wk.pts[s].z, wk.pts[s + 1].x, wk.pts[s + 1].z, 0.35f});
    {
        // Desire lines: residents cut across the lawn where the paved way (axis-aligned in this yard) is a fifth longer.
        std::vector<V3> goals;
        if (site.binPad.valid) goals.push_back(site.binPad.centre);
        goals.push_back(site.playground);
        if (site.square.x1 > site.square.x0) goals.push_back(site.squareCentre);
        std::vector<uint8_t> blocked(N, 0);   // what a walker goes round: anything over 0.25 m he cannot pass under, and mounds
        for (size_t k = 0; k < N; ++k) blocked[k] = (top[k] >= 0.25f && low[k] <= 1.9f) || hump[k] != 0 ? 1 : 0;
        for (const auto& lb : scene.layoutBoxes)   // a ploughed bank is no way either, not even over its low end
        {
            if (lb.kind != "snow_store") continue;
            const float yaw = lb.yawDegrees * (3.14159265f / 180.0f), c = std::cos(yaw), s = std::sin(yaw);
            const float hx = lb.halfExtent.x, hz = lb.halfExtent.z, r = std::hypot(hx, hz);
            forBox(lb.center.x - r, lb.center.z - r, lb.center.x + r, lb.center.z + r, [&](size_t k, float px, float pz) {
                const float dx = px - lb.center.x, dz = pz - lb.center.z;
                if (std::fabs(c * dx - s * dz) <= hx && std::fabs(s * dx + c * dz) <= hz) blocked[k] = 1;
            });
        }
        for (const V3& e : site.entrances)
        {
            // One line per entrance, to its nearest goal: people from one door share one trodden line.
            float bestLen = 1e30f;
            V3 best;
            for (const V3& g : goals)
            {
                const float dx = g.x - e.x, dz = g.z - e.z, len = std::hypot(dx, dz);
                if (len < 6.0f || len > 80.0f || len > 0.8f * (std::fabs(dx) + std::fabs(dz)) || len >= bestLen) continue;
                bool ok = true;
                for (float s = 2.0f; ok && s < len - 1.0f; s += 1.0f)
                    for (const BlockInfo& bl : blocks)
                        if (BlockDist(bl, e.x + dx * s / len, e.z + dz * s / len) < 0.3f) ok = false;
                if (!ok) continue;
                bestLen = len;
                best = g;
            }
            if (bestLen > 1e29f) continue;
            // The line begins where the porch, its steps and rails end, and stops short of what stands at the goal.
            auto openFrom = [&](V3 p, V3 q) {
                const V3 d = (q - p) * (1.0f / std::max(0.01f, std::hypot(q.x - p.x, q.z - p.z)));
                for (float s = 0.0f; s < 8.0f; s += 0.25f)
                {
                    const V3 at = p + d * s;
                    bool open = true;
                    for (int dj = -2; dj <= 2 && open; ++dj)
                        for (int di = -2; di <= 2 && open; ++di)
                            open = G.In(G.I(at.x) + di, G.J(at.z) + dj) && blocked[G.Idx(G.I(at.x) + di, G.J(at.z) + dj)] == 0;
                    if (open) return at;
                }
                return p;
            };
            const V3 start = openFrom(e, best), end = openFrom(best, e);
            const std::vector<V3> way = WalkRoute(G, blocked, start, end, 0.55f);
            if (way.size() < 2)
            {
                std::printf("[ground snow] no way on foot from the entrance at (%.1f, %.1f) to (%.1f, %.1f)\n", e.x, e.z, best.x, best.z);
                continue;
            }
            ++st.desireLines;
            SceneGeometry::LayoutPath p;   // registered without its ends (steps, bins), so layoutcheck proves it clear
            p.name = "desire_line_entrance_" + std::to_string(st.desireLines);
            p.kind = "desire_line";
            p.width = 0.6f;
            p.clearHeight = 1.9f;
            for (size_t q = 0; q < way.size(); ++q)
            {
                if (q > 0) trodden.push_back({way[q - 1].x, way[q - 1].z, way[q].x, way[q].z, 0.3f});
                if (std::min(std::hypot(way[q].x - start.x, way[q].z - start.z), std::hypot(way[q].x - end.x, way[q].z - end.z)) > kDoor + 0.3f)
                    p.points.push_back({way[q].x, groundAt(way[q].x, way[q].z), way[q].z});
            }
            if (p.points.size() > 1) scene.layoutPaths.push_back(p);
        }
        // The lock-up garages: a low row at least 15 m long, found in the raster like every other obstruction. Paving
        // reaches one end of it at most, so the drivers cut from the end of their entrance's paved spur over the lawn to
        // the lock-ups. They share one line, walked every day and both ways: the shortest that saves a fifth of the paved
        // way, bending as little as it must round whatever stands on the ground (the playground, a trunk, a mound).
        int gi0 = 0, gi1 = -1, gj = -1;
        for (int j = std::max(0, G.J(site.courtyard.z0)); j < std::min(G.h, G.J(site.courtyard.z1)); ++j)
            for (int i = 0, run = 0; i < G.w; ++i)
            {
                run = top[G.Idx(i, j)] > 1.8f && top[G.Idx(i, j)] < 3.5f ? run + 1 : 0;
                if (static_cast<float>(run) < 15.0f * G.inv || run <= gi1 - gi0 + 1) continue;
                gi0 = i - run + 1, gi1 = i, gj = j;
            }
        if (gj >= 0)
        {
            while (gj + 1 < G.h && top[G.Idx((gi0 + gi1) / 2, gj + 1)] > 1.8f) ++gj;   // the front (+z: the doors)
            const float gz = G.Cz(gj) + 0.8f;
            constexpr int kBends = 12;   // chords of the trodden curve
            constexpr float kHalf = 0.45f;
            std::vector<V3> line, c(kBends + 1);
            float lineLen = 1e30f;
            for (const V3& e : site.entrances)
            {
                V3 from = e;
                for (const ScenerySite::Walkway& wk : site.walkways)
                    if (!wk.worn && wk.pts.size() > 1 && std::hypot(wk.pts.front().x - e.x, wk.pts.front().z - e.z) < 1.5f) from = wk.pts.back();
                for (float gx = G.Cx(gi0) + 1.6f; gx < G.Cx(gi1); gx += 3.2f)   // one lock-up is 3.2 m wide
                {
                    const float dx = gx - from.x, dz = gz - from.z, straight = std::hypot(dx, dz);
                    if (straight < 6.0f || straight >= lineLen) continue;
                    for (int n = 0; n <= 24; ++n)   // bow 0, +0.5, -0.5, +1 ... 6 m to either side: the least that is clear
                    {
                        const float bow = 0.5f * static_cast<float>((n + 1) / 2) * ((n & 1) ? 1.0f : -1.0f);
                        const float mx = from.x + 0.5f * dx - 2.0f * bow * dz / straight, mz = from.z + 0.5f * dz + 2.0f * bow * dx / straight;
                        float len = 0;
                        bool ok = true;
                        for (int q = 0; q <= kBends; ++q)
                        {
                            const float t = static_cast<float>(q) / kBends, u = 1.0f - t;
                            c[q] = {u * u * from.x + 2.0f * u * t * mx + t * t * gx, 0.0f, u * u * from.z + 2.0f * u * t * mz + t * t * gz};
                            if (q == 0) continue;
                            const float sx = c[q].x - c[q - 1].x, sz = c[q].z - c[q - 1].z, sl = std::hypot(sx, sz);
                            len += sl;
                            for (float s = 0.0f; ok && s <= sl; s += 0.25f)
                                for (float o = -kHalf - 0.25f; ok && o <= kHalf + 0.26f; o += 0.175f)
                                {
                                    const int i = G.I(c[q - 1].x + (sx * s - sz * o) / sl), j = G.J(c[q - 1].z + (sz * s + sx * o) / sl);
                                    ok = G.In(i, j) && hump[G.Idx(i, j)] == 0 && (top[G.Idx(i, j)] < 0.25f || low[G.Idx(i, j)] > 1.9f);
                                }
                        }
                        if (!ok) continue;
                        if (len < lineLen && len <= 0.8f * (std::fabs(dx) + std::fabs(dz)))
                        {
                            lineLen = len;
                            line = c;
                        }
                        break;
                    }
                }
            }
            if (!line.empty())
            {
                ++st.desireLines;
                SceneGeometry::LayoutPath p;
                p.name = "desire_line_garages";
                p.kind = "desire_line";
                p.width = 2.0f * kHalf;
                p.clearHeight = 1.9f;
                for (size_t q = 0; q < line.size(); ++q)
                {
                    // Feet pack this snow rather than wear it off, and no two stretches are walked equally wide.
                    if (q > 0) trodden.push_back({line[q - 1].x, line[q - 1].z, line[q].x, line[q].z, kHalf * (0.75f + 0.35f * Hash01(0x7A11u, q)), 0.62f});
                    p.points.push_back({line[q].x, groundAt(line[q].x, line[q].z), line[q].z});
                }
                scene.layoutPaths.push_back(p);
            }
        }
    }
    struct CarRect { V3 o, ax, az; float x0, x1, hz; bool moved; };
    std::vector<CarRect> carRects;
    for (const CarBuild& c : cars)
    {
        const bool moved = CarMovedSinceSnow(c);
        carRects.push_back({c.origin, c.ax, c.az, c.footMinX, c.footMaxX, c.footHalfZ, moved});
        ++(moved ? st.carsMoved : st.carsBare);
    }

    // ---- splat each cause over its own neighbourhood (a gather over every texel would cost N x segments)
    const auto tc0 = Clock::now();
    std::vector<float> melt(N, 0.0f), trod(N, 0.0f);
    std::vector<uint8_t> inBlock(N, 0), carMark(N, 0);   // carMark: 1 bare (not moved since the fall), 2 packed (moved)
    for (const BlockInfo& bl : blocks)
    {
        float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
        for (int c = 0; c < 4; ++c)
        {
            const V3 q = bl.xf.Point({(c & 1) ? 0.5f * bl.length : -0.5f * bl.length, 0.0f, (c & 2) ? bl.depth : 0.0f});
            x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), z0 = std::min(z0, q.z), z1 = std::max(z1, q.z);
        }
        forBox(x0 - 1.5f, z0 - 1.5f, x1 + 1.5f, z1 + 1.5f, [&](size_t k, float px, float pz) {
            const float d = BlockDist(bl, px, pz);
            if (d <= 0.0f) inBlock[k] = 1;
            if (d < 1.5f) melt[k] = std::max(melt[k], 0.75f * std::exp(-d / 0.3f));   // the warm plinth
        });
    }
    // The main's heat spreads through a metre of soil: bare and wet over the channel, a slush rim feathering out over
    // 1-2.5 m (r2/r3: a uniform band read as a paved strip). The duct is laid in ~6 m sections; each joint leaks
    // differently, so the line's width breathes from section to section (seeded per section, smooth between joints),
    // and the chambers where a branch leaves the trunk (teplokamera) run hottest: a wider bare patch.
    std::vector<V3> chambers;
    for (const Seg& m : mains)
    {
        chambers.push_back({m.ax, 0.0f, m.az});
        chambers.push_back({m.bx, 0.0f, m.bz});
        const float len = std::hypot(m.bx - m.ax, m.bz - m.az), dx = (m.bx - m.ax) / std::max(len, 1e-3f), dz = (m.bz - m.az) / std::max(len, 1e-3f);
        const uint64_t seed = HashU(static_cast<uint64_t>(std::lround(m.ax * 10.0f)) & 0xFFFFu, static_cast<uint64_t>(std::lround(m.az * 10.0f)) & 0xFFFFu);
        auto section = [&](int n) { return 0.7f + 0.55f * Hash01(seed, static_cast<uint64_t>(n) & 0xFFFFu); };
        forBox(std::min(m.ax, m.bx) - 3.6f, std::min(m.az, m.bz) - 3.6f, std::max(m.ax, m.bx) + 3.6f, std::max(m.az, m.bz) + 3.6f,
               [&](size_t k, float px, float pz) {
                   const float along = std::clamp((px - m.ax) * dx + (pz - m.az) * dz, 0.0f, len) / 6.0f;
                   const int n = static_cast<int>(std::floor(along));
                   const float f = along - static_cast<float>(n);
                   const float w = section(n) + (section(n + 1) - section(n)) * f * f * (3.0f - 2.0f * f);
                   const float r = SegDist(px, pz, m.ax, m.az, m.bx, m.bz);
                   melt[k] = std::max(melt[k], 0.95f * (1.0f - Smooth(0.15f * w, 2.8f * w, r)));
               });
    }
    for (const V3& c : chambers)
        forBox(c.x - 3.0f, c.z - 3.0f, c.x + 3.0f, c.z + 3.0f, [&](size_t k, float px, float pz) {
            melt[k] = std::max(melt[k], 0.95f * (1.0f - Smooth(0.8f, 3.0f, std::hypot(px - c.x, pz - c.z))));
        });
    for (const Seg& sg : trodden)
    {
        const float r = 1.3f * sg.halfWidth;
        forBox(std::min(sg.ax, sg.bx) - r, std::min(sg.az, sg.bz) - r, std::max(sg.ax, sg.bx) + r, std::max(sg.az, sg.bz) + r,
               [&](size_t k, float px, float pz) {
                   trod[k] = std::max(trod[k], sg.wear * (1.0f - Smooth(0.5f * sg.halfWidth, r, SegDist(px, pz, sg.ax, sg.az, sg.bx, sg.bz))));
               });
    }
    for (const CarRect& c : carRects)
    {
        const float reach = std::max({std::fabs(c.x0), std::fabs(c.x1), c.hz}) + 0.5f;
        forBox(c.o.x - reach, c.o.z - reach, c.o.x + reach, c.o.z + reach, [&](size_t k, float px, float pz) {
            const float rx = px - c.o.x, rz = pz - c.o.z;
            const float lx = rx * c.ax.x + rz * c.ax.z, lz = rx * c.az.x + rz * c.az.z;
            const float grow = c.moved ? 0.3f : -0.1f;
            if (lx < c.x0 - grow || lx > c.x1 + grow || std::fabs(lz) > c.hz + grow) return;
            carMark[k] = std::max<uint8_t>(carMark[k], c.moved ? 2 : 1);
        });
    }

    // ---- combine per texel
    Box3(G, shelter);
    Box3(G, shelter);
    Box3(G, exposure);
    std::vector<uint32_t> mip0(N);
    ParallelRows(G.h, [&](int j0, int j1) {
        for (int j = j0; j < j1; ++j)
            for (int i = 0; i < G.w; ++i)
            {
                const size_t k = G.Idx(i, j);
                float mt = melt[k], wear = 0, sh = shelter[k], ex = exposure[k];
                const uint8_t surf = surface[k];
                if (surf == 2) wear = std::max(0.45f, trod[k]);   // shovelled: a thin packed layer stays; the walked line wears through it (r3: bare slabs)
                else if (surf == 3) wear = 0.75f;   // ploughed and driven
                else
                {
                    wear = trod[k];
                    // The shovel's windrow along shovelled paving: deeper snow on the lawn edge.
                    float near = 1e9f;
                    for (int dj = -2; dj <= 2; ++dj)
                        for (int di = -2; di <= 2; ++di)
                            if (G.In(i + di, j + dj) && surface[G.Idx(i + di, j + dj)] == 2)
                                near = std::min(near, std::hypot(static_cast<float>(di), static_cast<float>(dj)) / G.inv);
                    if (near < 0.6f) sh = std::max(sh, 0.5f * (1.0f - near / 0.6f));
                }
                if (carMark[k] == 2) wear = std::max(wear, 0.85f);
                if (inBlock[k])
                {
                    sh = ex = wear = 0.0f;   // never seen; matches the plinth texel so the foot filters cleanly
                    mt = 0.75f;
                }
                if (hump[k] != 0) wear = std::max(wear, 0.55f * Smooth(0.2f, 0.32f, humpH[k]));   // children keep a mound's top trodden
                float rel = SnowDepthFromCauses(sh, ex, mt, wear);
                rel = SnowDepthUnderCover(rel, cover[k]);
                if (carMark[k] == 1) rel = 0.0f;
                const float wind = 0.5f + 0.5f * sh - 0.5f * ex;
                mip0[k] = static_cast<uint32_t>(Unorm8(rel / kSnowGroundDepthScale)) | (static_cast<uint32_t>(Unorm8(wear)) << 8) |
                          (static_cast<uint32_t>(Unorm8(mt)) << 16) | (static_cast<uint32_t>(Unorm8(wind)) << 24);
            }
    });
    st.combineSeconds = std::chrono::duration<double>(Clock::now() - tc0).count();
    st.groundSeconds = groundS;

    // ---- the map and its box-filtered mips
    SceneGeometry::SnowGround& m = scene.snowGround;
    m.x0 = G.x0;
    m.z0 = G.z0;
    m.cellsPerM = G.inv;
    m.width = static_cast<uint32_t>(G.w);
    m.height = static_cast<uint32_t>(G.h);
    m.mips.clear();
    m.mips.push_back(std::move(mip0));
    uint32_t w = m.width, h = m.height;
    while (w > 1 || h > 1)
    {
        const uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
        const std::vector<uint32_t>& src = m.mips.back();
        std::vector<uint32_t> dst(static_cast<size_t>(nw) * nh);
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x)
            {
                uint32_t sum[4] = {0, 0, 0, 0}, n = 0;
                for (uint32_t dy = 0; dy < 2; ++dy)
                    for (uint32_t dx = 0; dx < 2; ++dx)
                    {
                        const uint32_t sx = std::min(w - 1, 2 * x + dx), sy = std::min(h - 1, 2 * y + dy);
                        const uint32_t p = src[static_cast<size_t>(sy) * w + sx];
                        for (int c = 0; c < 4; ++c) sum[c] += (p >> (8 * c)) & 255u;
                        ++n;
                    }
                uint32_t o = 0;
                for (int c = 0; c < 4; ++c) o |= ((sum[c] + n / 2) / n) << (8 * c);
                dst[static_cast<size_t>(y) * nw + x] = o;
            }
        m.mips.push_back(std::move(dst));
        w = nw;
        h = nh;
    }
    st.seconds = std::chrono::duration<double>(Clock::now() - t0).count();
    std::printf("[snow] ground map %dx%d (%.2f MB with mips), %zu ground verts (%.2f s), %zu tris rastered (%.2f s), wind %.2f s, combine %.2f s, "
                "%zu heating mains, %zu desire lines, cars %zu moved / %zu bare; %.2f s\n",
                G.w, G.h, static_cast<double>(N) * 4.0 * 4.0 / 3.0 / 1048576.0, st.groundVerts, st.groundSeconds, st.rasterTris, st.rasterSeconds,
                st.windSeconds, st.combineSeconds, st.heatingMains, st.desireLines, st.carsMoved, st.carsBare, st.seconds);
    return st;
}

SnowGroundSample SampleSnowGround(const SceneGeometry::SnowGround& map, float x, float z)
{
    SnowGroundSample out;
    if (map.mips.empty() || map.width == 0 || map.height == 0) return out;
    const float fx = (x - map.x0) * map.cellsPerM - 0.5f, fz = (z - map.z0) * map.cellsPerM - 0.5f;
    if (fx < -0.5f || fz < -0.5f || fx > static_cast<float>(map.width) - 0.5f || fz > static_cast<float>(map.height) - 0.5f) return out;
    const int i0 = static_cast<int>(std::floor(fx)), j0 = static_cast<int>(std::floor(fz));
    const float tx = fx - static_cast<float>(i0), tz = fz - static_cast<float>(j0);
    float ch[4] = {0, 0, 0, 0};
    for (int dj = 0; dj < 2; ++dj)
        for (int di = 0; di < 2; ++di)
        {
            const int i = std::clamp(i0 + di, 0, static_cast<int>(map.width) - 1), j = std::clamp(j0 + dj, 0, static_cast<int>(map.height) - 1);
            const uint32_t p = map.mips[0][static_cast<size_t>(j) * map.width + static_cast<size_t>(i)];
            const float wgt = (di ? tx : 1.0f - tx) * (dj ? tz : 1.0f - tz);
            for (int c = 0; c < 4; ++c) ch[c] += wgt * static_cast<float>((p >> (8 * c)) & 255u) / 255.0f;
        }
    out.relDepth = ch[0] * kSnowGroundDepthScale;
    out.wear = ch[1];
    out.melt = ch[2];
    out.wind = ch[3];
    return out;
}

} // namespace sw::geo

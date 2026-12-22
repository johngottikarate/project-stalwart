// treetest.cpp - console test for the courtyard trees (sw::geo::BuildTrees).
//
//   treetest [--out <dir>] [--cfg <scene.cfg>]   (--cfg: e.g. a stress copy with more trees)
//
// Loads data/scene.cfg (walking up from the exe), builds every [block.*] with the real BuildBlock to get
// BlockInfo, computes the site with ComputeSite, then runs BuildTrees into a fresh mesh and validates it:
// unit normals, winding (cross(b-a, c-a) . n > 0), no NaNs, index range, MAT_BARK only, trunks outside
// SiteBlocked(.., 1.5) / 2.5 m of footprints / 4 m of the playground and entrances, triangle budget.
// Writes 24-bit BMPs to <root>/build-trees/ (or --out):
//   trees_side.bmp     all trees, orthographic looking +Z (x right, y up), dark on a grey sky
//   trees_gallery.bmp  each tree on its own, side view (looking +Z), labelled by a kind-coloured bar
// The bark contract (src/shared/bark_shared.h) has its own checks, BarkChecks below: species codes round-trip, the scan wraps
// round every stem and runs along it, the relief's slope is the derivative of the relief, stems have the sides their
// radius needs, roots end under the ground without a spike, snow lies on the windward side, albedos are in range. Each
// check is also run on a planted mistake and must catch it.
//   trees_plan.bmp     top-down (x right, +Z up): footprints, verges, paths, entrances, playground, trees
// Exit code: 0 ok, 1 validation failure, 2 setup error.
//
// If ComputeSite / SiteBlocked are not linked yet (scenery.cpp unfinished), MSVC /alternatename
// fallbacks below supply a simple stand-in site and the tool says so.
#include "geometry/block_gen.h"
#include "geometry/scenery_parts.h"
#include "geometry/bark_relief.h"
#include "interfaces.h"
#include "shared/bark_shared.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace sw;
using namespace sw::geo;
namespace fs = std::filesystem;

namespace sw::geo {
std::vector<V3> PlaceTrees(const Config& cfg, const ScenerySite& site); // scenery_trees.cpp
}

// ------------------------------------------------------------------------------------------------
// Fallback site (only used when scenery.cpp is not in the link).
// ------------------------------------------------------------------------------------------------
static bool g_fallbackSite = false;
namespace sw::geo {
ScenerySite TreetestComputeSite(const Config& cfg, const std::vector<BlockInfo>& blocks);
bool TreetestSiteBlocked(const ScenerySite& site, float x, float z, float margin);

static Area AreaOf(const Xform& xf, V3 a, V3 b)
{
    V3 p0 = xf.Point(a), p1 = xf.Point(b);
    return {std::min(p0.x, p1.x), std::min(p0.z, p1.z), std::max(p0.x, p1.x), std::max(p0.z, p1.z)};
}

ScenerySite TreetestComputeSite(const Config& cfg, const std::vector<BlockInfo>& blocks)
{
    g_fallbackSite = true;
    ScenerySite s;
    float2 size = cfg.Vec2("scenery", "courtyard_size", {140, 160});
    float cz = 0;
    if (blocks.size() > 1) cz = 0.5f * (blocks[0].xf.t.z + blocks[1].xf.t.z);
    float cx = blocks.size() > 1 ? 0.5f * (blocks[0].xf.t.x + blocks[1].xf.t.x) : 0.0f;
    s.courtyard = {cx - size.x * 0.5f, cz - size.y * 0.5f, cx + size.x * 0.5f, cz + size.y * 0.5f};
    for (const BlockInfo& bi : blocks)
    {
        Footprint f;
        f.area = AreaOf(bi.xf, {-bi.length * 0.5f, 0, 0}, {bi.length * 0.5f, 0, bi.depth});
        f.courtyardDir = Normalize(bi.xf.Dir({0, 0, -1}));
        f.roofY = bi.roofY;
        s.footprints.push_back(f);
        s.verges.push_back(AreaOf(bi.xf, {-bi.length * 0.5f, 0, -6.0f}, {bi.length * 0.5f, 0, -0.6f}));
        for (float ex : bi.entranceX)
        {
            s.entrances.push_back(bi.xf.Point({ex, 0, 0}));
            s.paths.push_back(AreaOf(bi.xf, {ex - 1.0f, 0, -9.0f}, {ex + 1.0f, 0, 0}));
        }
        s.paths.push_back(AreaOf(bi.xf, {-bi.length * 0.5f - 4, 0, -12.0f}, {bi.length * 0.5f + 4, 0, -9.0f}));
    }
    float3 pg = cfg.Vec3("scenery", "playground", {-14, 0, -26});
    s.playground = {pg.x, pg.y, pg.z};
    return s;
}

bool TreetestSiteBlocked(const ScenerySite& site, float x, float z, float m)
{
    auto in = [&](const Area& a) { return x >= a.x0 - m && x <= a.x1 + m && z >= a.z0 - m && z <= a.z1 + m; };
    for (const Footprint& f : site.footprints)
        if (in(f.area)) return true;
    for (const Area& a : site.paths)
        if (in(a)) return true;
    return false;
}
} // namespace sw::geo
#pragma comment(linker, "/alternatename:?ComputeSite@geo@sw@@YA?AUScenerySite@12@AEBVConfig@2@AEBV?$vector@UBlockInfo@geo@sw@@V?$allocator@UBlockInfo@geo@sw@@@std@@@std@@@Z=?TreetestComputeSite@geo@sw@@YA?AUScenerySite@12@AEBVConfig@2@AEBV?$vector@UBlockInfo@geo@sw@@V?$allocator@UBlockInfo@geo@sw@@@std@@@std@@@Z")
#pragma comment(linker, "/alternatename:?SiteBlocked@geo@sw@@YA_NAEBUScenerySite@12@MMM@Z=?TreetestSiteBlocked@geo@sw@@YA_NAEBUScenerySite@12@MMM@Z")

namespace {

// ------------------------------------------------------------------------------------------------
// Image
// ------------------------------------------------------------------------------------------------
struct Image
{
    int w = 0, h = 0;
    std::vector<float> r, g, b;
    Image(int W, int H, float cr, float cg, float cb) : w(W), h(H), r(size_t(W) * H, cr), g(size_t(W) * H, cg), b(size_t(W) * H, cb) {}
    void Blend(int x, int y, float cr, float cg, float cb, float a)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
        size_t i = size_t(y) * w + x;
        r[i] += (cr - r[i]) * a;
        g[i] += (cg - g[i]) * a;
        b[i] += (cb - b[i]) * a;
    }
    void Rect(int x0, int y0, int x1, int y1, float cr, float cg, float cb, float a = 1)
    {
        for (int y = std::max(0, std::min(y0, y1)); y <= std::min(h - 1, std::max(y0, y1)); ++y)
            for (int x = std::max(0, std::min(x0, x1)); x <= std::min(w - 1, std::max(x0, x1)); ++x) Blend(x, y, cr, cg, cb, a);
    }
    bool Save(const fs::path& p) const
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, p.wstring().c_str(), L"wb") != 0 || !f) return false;
        int row = (w * 3 + 3) & ~3;
        uint32_t size = 54u + uint32_t(row) * uint32_t(h);
        uint8_t hd[54] = {'B', 'M'};
        auto put32 = [&](int o, uint32_t v) { std::memcpy(hd + o, &v, 4); };
        auto put16 = [&](int o, uint16_t v) { std::memcpy(hd + o, &v, 2); };
        put32(2, size);
        put32(10, 54);
        put32(14, 40);
        put32(18, uint32_t(w));
        put32(22, uint32_t(h));
        put16(26, 1);
        put16(28, 24);
        put32(34, uint32_t(row) * uint32_t(h));
        fwrite(hd, 1, 54, f);
        std::vector<uint8_t> line(size_t(row), 0);
        for (int y = h - 1; y >= 0; --y) // bottom-up
        {
            for (int x = 0; x < w; ++x)
            {
                size_t i = size_t(y) * w + x;
                auto c = [](float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
                line[size_t(x) * 3 + 0] = c(b[i]);
                line[size_t(x) * 3 + 1] = c(g[i]);
                line[size_t(x) * 3 + 2] = c(r[i]);
            }
            fwrite(line.data(), 1, line.size(), f);
        }
        fclose(f);
        return true;
    }
};

// Coverage rasteriser: 4x4 supersampled triangle coverage into a mask (no depth; silhouettes).
struct Coverage
{
    int w, h;
    static constexpr int S = 4;
    std::vector<uint8_t> m;
    Coverage(int W, int H) : w(W), h(H), m(size_t(W) * S * H * S, 0) {}
    void Tri(float ax, float ay, float bx, float by, float cx, float cy)
    {
        ax *= S; ay *= S; bx *= S; by *= S; cx *= S; cy *= S;
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (std::fabs(area) < 1e-9f) return;
        int W = w * S, H = h * S;
        int x0 = std::max(0, int(std::floor(std::min({ax, bx, cx}))));
        int x1 = std::min(W - 1, int(std::ceil(std::max({ax, bx, cx}))));
        int y0 = std::max(0, int(std::floor(std::min({ay, by, cy}))));
        int y1 = std::min(H - 1, int(std::ceil(std::max({ay, by, cy}))));
        float sg = area > 0 ? 1.0f : -1.0f;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                float px = x + 0.5f, py = y + 0.5f;
                float e0 = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * sg;
                float e1 = ((cx - bx) * (py - by) - (cy - by) * (px - bx)) * sg;
                float e2 = ((ax - cx) * (py - cy) - (ay - cy) * (px - cx)) * sg;
                if (e0 >= 0 && e1 >= 0 && e2 >= 0) m[size_t(y) * W + x] = 1;
            }
    }
    float At(int x, int y) const
    {
        int n = 0;
        for (int j = 0; j < S; ++j)
            for (int i = 0; i < S; ++i) n += m[size_t(y * S + j) * (w * S) + (x * S + i)];
        return float(n) / float(S * S);
    }
    void Composite(Image& img, float cr, float cg, float cb) const
    {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) img.Blend(x, y, cr, cg, cb, At(x, y));
    }
};


fs::path FindRoot()
{
    wchar_t buf[4096];
    DWORD n = GetModuleFileNameW(nullptr, buf, 4096);
    fs::path p = n ? fs::path(std::wstring(buf, n)).parent_path() : fs::current_path();
    for (int i = 0; i < 8 && !p.empty(); ++i)
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.parent_path()) break;
        p = p.parent_path();
    }
    fs::path c = fs::current_path();
    for (int i = 0; i < 8; ++i)
    {
        if (fs::exists(c / "data" / "scene.cfg")) return c;
        if (c == c.parent_path()) break;
        c = c.parent_path();
    }
    return {};
}

float AreaDist(const Area& a, float x, float z)
{
    float dx = std::max({a.x0 - x, 0.0f, x - a.x1});
    float dz = std::max({a.z0 - z, 0.0f, z - a.z1});
    return std::sqrt(dx * dx + dz * dz);
}

struct Failures
{
    int total = 0;
    void Add(const char* what, int& count, const char* fmt, ...)
    {
        ++total;
        if (count++ < 25)
        {
            std::printf("  FAIL %s: ", what);
            va_list ap;
            va_start(ap, fmt);
            std::vprintf(fmt, ap);
            va_end(ap);
            std::printf("\n");
        }
    }
};

// ------------------------------------------------------------------------------------------------
// Bark checks. Each returns how many violations it found and says what the first one was.
// ------------------------------------------------------------------------------------------------
constexpr size_t kTreeTriangles = 270000;   // all trees together
constexpr float kMaxFootAspect = 14.0f;     // longest edge over shortest height, triangles of the foot
constexpr float kMaxShearDeg = 13.0f;       // furrows against the stem's section
struct Found
{
    int n = 0;
    std::string first;
    void Add(const char* fmt, ...)
    {
        if (n++) return;
        char buf[256];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        first = buf;
    }
};
V3 P3(float3 v) { return {v.x, v.y, v.z}; }
// Species codes, the lattice each stem carries, and a seam that closes: turn 0 and turn 1 read the same texel.
Found CheckContract(const Mesh& m)
{
    Found f;
    std::map<float, int> speciesOf;
    for (size_t i = 0; i < m.vertices.size(); ++i)
    {
        const Vertex& v = m.vertices[i];
        const int code = static_cast<int>(v.panelSize.x + 0.5f);
        if (code <= BARK_STALK || code >= BARK_SPECIES || static_cast<float>(code) != v.panelSize.x)
        {
            f.Add("vertex %zu carries species %.3f", i, v.panelSize.x);
            continue;
        }
        const auto [it, fresh] = speciesOf.insert({v.seed, code});
        if (!fresh && it->second != code) f.Add("one tree with species %d and %d", it->second, code);
        if (!(v.panelSize.y > 0.001f) || !(v.panelPos.x > 0) || v.panelPos.y < 0 || v.panelPos.y > 1)
            f.Add("vertex %zu: reference radius %.4f, radius %.4f, pocket %.3f", i, v.panelSize.y, v.panelPos.x, v.panelPos.y);
        const float turn = v.uv.x / (2.0f * kPi * v.panelSize.y);
        if (turn < -1e-4f || turn > 1.0001f) f.Add("vertex %zu: turn %.4f", i, turn);
        const float4 want = BarkPickLattice(2.0f * kPi * v.panelSize.y);
        if (std::fabs(want.x - v.windowRect.x) + std::fabs(want.y - v.windowRect.y) > 0 || std::fabs(want.w / v.windowRect.w - 1) > 1e-3f)
            f.Add("vertex %zu: lattice (%.2f, %.2f) for a reference radius of %.3f m", i, v.windowRect.x, v.windowRect.y, v.panelSize.y);
        const float2 a = BarkScanUv(0, v.uv.y, v.windowRect, v.seed), b = BarkScanUv(1, v.uv.y, v.windowRect, v.seed);
        if (std::fabs(b.x - a.x - std::round(b.x - a.x)) + std::fabs(b.y - a.y - std::round(b.y - a.y)) > 1e-3f)
            f.Add("vertex %zu: the scan does not wrap round the stem", i);
    }
    return f;
}

// The furrows run along the stem and the shear stays small, for every girth a tree can have; and the shader's normal is
// the slope of the relief the geometry raises. grainDeg: the angle the check believes the scan's furrows have.
Found CheckGrain(float grainDeg)
{
    Found f;
    int samples = 0, off = 0;
    const float gs = std::sin(grainDeg * kPi / 180), gc = std::cos(grainDeg * kPi / 180);
    for (float r = 0.09f; r < 0.45f; r += 0.01f)
    {
        float shear = 0;
        const float4 l = BarkPickLattice(2 * kPi * r, &shear);
        const float2 a = BarkScanUv(0.3f, 1.0f, l, 0.25f), b = BarkScanUv(0.3f, 1.5f, l, 0.25f);
        const float across = ((b.x - a.x) * gc - (b.y - a.y) * gs) / std::hypot(b.x - a.x, b.y - a.y);
        if (std::fabs(across) > std::sin(1.5f * kPi / 180)) f.Add("radius %.2f: furrows %.1f degrees off the stem", r, std::asin(across) * 180 / kPi);
        if (std::fabs(shear) > kMaxShearDeg) f.Add("radius %.2f: scan sheared by %.1f degrees", r, shear);
        // central differences of the relief, on the stem and in the image
        auto H = [](float2 uv) { return BARK_SCAN_HEIGHT * BarkRelief(uv.x, uv.y); };
        for (int k = 0; k < 40; ++k)
        {
            const float turn = Hash01(k, 1), t = 3 * Hash01(k, 2), e = 1.0f / 4096;
            const float2 uv = BarkScanUv(turn, t, l, 0.25f);
            const float2 q{-(H({uv.x + e, uv.y}) - H({uv.x - e, uv.y})) / (2 * e), (H({uv.x, uv.y + e}) - H({uv.x, uv.y - e})) / (2 * e)};
            const float2 s = BarkSurfaceSlope(q, r, l);
            const float dx = e * l.w / 2, c = 2 * kPi * r;
            const float hx = -l.w * (H(BarkScanUv(turn + dx / c, t, l, 0.25f)) - H(BarkScanUv(turn - dx / c, t, l, 0.25f))) / (2 * dx);
            const float hy = -l.w * (H(BarkScanUv(turn, t + dx, l, 0.25f)) - H(BarkScanUv(turn, t - dx, l, 0.25f))) / (2 * dx);
            ++samples;
            if (std::fabs(s.x - hx) + std::fabs(s.y - hy) > 0.03f + 0.1f * (std::fabs(hx) + std::fabs(hy))) ++off;
        }
    }
    // The bilinear relief has a crease along every texel, where the two differences may straddle it differently.
    if (off * 20 > samples) f.Add("the shading slope differs from the relief's in %d of %d samples", off, samples);
    return f;
}

// No stem with fewer sides than its radius needs at that height.
Found CheckSides(const Mesh& m)
{
    Found f;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        for (int k = 0; k < 3; ++k)
        {
            const Vertex &a = m.vertices[m.indices[t + k]], &b = m.vertices[m.indices[t + (k + 1) % 3]];
            const float y = std::min(a.pos.y, b.pos.y), r = std::min({a.panelPos.x, b.panelPos.x, 1.35f * a.panelSize.y});   // a burl's radius is its age, not its size
            if (y < 1.0f && r > 0.6f) continue;   // root tips, under the ground's edge: CheckRoots
            const float span = std::fabs(a.uv.x / a.panelSize.y - b.uv.x / b.panelSize.y) / (2.0f * kPi);
            const float off = 0.5f * r * (1.0f - std::cos(kPi * span));
            // 1.25: the radius a ring was sized for is its mean, and stems are up to a tenth out of round
            if (off > 1.25f * BarkSagittaLimit(y)) f.Add("triangle %zu at %.1f m: radius %.3f m with %.1f sides, %.1f mm off round", t / 3, y, r, 1 / span, 1000 * off);
        }
    }
    return f;
}

// Trunks: the skin's lower edge is under the ground, and no triangle of the foot is a spike.
Found CheckRoots(const Mesh& m, float ground)
{
    Found f;
    std::map<std::array<int, 3>, int> weld;
    std::map<std::pair<int, int>, int> edges;
    std::vector<V3> pos;
    auto id = [&](V3 p) {
        const std::array<int, 3> k{int(std::lround(p.x * 5000)), int(std::lround(p.y * 5000)), int(std::lround(p.z * 5000))};
        const auto [it, fresh] = weld.insert({k, static_cast<int>(pos.size())});
        if (fresh) pos.push_back(p);
        return it->second;
    };
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        V3 p[3];
        for (int k = 0; k < 3; ++k) p[k] = P3(m.vertices[m.indices[t + k]].pos);
        if (std::min({p[0].y, p[1].y, p[2].y}) > ground + 0.6f) continue;
        const float e[3] = {Length(p[1] - p[0]), Length(p[2] - p[1]), Length(p[0] - p[2])};
        const float longest = std::max({e[0], e[1], e[2]}), area2 = Length(Cross(p[1] - p[0], p[2] - p[0]));
        if (longest * longest > kMaxFootAspect * area2)
            f.Add("spike at (%.2f, %.2f, %.2f): %.0f mm long, aspect %.0f", p[0].x, p[0].y, p[0].z, 1000 * longest, longest * longest / std::max(area2, 1e-9f));
        const int i[3] = {id(p[0]), id(p[1]), id(p[2])};
        for (int k = 0; k < 3; ++k) ++edges[std::minmax(i[k], i[(k + 1) % 3])];
    }
    int open = 0;
    for (const auto& [e, n] : edges)
    {
        const V3 a = pos[size_t(e.first)], b = pos[size_t(e.second)];
        if (n != 1 || std::max(a.y, b.y) > ground + 0.55f) continue;   // higher open edges are cut by the 0.6 m limit
        ++open;
        if (std::max(a.y, b.y) > ground - 0.08f) f.Add("the trunk's skin ends above ground at (%.2f, %.2f, %.2f)", a.x, a.y, a.z);
    }
    if (open == 0) f.Add("no open lower edge found: the check looks at nothing");
    return f;
}

// Snow on the trunks' upwind side and none on their lee. toX, toZ: where the wind blows to, from the site plan
// (a south-westerly), not from the constant under test.
Found CheckWind(const Mesh& m, float toX, float toZ, float amount)
{
    Found f;
    double sum[2] = {}, n[2] = {};
    for (const Vertex& v : m.vertices)
    {
        if (v.pos.y < 0.4f || v.pos.y > 2.5f || v.panelPos.x < 0.09f || std::fabs(v.normal.y) > 0.3f) continue;
        const float facing = -(v.normal.x * toX + v.normal.z * toZ);
        if (std::fabs(facing) < 0.8f) continue;
        const int side = facing > 0 ? 0 : 1;
        sum[side] += BarkSnowBand(v.normal, v.panelPos.x, v.pos.y, v.pos, v.seed, amount);
        ++n[side];
    }
    const double up = sum[0] / std::max(n[0], 1.0), lee = sum[1] / std::max(n[1], 1.0);
    if (n[0] < 200 || n[1] < 200) f.Add("too few trunk vertices (%.0f upwind, %.0f lee)", n[0], n[1]);
    if (up < 0.05 || up > 0.60) f.Add("windward level %.2f, expected a dusting (0.05-0.60)", up);
    if (lee > 0.005) f.Add("lee side level %.3f", lee);
    if (f.n == 0) std::printf("treetest: snow at %.2f: windward band level %.2f, lee %.3f\n", amount, up, lee);
    return f;
}

// The snow on standing stems is a dusting: at any height at most one arc, none beyond 55 degrees from the wind, 50-70 % cover in
// its core with the ridges bare, under half the length above 2 m, and one to four trees in fourteen nearly without it.
using Band = float (*)(float3, float, float, float3, float, float);
Found CheckBand(float amount, Band band)
{
    Found f;
    constexpr int N = 180, kTrees = 140;
    int high = 0, highOn = 0, low = 0, lowOn = 0, bare = 0;
    for (int tree = 0; tree < kTrees; ++tree)
    {
        const float r = 0.12f + 0.0015f * float(tree), seed = Hash01(tree, 77);
        float most = 0;
        for (float y = 0.1f; y < 5.0f; y += 0.1f)
        {
            bool on[N];
            int arcs = 0;
            float core = 0;
            for (int k = 0; k < N; ++k)
            {
                const float a = 2 * kPi * float(k) / N;   // from the side that faces the wind
                const float3 n{-(0.70711f * std::cos(a) - 0.70711f * std::sin(a)), 0, -(0.70711f * std::cos(a) + 0.70711f * std::sin(a))};
                const float b = band(n, r, y, {7.3f * float(tree) + r * n.x, y, -4.1f * float(tree) + r * n.z}, seed, amount);
                on[k] = b > 0.05f;
                core = std::max(core, b);
                if (on[k] && std::cos(a) < std::cos(55 * kPi / 180)) f.Add("snow %.0f degrees off the wind at %.1f m", 180 / kPi * std::acos(std::cos(a)), y);
            }
            for (int k = 0; k < N; ++k) arcs += on[k] && !on[(k + 1) % N];
            if (arcs > 1) f.Add("%d separate patches of snow round a stem at %.1f m", arcs, y);
            most = std::max(most, core);
            if (BarkSnowExposure(seed) < 0.5f) continue;
            if (y > 2) ++high, highOn += core > 0.3f;
            if (y < 0.4f) ++low, lowOn += core > 0.3f;
        }
        bare += most < 0.2f;
    }
    const double above = double(highOn) / high, foot = double(lowOn) / low;
    if (above > 0.5 || above < 0.15) f.Add("the band covers %.0f %% of the length above 2 m", 100 * above);
    if (foot < above + 0.2) f.Add("the foot holds no more snow than the stem: %.0f %% against %.0f %%", 100 * foot, 100 * above);
    if (bare * 14 < kTrees || bare * 14 > 4 * kTrees) f.Add("%d of %d trees are sheltered", bare, kTrees);
    double full = 0;
    for (uint8_t h : kBarkRelief) full += BarkSnowFill(1, float(h) / 255.0f);
    full /= double(std::size(kBarkRelief));
    if (full < 0.50 || full > 0.70) f.Add("cover in the band's core %.2f, expected 0.50-0.70", full);
    if (f.n == 0) std::printf("treetest: band core %.0f %% covered, %.0f %% of the length above 2 m, %.0f %% of the foot, %d of %d trees sheltered\n", 100 * full, 100 * above, 100 * foot, bare, kTrees);
    return f;
}
float SplashedSnow(float3 n, float, float, float3 p, float, float)   // round 2's: patches wherever the noise is high
{
    const float facing = RfSmooth(0.55f, 0.95f, -(n.x * SCENE_WIND_TO_X + n.z * SCENE_WIND_TO_Z));
    return RfSat(3 * facing) * RfSmooth(0.38f, 0.86f, 0.56f * facing + 1.3f * (BarkNoise(p.x * 5, p.y * 2.2f, p.z * 5) - 0.5f));
}
float Whitewash(float3 n, float, float, float3, float, float)   // round 3's: a full band from the foot to the crown
{
    return RfSmooth(0.70f, 1.0f, -(n.x * SCENE_WIND_TO_X + n.z * SCENE_WIND_TO_Z));
}

float Lum3(float3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }
// Every bark's albedo in its cited range; birch's white stem is [material.bark].
Found CheckAlbedo(const Config& cfg, bool whiteFoot = false)
{
    Found f;
    auto in = [&](const char* what, int s, float3 c, float lo, float hi) {
        const float l = Lum3(c);
        if (l < lo || l > hi) f.Add("%s, species %d: albedo %.3f outside %.2f..%.2f", what, s, l, lo, hi);
        if (std::min({c.x, c.y, c.z}) < 0.03f) f.Add("%s, species %d: a channel under 0.03", what, s);
    };
    const float3 white = cfg.Vec3("material.bark", "albedo", {0, 0, 0});
    in("birch stem", BARK_BIRCH, white, BARK_BIRCH_LO, BARK_BIRCH_HI);
    for (int s = BARK_STALK; s < BARK_SPECIES; ++s)
    {
        in("smooth limb", s, BarkSmoothAlbedo(s, false), BARK_SMOOTH_LO, BARK_SMOOTH_HI);
        in("twig", s, BarkSmoothAlbedo(s, true), BARK_SMOOTH_LO, BARK_SMOOTH_HI);
        if (s != BARK_STALK) in("furrowed bark", s, whiteFoot ? white : BarkFurrowAlbedo(s), BARK_FURROW_LO, BARK_FURROW_HI);
    }
    return f;
}

} // namespace

int main(int argc, char** argv)
{
    fs::path root = FindRoot();
    if (root.empty())
    {
        std::printf("treetest: data/scene.cfg not found above the exe or cwd\n");
        return 2;
    }
    fs::path outDir = root / "build-trees";
    fs::path cfgPath = root / "data" / "scene.cfg";
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) outDir = argv[++i];
        else if (std::strcmp(argv[i], "--cfg") == 0 && i + 1 < argc) cfgPath = argv[++i];
    }
    fs::create_directories(outDir);

    Config cfg;
    std::string err;
    if (!cfg.Load(cfgPath.string(), &err))
    {
        std::printf("treetest: cannot load scene.cfg: %s\n", err.c_str());
        return 2;
    }

    // Blocks (real generator) for BlockInfo; their geometry is thrown away.
    std::vector<BlockInfo> blocks;
    {
        SceneGeometry tmp;
        MeshBuilder bb(tmp.mesh);
        std::vector<std::string> secs = cfg.SectionsWithPrefix("block.");
        std::stable_partition(secs.begin(), secs.end(), [](const std::string& s) { return s == "block.main"; });
        for (size_t i = 0; i < secs.size(); ++i)
            blocks.push_back(BuildBlock(cfg, secs[i], secs[i] == "block.main", bb, tmp));
    }
    ScenerySite site = ComputeSite(cfg, blocks);
    std::printf("treetest: %zu blocks, site: %zu footprints, %zu verges, %zu paths, %zu entrances%s\n", blocks.size(),
                site.footprints.size(), site.verges.size(), site.paths.size(), site.entrances.size(),
                g_fallbackSite ? "  [FALLBACK site: scenery.cpp not linked]" : "");

    SceneGeometry scene;
    MeshBuilder b(scene.mesh);
    BuildTrees(cfg, site, b, scene);
    const Mesh& m = scene.mesh;
    const size_t tris = m.indices.size() / 3;
    std::vector<V3> spots = PlaceTrees(cfg, site);
    std::printf("treetest: %zu trees, %zu vertices, %zu triangles\n", spots.size(), m.vertices.size(), tris);

    Failures F;
    int cIdx = 0, cNan = 0, cNorm = 0, cWind = 0, cMat = 0, cPlace = 0, cCount = 0, cStray = 0, cHeight = 0, cBuild = 0;
    if (int(spots.size()) != cfg.Int("scenery", "trees", 14))
        F.Add("count", cCount, "placed %zu trees, [scenery] trees = %d", spots.size(), cfg.Int("scenery", "trees", 14));
    if (m.indices.size() % 3) F.Add("indices", cIdx, "index count %zu not a multiple of 3", m.indices.size());
    for (size_t i = 0; i < m.vertices.size(); ++i)
    {
        const Vertex& v = m.vertices[i];
        const float* f = &v.pos.x;
        bool bad = false;
        for (int k = 0; k < 3; ++k) bad |= !std::isfinite(f[k]) || !std::isfinite((&v.normal.x)[k]) ||
                                         !std::isfinite((&v.tangent.x)[k]) || !std::isfinite((&v.bitangent.x)[k]);
        bad |= !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y) || !std::isfinite(v.seed);
        if (bad) F.Add("nan", cNan, "vertex %zu", i);
        float nl = std::sqrt(v.normal.x * v.normal.x + v.normal.y * v.normal.y + v.normal.z * v.normal.z);
        if (std::fabs(nl - 1.0f) > 1e-3f) F.Add("normal", cNorm, "vertex %zu |n| = %f", i, nl);
        if (v.material != MAT_BARK) F.Add("material", cMat, "vertex %zu material %u", i, v.material);
        if (v.seed < 0 || v.seed > 1) F.Add("material", cMat, "vertex %zu seed %f", i, v.seed);
        for (const Footprint& fp : site.footprints)
            if (v.pos.y < fp.roofY && v.pos.x > fp.area.x0 && v.pos.x < fp.area.x1 && v.pos.z > fp.area.z0 && v.pos.z < fp.area.z1)
                F.Add("in-building", cBuild, "vertex %zu at (%.2f, %.2f, %.2f) inside a footprint", i, v.pos.x, v.pos.y, v.pos.z);
        if (v.pos.y < 0.4f)
        {
            float best = 1e30f;
            for (const V3& s : spots) best = std::min(best, std::hypot(v.pos.x - s.x, v.pos.z - s.z));
            if (best > 1.6f) F.Add("stray", cStray, "low vertex %zu at (%.2f, %.2f, %.2f) %.2f m from any trunk", i, v.pos.x, v.pos.y, v.pos.z, best);
        }
    }
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        uint32_t ia = m.indices[t], ib = m.indices[t + 1], ic = m.indices[t + 2];
        if (ia >= m.vertices.size() || ib >= m.vertices.size() || ic >= m.vertices.size())
        {
            F.Add("indices", cIdx, "triangle %zu out of range", t / 3);
            continue;
        }
        const Vertex &A = m.vertices[ia], &B = m.vertices[ib], &C = m.vertices[ic];
        V3 a{A.pos.x, A.pos.y, A.pos.z}, bp{B.pos.x, B.pos.y, B.pos.z}, c{C.pos.x, C.pos.y, C.pos.z};
        V3 n = Normalize(Cross(bp - a, c - a));   // the vertex normal that agrees least with the face
        for (const Vertex* v : {&A, &B, &C})
            if (Dot(P3(v->normal), Cross(bp - a, c - a)) < Dot(n, Cross(bp - a, c - a))) n = P3(v->normal);
        if (!(Dot(Cross(bp - a, c - a), n) > 0)) F.Add("winding", cWind, "triangle %zu at (%.2f %.2f %.2f) r %.3f ref %.3f pocket %.2f cos %.2f", t / 3, a.x, a.y, a.z, A.panelPos.x, A.panelSize.y, A.panelPos.y, Dot(Normalize(Cross(bp - a, c - a)), n));
    }
    for (const V3& s : spots)
    {
        if (SiteBlocked(site, s.x, s.z, 1.5f)) F.Add("placement", cPlace, "trunk (%.1f, %.1f) in a blocked area", s.x, s.z);
        for (const Footprint& f : site.footprints)
            if (AreaDist(f.area, s.x, s.z) < 2.5f) F.Add("placement", cPlace, "trunk (%.1f, %.1f) within 2.5 m of a footprint", s.x, s.z);
        if (std::hypot(s.x - site.playground.x, s.z - site.playground.z) < 4.0f)
            F.Add("placement", cPlace, "trunk (%.1f, %.1f) within 4 m of the playground", s.x, s.z);
        for (const V3& e : site.entrances)
            if (std::hypot(s.x - e.x, s.z - e.z) < 4.0f) F.Add("placement", cPlace, "trunk (%.1f, %.1f) within 4 m of an entrance", s.x, s.z);
    }

    // ---------------- the bark contract, and one planted mistake per rule ----------------
    {
        int cBark = 0, caught = 0, planted = 0;
        const float amount = cfg.Num("weather", "snow", 0.0f);
        auto good = [&](const char* what, const Found& f) {
            if (f.n) F.Add(what, cBark, "%d times, first: %s", f.n, f.first.c_str());
        };
        auto bad = [&](const char* what, const Found& f) {
            ++planted;
            if (f.n) ++caught;
            else F.Add("planted mistake missed", cBark, "%s", what);
        };
        auto budget = [](size_t n) { Found f; if (n > kTreeTriangles) f.Add("%zu triangles over %zu", n, kTreeTriangles); return f; };
        good("contract", CheckContract(m));
        good("grain", CheckGrain(BARK_GRAIN_DEG));
        good("sides", CheckSides(m));
        good("roots", CheckRoots(m, site.groundY));
        good("budget", budget(tris));
        good("windward", CheckWind(m, 0.70711f, 0.70711f, amount));
        good("one band", CheckBand(amount, BarkSnowBand));
        good("albedo", CheckAlbedo(cfg));
        int kinds[BARK_SPECIES] = {};
        std::map<float, int> trees;
        for (const Vertex& v : m.vertices) trees[v.seed] = static_cast<int>(v.panelSize.x);
        for (const auto& [seed, code] : trees) ++kinds[code];
        std::printf("treetest: %d birch, %d linden, %d poplar, %d pollard\n", kinds[BARK_BIRCH], kinds[BARK_LINDEN], kinds[BARK_POPLAR], kinds[BARK_POLLARD]);
        int sheltered = 0;
        for (const auto& [seed, code] : trees) sheltered += BarkSnowExposure(seed) < 0.5f;
        std::printf("treetest: %d of %zu trees stand sheltered from the wind\n", sheltered, trees.size());
        if (sheltered < 1 || sheltered > 3) F.Add("sheltered", cBark, "%d trees are sheltered, one to three wanted", sheltered);
        if (kinds[BARK_POLLARD] != cfg.Int("scenery", "tree_pollards", 2)) F.Add("contract", cBark, "%d trees carry the pollard code", kinds[BARK_POLLARD]);

        Mesh w = m;
        for (Vertex& v : w.vertices) if (v.seed == m.vertices[0].seed) v.panelSize.x = 0;                  // a tree without its species
        bad("species lost", CheckContract(w));
        w = m;
        for (Vertex& v : w.vertices) v.windowRect.y += 0.3f;                                                // a turn that is not a tile vector
        bad("seam open", CheckContract(w));
        bad("scan not turned", CheckGrain(0));
        w.vertices.clear();                                                                                 // main's eight-sided trunk
        w.indices.clear();
        for (int k = 0; k < 8; ++k)
            for (int j = 0; j < 3; ++j)
            {
                Vertex v = m.vertices[0];
                const float a = 2 * kPi * float(k + (j == 1)) / 8;
                v.pos = {0.33f * std::cos(a), j == 2 ? 1.9f : 1.5f, 0.33f * std::sin(a)};
                v.panelPos.x = v.panelSize.y = 0.33f;
                v.uv.x = 0.33f * a;
                w.indices.push_back(static_cast<uint32_t>(w.vertices.size()));
                w.vertices.push_back(v);
            }
        bad("eight sides", CheckSides(w));
        w = m;
        for (Vertex& v : w.vertices) v.pos.y += 0.25f;                                                      // roots standing on the ground
        bad("roots in the air", CheckRoots(w, site.groundY));
        w = m;
        for (size_t i = 0; i < w.vertices.size(); ++i)
            if (std::fabs(w.vertices[i].pos.y) < 0.05f) { w.vertices[i].pos.x += 0.8f; break; }              // one spike
        bad("spike", CheckRoots(w, site.groundY));
        bad("budget", budget(kTreeTriangles + 1));
        bad("wind reversed", CheckWind(m, -0.70711f, -0.70711f, amount));
        bad("splashed snow", CheckBand(amount, SplashedSnow));
        bad("whitewash", CheckBand(amount, Whitewash));
        bad("white foot", CheckAlbedo(cfg, true));
        std::printf("treetest: %d of %d planted mistakes caught\n", caught, planted);
    }

    // Per-tree stats: every tree has its own b.seed; a seed's first vertex is its trunk base, so
    // map each seed to the nearest trunk and give its triangles to that tree.
    std::vector<int> owner(tris, -1);
    std::vector<std::pair<float, int>> seedOwner;
    auto ownerOf = [&](const Vertex& v) {
        for (auto& so : seedOwner)
            if (so.first == v.seed) return so.second;
        int best = -1;
        float bd = 1e30f;
        for (size_t s = 0; s < spots.size(); ++s)
        {
            float d = std::hypot(v.pos.x - spots[s].x, v.pos.z - spots[s].z);
            if (d < bd) { bd = d; best = int(s); }
        }
        seedOwner.push_back({v.seed, best});
        return best;
    };
    for (const Vertex& v : m.vertices) ownerOf(v);
    std::vector<size_t> perTris(spots.size(), 0);
    std::vector<float> perH(spots.size(), 0), perW(spots.size(), 0);
    for (size_t t = 0; t < tris; ++t)
    {
        const Vertex& A = m.vertices[m.indices[t * 3]];
        int best = ownerOf(A);
        float bd = best >= 0 ? std::hypot(A.pos.x - spots[size_t(best)].x, A.pos.z - spots[size_t(best)].z) : 0.0f;
        owner[t] = best;
        if (best >= 0)
        {
            perTris[size_t(best)]++;
            perH[size_t(best)] = std::max(perH[size_t(best)], A.pos.y);
            perW[size_t(best)] = std::max(perW[size_t(best)], bd);
        }
    }
    for (size_t s = 0; s < spots.size(); ++s)
    {
        std::printf("  tree %2zu at (%6.1f, %6.1f): height %5.1f m, crown radius %4.1f m, %6zu tris\n", s, spots[s].x, spots[s].z,
                    perH[s], perW[s], perTris[s]);
        if (perH[s] < 5.0f || perH[s] > 17.5f) F.Add("height", cHeight, "tree %zu height %.1f", s, perH[s]);
    }

    // ---------------- previews ----------------
    const float grey[3] = {0.62f, 0.64f, 0.67f};
    const float ink[3] = {0.08f, 0.08f, 0.09f};
    // Side view, all trees, looking +Z: x right, y up.
    {
        float xmin = 1e30f, xmax = -1e30f;
        for (const Vertex& v : m.vertices) { xmin = std::min(xmin, v.pos.x); xmax = std::max(xmax, v.pos.x); }
        if (m.vertices.empty()) { xmin = -10; xmax = 10; }
        xmin -= 2; xmax += 2;
        const float ppm = 14.0f, ytop = 19.0f, ybot = -1.0f;
        int W = int((xmax - xmin) * ppm), H = int((ytop - ybot) * ppm);
        Image img(W, H, grey[0], grey[1], grey[2]);
        Coverage cov(W, H);
        for (size_t t = 0; t < tris; ++t)
        {
            auto P = [&](uint32_t i, float& x, float& y) { const Vertex& v = m.vertices[i]; x = (v.pos.x - xmin) * ppm; y = (ytop - v.pos.y) * ppm; };
            float ax, ay, bx, by, cx, cy;
            P(m.indices[t * 3], ax, ay); P(m.indices[t * 3 + 1], bx, by); P(m.indices[t * 3 + 2], cx, cy);
            cov.Tri(ax, ay, bx, by, cx, cy);
        }
        img.Rect(0, int(ytop * ppm), W - 1, H - 1, 0.35f, 0.34f, 0.33f);
        cov.Composite(img, ink[0], ink[1], ink[2]);
        for (int k = 0; k <= 18; k += 2) img.Rect(0, int((ytop - float(k)) * ppm), 6, int((ytop - float(k)) * ppm), 0.8f, 0.2f, 0.2f);
        img.Save(outDir / "trees_side.bmp");
    }
    // Gallery: each tree alone, side view.
    {
        const float ppm = 16.0f, cellW = 18.0f, cellH = 18.5f;
        int cols = std::min<int>(7, std::max<int>(1, int(spots.size())));
        int rows = (int(spots.size()) + cols - 1) / cols;
        int CW = int(cellW * ppm), CH = int(cellH * ppm);
        int W = CW * cols, H = CH * std::max(1, rows);
        Image img(W, H, grey[0], grey[1], grey[2]);
        Coverage cov(W, H);
        for (size_t t = 0; t < tris; ++t)
        {
            int s = owner[t];
            if (s < 0) continue;
            float ox = float(s % cols) * CW + CW * 0.5f, oy = float(s / cols) * CH + CH - 0.5f * ppm;
            auto P = [&](uint32_t i, float& x, float& y) {
                const Vertex& v = m.vertices[i];
                x = ox + (v.pos.x - spots[size_t(s)].x) * ppm;
                y = oy - v.pos.y * ppm;
            };
            float ax, ay, bx, by, cx, cy;
            P(m.indices[t * 3], ax, ay); P(m.indices[t * 3 + 1], bx, by); P(m.indices[t * 3 + 2], cx, cy);
            cov.Tri(ax, ay, bx, by, cx, cy);
        }
        for (int r = 0; r < rows; ++r) img.Rect(0, r * CH + CH - int(0.5f * ppm), W - 1, r * CH + CH - 1, 0.35f, 0.34f, 0.33f);
        cov.Composite(img, ink[0], ink[1], ink[2]);
        for (int c = 1; c < cols; ++c) img.Rect(c * CW, 0, c * CW, H - 1, 0.5f, 0.5f, 0.55f);
        for (int r = 1; r < rows; ++r) img.Rect(0, r * CH, W - 1, r * CH, 0.5f, 0.5f, 0.55f);
        img.Save(outDir / "trees_gallery.bmp");
    }
    // Plan: x right, +Z up.
    {
        const Area& cy = site.courtyard;
        float x0 = std::min(cy.x0, -80.0f) - 5, x1 = std::max(cy.x1, 80.0f) + 5;
        float z0 = std::min(cy.z0, -90.0f) - 5, z1 = std::max(cy.z1, 110.0f) + 5;
        const float ppm = 5.0f;
        int W = int((x1 - x0) * ppm), H = int((z1 - z0) * ppm);
        Image img(W, H, 0.55f, 0.55f, 0.56f);
        auto PX = [&](float x) { return int((x - x0) * ppm); };
        auto PZ = [&](float z) { return int((z1 - z) * ppm); };
        auto AreaR = [&](const Area& a, float r, float g, float bl, float al) { img.Rect(PX(a.x0), PZ(a.z1), PX(a.x1), PZ(a.z0), r, g, bl, al); };
        AreaR(cy, 0.42f, 0.42f, 0.44f, 1);
        for (const Area& a : site.verges) AreaR(a, 0.45f, 0.38f, 0.28f, 1);
        for (const Area& a : site.paths) AreaR(a, 0.75f, 0.75f, 0.7f, 1);
        for (const Footprint& f : site.footprints) AreaR(f.area, 0.25f, 0.3f, 0.45f, 1);
        Coverage cov(W, H);
        for (size_t t = 0; t < tris; ++t)
        {
            auto P = [&](uint32_t i, float& x, float& y) { const Vertex& v = m.vertices[i]; x = (v.pos.x - x0) * ppm; y = (z1 - v.pos.z) * ppm; };
            float ax, ay, bx, by, cx, cy2;
            P(m.indices[t * 3], ax, ay); P(m.indices[t * 3 + 1], bx, by); P(m.indices[t * 3 + 2], cx, cy2);
            cov.Tri(ax, ay, bx, by, cx, cy2);
        }
        cov.Composite(img, 0.05f, 0.12f, 0.05f);
        for (const V3& e : site.entrances) img.Rect(PX(e.x) - 3, PZ(e.z) - 3, PX(e.x) + 3, PZ(e.z) + 3, 1.0f, 0.85f, 0.2f);
        img.Rect(PX(site.playground.x) - 5, PZ(site.playground.z) - 5, PX(site.playground.x) + 5, PZ(site.playground.z) + 5, 0.9f, 0.2f, 0.9f);
        for (const V3& s : spots) img.Rect(PX(s.x) - 2, PZ(s.z) - 2, PX(s.x) + 2, PZ(s.z) + 2, 0.9f, 0.1f, 0.1f);
        img.Save(outDir / "trees_plan.bmp");
    }
    std::printf("treetest: previews in %s\n", outDir.string().c_str());
    if (F.total)
    {
        std::printf("treetest: FAILED (%d problems)\n", F.total);
        return 1;
    }
    std::printf("treetest: OK\n");
    return 0;
}

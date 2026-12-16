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
//   trees_plan.bmp     top-down (x right, +Z up): footprints, verges, paths, entrances, playground, trees
// Exit code: 0 ok, 1 validation failure, 2 setup error.
//
// If ComputeSite / SiteBlocked are not linked yet (scenery.cpp unfinished), MSVC /alternatename
// fallbacks below supply a simple stand-in site and the tool says so.
#include "geometry/block_gen.h"
#include "geometry/scenery_parts.h"
#include "interfaces.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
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
        if (count++ < 5)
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
    int cIdx = 0, cNan = 0, cNorm = 0, cWind = 0, cMat = 0, cPlace = 0, cBudget = 0, cCount = 0, cStray = 0, cHeight = 0, cBuild = 0;
    if (int(spots.size()) != cfg.Int("scenery", "trees", 14))
        F.Add("count", cCount, "placed %zu trees, [scenery] trees = %d", spots.size(), cfg.Int("scenery", "trees", 14));
    if (tris >= 250000) F.Add("budget", cBudget, "%zu triangles >= 250000", tris);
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
        V3 n{A.normal.x, A.normal.y, A.normal.z};
        if (!(Dot(Cross(bp - a, c - a), n) > 0)) F.Add("winding", cWind, "triangle %zu", t / 3);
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

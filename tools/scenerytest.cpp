// scenerytest.cpp - validates geo::BuildScenery against the real blocks and writes a top-down preview.
//   scenerytest [out.bmp]       (default build-scenery/scenery_top.bmp next to the project root)
// Loads data/scene.cfg (walking up from the exe and the working directory), builds every [block.*] with
// geo::BuildBlock, then BuildScenery on the same builder. Checks only what BuildScenery appended:
// unit normals / tangents, tangent perpendicular to the normal, winding vs every vertex normal, index range,
// degenerate triangles, NaNs, no scenery vertex inside a footprint, markers, lamps and flicker channels,
// per-material triangle counts and the tree triangle budget. Exit code 0 ok, 1 failures, 2 setup error.
//
// If scenery_trees.cpp / scenery_props.cpp are not on disk yet, SCENERYTEST_STANDINS stand-ins are compiled
// here (and the tree / prop checks are reported as skipped).
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery.h"
#include "geometry/scenery_parts.h"
#include "interfaces.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#if !__has_include("geometry/scenery_trees.cpp")
#define SCENERYTEST_STANDINS
#define SCENERYTEST_NO_TREES
#endif
#if !__has_include("geometry/scenery_props.cpp")
#ifndef SCENERYTEST_STANDINS
#define SCENERYTEST_STANDINS
#endif
#define SCENERYTEST_NO_PROPS
#endif

#ifdef SCENERYTEST_STANDINS
namespace sw::geo {
#ifdef SCENERYTEST_NO_TREES
void BuildTrees(const Config&, const ScenerySite&, MeshBuilder&, SceneGeometry&) {}
#endif
#ifdef SCENERYTEST_NO_PROPS
void BuildProps(const Config&, const ScenerySite&, MeshBuilder&, SceneGeometry&) {}
#endif
} // namespace sw::geo
#endif

namespace fs = std::filesystem;
using namespace sw;
using geo::V3;

namespace {

int g_fail = 0;
void Fail(const char* what, size_t count, const std::string& example)
{
    if (!count) return;
    ++g_fail;
    std::printf("  FAIL %-22s %zu  (e.g. %s)\n", what, count, example.c_str());
}

V3 P(const float3& f) { return {f.x, f.y, f.z}; }
std::string Fmt(V3 p)
{
    char buf[96];
    std::snprintf(buf, sizeof(buf), "(%.2f, %.2f, %.2f)", p.x, p.y, p.z);
    return buf;
}
bool Finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

const char* kMat[MAT_COUNT] = {"panel", "concrete", "sealant", "glass", "frame", "rust_metal", "roof", "asphalt", "bark", "lamp", "dirt"};

struct RGB { float r, g, b; };
RGB MatColour(uint32_t m)
{
    switch (m)
    {
    case MAT_PANEL: return {0.72f, 0.70f, 0.66f};
    case MAT_CONCRETE: return {0.85f, 0.84f, 0.80f};
    case MAT_SEALANT: return {0.1f, 0.1f, 0.1f};
    case MAT_GLASS: return {0.2f, 0.3f, 0.4f};
    case MAT_FRAME: return {0.55f, 0.42f, 0.28f};
    case MAT_RUST_METAL: return {0.75f, 0.35f, 0.12f};
    case MAT_ROOF: return {0.25f, 0.25f, 0.27f};
    case MAT_ASPHALT: return {0.30f, 0.30f, 0.32f};
    case MAT_BARK: return {0.12f, 0.35f, 0.10f}; // green in the preview so trees stand out
    case MAT_LAMP: return {1.0f, 0.9f, 0.3f};
    case MAT_DIRT: return {0.45f, 0.34f, 0.22f};
    default: return {1, 0, 1};
    }
}

bool WriteBmp(const fs::path& path, int w, int h, const std::vector<RGB>& px)
{
    const int row = (w * 3 + 3) & ~3;
    const uint32_t dataSize = static_cast<uint32_t>(row * h), fileSize = 54 + dataSize;
    unsigned char hdr[54] = {'B', 'M'};
    auto put32 = [&](int off, uint32_t v) {
        for (int i = 0; i < 4; ++i) hdr[off + i] = static_cast<unsigned char>(v >> (8 * i));
    };
    put32(2, fileSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<uint32_t>(w));
    put32(22, static_cast<uint32_t>(h));
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, dataSize);
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(hdr), 54);
    std::vector<unsigned char> line(static_cast<size_t>(row), 0);
    for (int y = h - 1; y >= 0; --y) // bottom-up
    {
        for (int x = 0; x < w; ++x)
        {
            const RGB& c = px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            auto q = [](float v) { return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            line[static_cast<size_t>(x) * 3 + 0] = q(c.b);
            line[static_cast<size_t>(x) * 3 + 1] = q(c.g);
            line[static_cast<size_t>(x) * 3 + 2] = q(c.r);
        }
        f.write(reinterpret_cast<const char*>(line.data()), row);
    }
    return static_cast<bool>(f);
}

// Top-down orthographic preview: +X right, +Z up the image; the highest surface wins.
void Preview(const SceneGeometry& g, const fs::path& out, float x0, float z0, float x1, float z1, float ppm)
{
    const int W = static_cast<int>((x1 - x0) * ppm), H = static_cast<int>((z1 - z0) * ppm);
    std::vector<RGB> img(static_cast<size_t>(W) * static_cast<size_t>(H), RGB{0.05f, 0.05f, 0.08f});
    std::vector<float> depth(img.size(), -1e30f);
    const V3 L = geo::Normalize({-0.4f, 1.0f, 0.3f});
    const auto& v = g.mesh.vertices;
    const auto& ix = g.mesh.indices;
    for (size_t t = 0; t + 2 < ix.size(); t += 3)
    {
        V3 a = P(v[ix[t]].pos), b = P(v[ix[t + 1]].pos), c = P(v[ix[t + 2]].pos);
        V3 n = geo::Normalize(geo::Cross(b - a, c - a));
        if (n.y < 0) continue; // seen from above: front faces only
        RGB base = MatColour(v[ix[t]].material);
        float s = 0.35f + 0.65f * std::max(0.0f, geo::Dot(n, L));
        auto toPx = [&](V3 p) { return std::pair<float, float>{(p.x - x0) * ppm, (z1 - p.z) * ppm}; };
        auto [ax, ay] = toPx(a);
        auto [bx, by] = toPx(b);
        auto [cx, cy] = toPx(c);
        int minX = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
        int maxX = std::min(W - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
        int minY = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
        int maxY = std::min(H - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (std::fabs(area) < 1e-9f) continue;
        const bool thin = std::fabs(area) < 0.5f; // sub-pixel triangle (twigs): splat its centroid
        if (thin)
        {
            int px = static_cast<int>((ax + bx + cx) / 3), py = static_cast<int>((ay + by + cy) / 3);
            if (px < 0 || py < 0 || px >= W || py >= H) continue;
            float d = (a.y + b.y + c.y) / 3;
            size_t k = static_cast<size_t>(py) * static_cast<size_t>(W) + static_cast<size_t>(px);
            if (d > depth[k]) depth[k] = d, img[k] = {base.r * s, base.g * s, base.b * s};
            continue;
        }
        for (int y = minY; y <= maxY; ++y)
            for (int x = minX; x <= maxX; ++x)
            {
                float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
                float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
                float w2 = 1 - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float d = w0 * a.y + w1 * b.y + w2 * c.y;
                size_t k = static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x);
                if (d > depth[k])
                {
                    depth[k] = d;
                    // Height tint: tall things brighter so blocks and trees read against the ground.
                    float hb = 1.0f + std::min(d, 30.0f) * 0.01f;
                    img[k] = {base.r * s * hb, base.g * s * hb, base.b * s * hb};
                }
            }
    }
    auto dot = [&](float wx, float wz, float r, RGB c, bool ring) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                float dx = (static_cast<float>(x) + 0.5f) / ppm + x0 - wx, dz = z1 - (static_cast<float>(y) + 0.5f) / ppm - wz;
                float d = std::sqrt(dx * dx + dz * dz);
                if (ring ? std::fabs(d - r) < 0.6f / ppm * 1.5f : d < r)
                    img[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] = c;
            }
    };
    for (const PointLight& l : g.lights)
        if (l.range > 10) // street lamps only
        {
            dot(l.pos.x, l.pos.z, 8.0f, {0.9f, 0.6f, 0.2f}, true);
            dot(l.pos.x, l.pos.z, 0.8f, l.flickerChannel == 1.0f ? RGB{1, 0.2f, 1} : RGB{1, 0.85f, 0.3f}, false);
        }
    for (const auto& m : g.markers)
        if (m.name == "playground" || m.name == "block_center") dot(m.pos.x, m.pos.z, 1.0f, {1, 0.1f, 0.1f}, false);
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (WriteBmp(out, W, H, img))
        std::printf("preview: %s (%d x %d, %.0f px/m, x %.0f..%.0f, z %.0f..%.0f)\n", out.string().c_str(), W, H, ppm, x0, x1, z0, z1);
    else
    {
        std::printf("  FAIL could not write %s\n", out.string().c_str());
        ++g_fail;
    }
}

fs::path FindRoot(const char* argv0)
{
    std::vector<fs::path> starts;
    std::error_code ec;
    starts.push_back(fs::absolute(fs::path(argv0), ec).parent_path());
    starts.push_back(fs::current_path(ec));
    for (fs::path p : starts)
        for (int i = 0; i < 8 && !p.empty(); ++i, p = p.parent_path())
        {
            if (fs::exists(p / "data" / "scene.cfg", ec)) return p;
            if (p == p.parent_path()) break;
        }
    return {};
}

} // namespace

int main(int argc, char** argv)
{
    const fs::path root = FindRoot(argv[0]);
    if (root.empty())
    {
        std::printf("scenerytest: data/scene.cfg not found\n");
        return 2;
    }
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("scenerytest: config error: %s\n", err.c_str());
        return 2;
    }
#ifdef SCENERYTEST_STANDINS
    std::printf("NOTE: stand-ins compiled for%s%s (checks for them skipped)\n",
#ifdef SCENERYTEST_NO_TREES
                " BuildTrees",
#else
                "",
#endif
#ifdef SCENERYTEST_NO_PROPS
                " BuildProps"
#else
                ""
#endif
    );
#endif

    SceneGeometry scene;
    geo::MeshBuilder b(scene.mesh);
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (size_t i = 0; i < sections.size(); ++i)
        blocks.push_back(geo::BuildBlock(cfg, sections[i], sections[i] == "block.main", b, scene));
    if (blocks.empty())
    {
        std::printf("scenerytest: no [block.*] sections\n");
        return 2;
    }
    const size_t v0 = scene.mesh.vertices.size(), i0 = scene.mesh.indices.size(), l0 = scene.lights.size(),
                 m0 = scene.markers.size();
    geo::BuildScenery(cfg, blocks, b, scene);
    const auto& V = scene.mesh.vertices;
    const auto& I = scene.mesh.indices;
    const size_t nv = V.size();
    std::printf("blocks: %zu verts, %zu tris; scenery: %zu verts, %zu tris, %zu lights, %zu markers\n", v0, i0 / 3, nv - v0,
                (I.size() - i0) / 3, scene.lights.size() - l0, scene.markers.size() - m0);

    std::printf("\nChecks (scenery only)\n");
    // ---- vertices
    size_t nNan = 0, nNorm = 0, nTan = 0, nBit = 0, nPerp = 0, nInside = 0, nExtra = 0;
    std::string eNan, eNorm, eTan, eBit, ePerp, eInside, eExtra;
    for (size_t i = v0; i < nv; ++i)
    {
        const Vertex& v = V[i];
        V3 p = P(v.pos), n = P(v.normal), t = P(v.tangent), bt = P(v.bitangent);
        if (!Finite(p) || !Finite(n) || !Finite(t) || !Finite(bt) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y) ||
            !std::isfinite(v.extra.x) || !std::isfinite(v.seed))
        {
            if (!nNan++) eNan = Fmt(p);
            continue;
        }
        if (std::fabs(geo::Length(n) - 1) > 1e-3f && !nNorm++) eNorm = Fmt(p) + " " + kMat[std::min<uint32_t>(v.material, MAT_COUNT - 1)];
        if (std::fabs(geo::Length(t) - 1) > 1e-3f && !nTan++) eTan = Fmt(p);
        if (std::fabs(geo::Length(bt) - 1) > 1e-3f && !nBit++) eBit = Fmt(p);
        if (std::fabs(geo::Dot(t, n)) > 1e-3f && !nPerp++) ePerp = Fmt(p);
        if (std::fabs(v.extra.x - v.pos.y) > 1e-4f && !nExtra++) eExtra = Fmt(p);
        for (const geo::BlockInfo& bl : blocks)
        {
            V3 l = bl.xf.InvPoint(p);
            if (l.x > -bl.length * 0.5f + 0.05f && l.x < bl.length * 0.5f - 0.05f && l.z > 0.05f && l.z < bl.depth - 0.05f &&
                p.y < bl.parapetTopY + 1.0f)
                if (!nInside++) eInside = Fmt(p) + " " + kMat[std::min<uint32_t>(v.material, MAT_COUNT - 1)] + " in " + bl.name;
        }
    }
    Fail("nan_inf", nNan, eNan);
    Fail("normal_unit", nNorm, eNorm);
    Fail("tangent_unit", nTan, eTan);
    Fail("bitangent_unit", nBit, eBit);
    Fail("tangent_perp", nPerp, ePerp);
    Fail("extra_x_height", nExtra, eExtra);
    Fail("inside_footprint", nInside, eInside);

    // ---- triangles
    size_t nIdx = 0, nDeg = 0, nWind = 0;
    std::string eIdx, eDeg, eWind;
    size_t triByMat[MAT_COUNT] = {}, vertByMat[MAT_COUNT] = {};
    if ((I.size() - i0) % 3) Fail("index_count", 1, "not a multiple of 3");
    for (size_t t = i0; t + 2 < I.size(); t += 3)
    {
        uint32_t a = I[t], bb = I[t + 1], c = I[t + 2];
        if (a < v0 || bb < v0 || c < v0 || a >= nv || bb >= nv || c >= nv)
        {
            if (!nIdx++) eIdx = std::to_string(a) + "," + std::to_string(bb) + "," + std::to_string(c);
            continue;
        }
        V3 pa = P(V[a].pos), pb = P(V[bb].pos), pc = P(V[c].pos);
        V3 cr = geo::Cross(pb - pa, pc - pa);
        if (!(0.5f * geo::Length(cr) > 1e-8f))
        {
            if (!nDeg++) eDeg = Fmt(pa) + " " + kMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
            continue;
        }
        float worst = std::min({geo::Dot(cr, P(V[a].normal)), geo::Dot(cr, P(V[bb].normal)), geo::Dot(cr, P(V[c].normal))});
        if (!(worst > 0) && !nWind++) eWind = Fmt(pa) + " " + kMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
        ++triByMat[std::min<uint32_t>(V[a].material, MAT_COUNT - 1)];
    }
    for (size_t i = v0; i < nv; ++i) ++vertByMat[std::min<uint32_t>(V[i].material, MAT_COUNT - 1)];
    Fail("index_range", nIdx, eIdx);
    Fail("degenerate", nDeg, eDeg);
    Fail("winding", nWind, eWind);

    // ---- ground coverage: every asphalt/dirt triangle is outside the footprints (checked above) and the
    // ground spans the courtyard.
    const geo::ScenerySite site = geo::ComputeSite(cfg, blocks);
    float gx0 = 1e30f, gx1 = -1e30f, gz0 = 1e30f, gz1 = -1e30f;
    for (size_t i = v0; i < nv; ++i)
        if (V[i].material == MAT_ASPHALT || V[i].material == MAT_DIRT)
        {
            gx0 = std::min(gx0, V[i].pos.x);
            gx1 = std::max(gx1, V[i].pos.x);
            gz0 = std::min(gz0, V[i].pos.z);
            gz1 = std::max(gz1, V[i].pos.z);
        }
    if (!(gx0 <= site.courtyard.x0 && gx1 >= site.courtyard.x1 && gz0 <= site.courtyard.z0 && gz1 >= site.courtyard.z1))
        Fail("ground_extent", 1, "ground does not cover the courtyard");
    std::printf("  ground spans x %.1f..%.1f, z %.1f..%.1f (courtyard x %.1f..%.1f, z %.1f..%.1f)\n", gx0, gx1, gz0, gz1,
                site.courtyard.x0, site.courtyard.x1, site.courtyard.z0, site.courtyard.z1);
    if (SiteBlocked(site, site.footprints[0].area.x0 + 1, site.footprints[0].area.z0 + 1, 0) == false)
        Fail("site_blocked", 1, "SiteBlocked false inside the main footprint");

    // ---- markers and lights
    auto countMarker = [&](const char* name) {
        size_t c = 0;
        for (const auto& m : scene.markers) c += m.name == name ? 1 : 0;
        return c;
    };
    if (countMarker("block_center") != 1) Fail("marker_block_center", 1, std::to_string(countMarker("block_center")) + " found");
#ifndef SCENERYTEST_NO_PROPS
    if (countMarker("playground") != 1) Fail("marker_playground", 1, std::to_string(countMarker("playground")) + " found");
    size_t flick1 = 0, lamps = 0;
    for (size_t i = 0; i < scene.lights.size(); ++i)
    {
        flick1 += scene.lights[i].flickerChannel == 1.0f ? 1 : 0;
        lamps += i >= l0 ? 1 : 0;
    }
    if (flick1 != 1) Fail("flicker_channel_1", 1, std::to_string(flick1) + " lights on channel 1 (want exactly 1)");
    const int wantLamps = cfg.Int("scenery", "lamps", 4);
    if (static_cast<int>(lamps) < wantLamps) Fail("lamps", 1, std::to_string(lamps) + " scenery lights, want " + std::to_string(wantLamps));
#else
    std::printf("  (skipped: playground marker, lamps, flicker channel 1 - BuildProps is a stand-in)\n");
#endif
#ifndef SCENERYTEST_NO_TREES
    if (triByMat[MAT_BARK] == 0) Fail("trees", 1, "no MAT_BARK triangles");
    if (triByMat[MAT_BARK] >= 250000) Fail("tree_budget", 1, std::to_string(triByMat[MAT_BARK]) + " bark triangles");
#else
    std::printf("  (skipped: tree checks - BuildTrees is a stand-in)\n");
#endif
    {
        const auto& mk = scene.markers;
        for (const auto& m : mk)
            if (m.name == "block_center" || m.name == "playground")
                std::printf("  marker %-14s (%.2f, %.2f, %.2f) n (%.2f, %.2f, %.2f)\n", m.name.c_str(), m.pos.x, m.pos.y, m.pos.z,
                            m.normal.x, m.normal.y, m.normal.z);
    }

    std::printf("\nScenery per material      vertices   triangles\n");
    for (uint32_t m = 0; m < MAT_COUNT; ++m)
        if (vertByMat[m] || triByMat[m]) std::printf("  %2u %-14s %10zu %11zu\n", m, kMat[m], vertByMat[m], triByMat[m]);
    std::printf("Scenery lights:\n");
    for (size_t i = l0; i < scene.lights.size(); ++i)
    {
        const PointLight& l = scene.lights[i];
        std::printf("  (%7.2f, %5.2f, %7.2f) colour (%.2f, %.2f, %.2f) range %.1f intensity %.1f flicker %.0f\n", l.pos.x, l.pos.y,
                    l.pos.z, l.color.x, l.color.y, l.color.z, l.range, l.intensity, l.flickerChannel);
    }

    fs::path out = argc > 1 ? fs::path(argv[1]) : root / "build-scenery" / "scenery_top.bmp";
    const float pad = 4;
    Preview(scene, out, site.courtyard.x0 - pad, site.courtyard.z0 - pad - 25, site.courtyard.x1 + pad, site.courtyard.z1 + pad, 4.0f);

    std::printf("\nscenerytest: %s (%d failing check%s)\n", g_fail ? "FAILED" : "passed", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}

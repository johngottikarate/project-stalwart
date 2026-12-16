// squaretest.cpp - validates geo::PlanSquare / geo::BuildSquare against the real blocks.
//   squaretest [outdir]     (default build-square/ under the project root)
// Builds every [block.*] with geo::BuildBlock, then ComputeSite (which runs PlanSquare) and BuildSquare on the
// same builder, and checks only what BuildSquare appended: finite values, unit normals / tangents, winding
// against every vertex normal, degenerate triangles, the triangle budget, no vertex inside a footprint, the
// statue circle empty, the "square" marker; and the plan: walkways clear of footprints, every entrance
// connected, 2-3 worn shortcuts, corridor overlaps reported. Writes square_top.bmp (whole site) and
// square_near.bmp (the square) as 24-bit top-down previews. Exit code 0 ok, 1 failures, 2 setup error.
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery_parts.h"
#include "interfaces.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace sw;
using geo::V3;

namespace {

int g_fail = 0;
void Fail(const char* what, size_t count, const std::string& example)
{
    if (!count) return;
    ++g_fail;
    std::printf("  FAIL %-24s %zu  (e.g. %s)\n", what, count, example.c_str());
}
V3 P(const float3& f) { return {f.x, f.y, f.z}; }
std::string Fmt(V3 p)
{
    char buf[96];
    std::snprintf(buf, sizeof(buf), "(%.2f, %.2f, %.2f)", p.x, p.y, p.z);
    return buf;
}
bool Finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

struct RGB { float r, g, b; };
RGB MatColour(uint32_t m)
{
    switch (m)
    {
    case MAT_PANEL: return {0.72f, 0.70f, 0.66f};
    case MAT_CONCRETE: return {0.88f, 0.87f, 0.82f};
    case MAT_FRAME: return {0.20f, 0.45f, 0.85f}; // benches blue so they stand out
    case MAT_RUST_METAL: return {0.75f, 0.35f, 0.12f};
    case MAT_ROOF: return {0.25f, 0.25f, 0.27f};
    case MAT_ASPHALT: return {0.30f, 0.30f, 0.32f};
    case MAT_DIRT: return {0.45f, 0.34f, 0.22f};
    case MAT_PAVING: return {0.62f, 0.62f, 0.58f};
    case MAT_GLASS: return {0.2f, 0.3f, 0.4f};
    default: return {0.5f, 0.5f, 0.5f};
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
    for (int y = h - 1; y >= 0; --y)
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

// Top-down preview: +X right, +Z up. Footprints dark grey, corridors outlined in red, walkway centre lines
// yellow (paved) / orange (worn) when `lines`, statue circle cyan.
void Preview(const SceneGeometry& g, size_t i0, const geo::ScenerySite& site, const fs::path& out, float x0, float z0, float x1,
             float z1, float ppm, bool lines, const std::vector<geo::Area>& corridors)
{
    const int W = static_cast<int>((x1 - x0) * ppm), H = static_cast<int>((z1 - z0) * ppm);
    std::vector<RGB> img(static_cast<size_t>(W) * static_cast<size_t>(H), RGB{0.30f, 0.30f, 0.32f});
    std::vector<float> depth(img.size(), -1e30f);
    auto put = [&](float wx, float wz, RGB c) {
        int x = static_cast<int>((wx - x0) * ppm), y = static_cast<int>((z1 - wz) * ppm);
        if (x >= 0 && y >= 0 && x < W && y < H) img[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] = c;
    };
    for (const auto& f : site.footprints)
        for (float z = f.area.z0; z < f.area.z1; z += 0.5f / ppm)
            for (float x = f.area.x0; x < f.area.x1; x += 0.5f / ppm) put(x, z, {0.12f, 0.12f, 0.14f});
    const V3 L = geo::Normalize({-0.4f, 1.0f, 0.3f});
    const auto& v = g.mesh.vertices;
    const auto& ix = g.mesh.indices;
    for (size_t t = i0; t + 2 < ix.size(); t += 3)
    {
        V3 a = P(v[ix[t]].pos), b = P(v[ix[t + 1]].pos), c = P(v[ix[t + 2]].pos);
        V3 n = geo::Normalize(geo::Cross(b - a, c - a));
        if (n.y < 0) continue;
        RGB base = MatColour(v[ix[t]].material);
        float s = 0.45f + 0.55f * std::max(0.0f, geo::Dot(n, L));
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
        if (std::fabs(area) < 0.5f)
        {
            int px = static_cast<int>((ax + bx + cx) / 3), py = static_cast<int>((ay + by + cy) / 3);
            if (px < 0 || py < 0 || px >= W || py >= H) continue;
            size_t k = static_cast<size_t>(py) * static_cast<size_t>(W) + static_cast<size_t>(px);
            float d = (a.y + b.y + c.y) / 3;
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
                    float hb = 1.0f + std::min(d, 2.0f) * 0.25f;
                    img[k] = {base.r * s * hb, base.g * s * hb, base.b * s * hb};
                }
            }
    }
    for (const geo::Area& a : corridors)
    {
        for (float x = a.x0; x <= a.x1; x += 0.5f / ppm) put(x, a.z0, {0.9f, 0.1f, 0.1f}), put(x, a.z1, {0.9f, 0.1f, 0.1f});
        for (float z = a.z0; z <= a.z1; z += 0.5f / ppm) put(a.x0, z, {0.9f, 0.1f, 0.1f}), put(a.x1, z, {0.9f, 0.1f, 0.1f});
    }
    if (lines)
        for (const auto& w : site.walkways)
            for (size_t i = 1; i < w.pts.size(); ++i)
            {
                const V3 a = w.pts[i - 1], b = w.pts[i];
                const int n = static_cast<int>(geo::Length(b - a) * ppm * 2) + 1;
                for (int k = 0; k <= n; ++k)
                {
                    V3 p = geo::Lerp(a, b, static_cast<float>(k) / static_cast<float>(n));
                    put(p.x, p.z, w.worn ? RGB{1.0f, 0.5f, 0.1f} : RGB{1.0f, 0.95f, 0.2f});
                }
            }
    const V3 C = site.squareCentre;
    for (int k = 0; k < 720; ++k)
    {
        float a = static_cast<float>(k) * geo::kPi / 360.0f;
        put(C.x + 3.5f * std::cos(a), C.z + 3.5f * std::sin(a), {0.1f, 0.9f, 0.9f});
    }
    for (const V3& e : site.entrances)
        for (float dz = -0.6f; dz <= 0.6f; dz += 0.5f / ppm)
            for (float dx = -0.6f; dx <= 0.6f; dx += 0.5f / ppm) put(e.x + dx, e.z + dz, {1, 0.1f, 1});
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (WriteBmp(out, W, H, img))
        std::printf("preview: %s (%d x %d, %.1f px/m, x %.0f..%.0f, z %.0f..%.0f)\n", out.string().c_str(), W, H, ppm, x0, x1, z0, z1);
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

bool InRect(const geo::Area& a, float x, float z, float m) { return x > a.x0 - m && x < a.x1 + m && z > a.z0 - m && z < a.z1 + m; }

} // namespace

int main(int argc, char** argv)
{
    const fs::path root = FindRoot(argv[0]);
    if (root.empty())
    {
        std::printf("squaretest: data/scene.cfg not found\n");
        return 2;
    }
    const fs::path outDir = argc > 1 ? fs::path(argv[1]) : root / "build-square";
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("squaretest: config error: %s\n", err.c_str());
        return 2;
    }
    SceneGeometry scene;
    geo::MeshBuilder b(scene.mesh);
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (const std::string& s : sections) blocks.push_back(geo::BuildBlock(cfg, s, s == "block.main", b, scene));
    if (blocks.empty())
    {
        std::printf("squaretest: no [block.*] sections\n");
        return 2;
    }
    const geo::ScenerySite site = geo::ComputeSite(cfg, blocks);

    // ---- plan
    std::vector<geo::Area> corridors;
    {
        std::vector<float> kc = cfg.List("scenery", "keep_clear");
        for (size_t i = 0; i + 3 < kc.size(); i += 4)
            corridors.push_back({std::min(kc[i], kc[i + 2]), std::min(kc[i + 1], kc[i + 3]), std::max(kc[i], kc[i + 2]), std::max(kc[i + 1], kc[i + 3])});
    }
    std::printf("square: x %.1f..%.1f z %.1f..%.1f, centre (%.1f, %.1f)\n", site.square.x0, site.square.x1, site.square.z0,
                site.square.z1, site.squareCentre.x, site.squareCentre.z);
    for (size_t i = 0; i < site.entrances.size(); ++i) std::printf("entrance %zu: %s\n", i, Fmt(site.entrances[i]).c_str());
    size_t worn = 0, nFoot = 0, nUnconnected = 0;
    std::string eFoot, eUnc;
    float total = 0;
    for (size_t w = 0; w < site.walkways.size(); ++w)
    {
        const auto& wk = site.walkways[w];
        worn += wk.worn ? 1 : 0;
        float len = 0;
        std::vector<size_t> hitCorr(corridors.size(), 0);
        for (size_t i = 1; i < wk.pts.size(); ++i)
        {
            const V3 a = wk.pts[i - 1], c = wk.pts[i];
            const float l = geo::Length(c - a);
            len += l;
            const int n = static_cast<int>(l / 0.2f) + 1;
            for (int k = 0; k <= n; ++k)
            {
                const V3 p = geo::Lerp(a, c, static_cast<float>(k) / static_cast<float>(n));
                for (const auto& f : site.footprints)
                    if (InRect(f.area, p.x, p.z, 0.5f * wk.width - 0.01f))
                        if (!nFoot++) eFoot = "walkway " + std::to_string(w) + " at " + Fmt(p);
                for (size_t q = 0; q < corridors.size(); ++q)
                    if (InRect(corridors[q], p.x, p.z, 0.5f * wk.width)) ++hitCorr[q];
            }
        }
        total += len;
        std::printf("walkway %2zu %-5s w %.1f len %6.1f m  %s -> %s", w, wk.worn ? "worn" : "paved", wk.width, len, Fmt(wk.pts.front()).c_str(),
                    Fmt(wk.pts.back()).c_str());
        for (size_t q = 0; q < corridors.size(); ++q)
            if (hitCorr[q]) std::printf("  [crosses corridor %zu, ~%.1f m]", q, static_cast<float>(hitCorr[q]) * 0.2f);
        std::printf("\n");
    }
    for (size_t i = 0; i < site.entrances.size(); ++i)
    {
        bool ok = false;
        for (const auto& wk : site.walkways)
            if (!wk.worn && geo::Length(wk.pts.front() - site.entrances[i]) < 1.5f) ok = true;
        if (!ok && !nUnconnected++) eUnc = "entrance " + std::to_string(i);
    }
    std::printf("walkways: %zu (%zu worn), %.0f m total\n", site.walkways.size(), worn, total);
    std::printf("\nChecks\n");
    Fail("walkway_in_footprint", nFoot, eFoot);
    Fail("entrance_unconnected", nUnconnected, eUnc);
    Fail("worn_count_2_3", (worn < 2 || worn > 3) ? 1 : 0, std::to_string(worn));

    // ---- geometry
    const size_t v0 = scene.mesh.vertices.size(), i0 = scene.mesh.indices.size(), m0 = scene.markers.size();
    b.xf = geo::Xform{};
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    b.maxCell = 0.75f;
    geo::BuildSquare(cfg, site, b, scene);
    const auto& V = scene.mesh.vertices;
    const auto& I = scene.mesh.indices;
    const size_t nv = V.size(), nt = (I.size() - i0) / 3;
    std::printf("square geometry: %zu verts, %zu tris, %zu markers\n", nv - v0, nt, scene.markers.size() - m0);

    size_t nNan = 0, nNorm = 0, nTan = 0, nPerp = 0, nInside = 0, nCircle = 0, nLow = 0;
    std::string eNan, eNorm, eTan, ePerp, eInside, eCircle, eLow;
    const V3 C = site.squareCentre;
    const float clearR = cfg.Num("square", "clear_radius", 3.5f);
    auto horiz = [&](V3 p) { return std::sqrt((p.x - C.x) * (p.x - C.x) + (p.z - C.z) * (p.z - C.z)); };
    for (size_t i = v0; i < nv; ++i)
    {
        const Vertex& v = V[i];
        V3 p = P(v.pos), n = P(v.normal), t = P(v.tangent);
        if (!Finite(p) || !Finite(n) || !Finite(t) || !Finite(P(v.bitangent)) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y))
        {
            if (!nNan++) eNan = Fmt(p);
            continue;
        }
        if (std::fabs(geo::Length(n) - 1) > 1e-3f && !nNorm++) eNorm = Fmt(p);
        if (std::fabs(geo::Length(t) - 1) > 1e-3f && !nTan++) eTan = Fmt(p);
        if (std::fabs(geo::Dot(t, n)) > 1e-3f && !nPerp++) ePerp = Fmt(p);
        for (const auto& bl : blocks)
        {
            V3 l = bl.xf.InvPoint(p);
            if (l.x > -bl.length * 0.5f + 0.05f && l.x < bl.length * 0.5f - 0.05f && l.z > 0.05f && l.z < bl.depth - 0.05f)
                if (!nInside++) eInside = Fmt(p) + " in " + bl.name;
        }
        if (horiz(p) < clearR && !nCircle++) eCircle = Fmt(p);
        if (p.y < -0.1f && !nLow++) eLow = Fmt(p);
    }
    size_t nDeg = 0, nWind = 0, nIdx = 0;
    std::string eDeg, eWind, eIdx;
    size_t triByMat[MAT_COUNT] = {};
    for (size_t t = i0; t + 2 < I.size(); t += 3)
    {
        uint32_t a = I[t], bb = I[t + 1], c = I[t + 2];
        if (a < v0 || bb < v0 || c < v0 || a >= nv || bb >= nv || c >= nv)
        {
            if (!nIdx++) eIdx = std::to_string(a);
            continue;
        }
        V3 pa = P(V[a].pos), pb = P(V[bb].pos), pc = P(V[c].pos);
        V3 cr = geo::Cross(pb - pa, pc - pa);
        if (!(0.5f * geo::Length(cr) > 1e-8f))
        {
            if (!nDeg++) eDeg = Fmt(pa);
            continue;
        }
        for (uint32_t k : {a, bb, c})
            if (geo::Dot(cr, P(V[k].normal)) <= 0 && !nWind++) eWind = Fmt(pa);
        const V3 cen = (pa + pb + pc) * (1.0f / 3.0f);
        for (V3 q : {cen, (pa + pb) * 0.5f, (pb + pc) * 0.5f, (pa + pc) * 0.5f})
            if (horiz(q) < clearR && !nCircle++) eCircle = "tri " + Fmt(q);
        if (V[a].material < MAT_COUNT) ++triByMat[V[a].material];
    }
    Fail("nan_inf", nNan, eNan);
    Fail("normal_unit", nNorm, eNorm);
    Fail("tangent_unit", nTan, eTan);
    Fail("tangent_perp", nPerp, ePerp);
    Fail("index_range", nIdx, eIdx);
    Fail("degenerate", nDeg, eDeg);
    Fail("winding", nWind, eWind);
    Fail("inside_footprint", nInside, eInside);
    Fail("statue_circle_not_empty", nCircle, eCircle);
    Fail("below_ground", nLow, eLow);
    Fail("triangle_budget_60k", nt >= 60000 ? 1 : 0, std::to_string(nt));
    size_t nMarker = 0;
    for (size_t m = m0; m < scene.markers.size(); ++m)
        if (scene.markers[m].name == "square")
        {
            ++nMarker;
            const auto& mk = scene.markers[m];
            if (std::fabs(mk.normal.y - 1) > 1e-4f || std::fabs(mk.pos.x - C.x) > 1e-3f || std::fabs(mk.pos.z - C.z) > 1e-3f)
                Fail("square_marker_pose", 1, Fmt(P(mk.pos)));
        }
    Fail("square_marker_count", nMarker == 1 ? 0 : 1, std::to_string(nMarker));
    const char* names[MAT_COUNT] = {"panel", "concrete", "sealant", "glass", "frame", "rust_metal", "roof",
                                    "asphalt", "bark", "lamp", "dirt", "statue", "paving", "cloth"};
    std::printf("triangles by material:");
    for (int m = 0; m < MAT_COUNT; ++m)
        if (triByMat[m]) std::printf(" %s %zu", names[m], triByMat[m]);
    std::printf("\n");

    Preview(scene, i0, site, outDir / "square_top.bmp", -90, -75, 80, 115, 3.0f, true, corridors);
    Preview(scene, i0, site, outDir / "square_near.bmp", site.square.x0 - 6, site.square.z0 - 6, site.square.x1 + 6,
            site.square.z1 + 6, 24.0f, false, corridors);
    Preview(scene, i0, site, outDir / "square_links.bmp", -36, -50, 50, -4, 9.0f, false, corridors);
    std::printf("\n%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}

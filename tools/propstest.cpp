// propstest.cpp - console test for the courtyard props (sw::geo::BuildProps, scenery_props.cpp).
//
//   propstest [--out <dir>] [--no-preview]
//
// Walks up from the exe until data/scene.cfg exists, loads it, generates every [block.*] with the real
// BuildBlock (into a context mesh), calls ComputeSite, then BuildProps into a fresh mesh, and validates:
// finite attributes, unit normals, index range, winding (dot(cross(b - a, c - a), n) > 0), material ids,
// exactly one PointLight with flickerChannel = 1 (the others on LIGHT_CHANNEL_STREET), lamp light settings vs [scenery], the
// "playground" marker, no prop vertex inside a building footprint, no ground-level prop vertex on a
// path, MAT_LAMP surfaces flagged VF_NO_SNOW. Prints counts per material and lamp spacing.
//
// Previews (24-bit uncompressed BMP, <root>/build-props/ unless --out): orthographic, z-buffered, both
// faces drawn, ground plane under everything, lamp pools added as warm light on every surface:
//   props_top.bmp         whole courtyard from above (+X right, +Z up), 6 px/m
//   props_top_near.bmp    the strip in front of the main block, 12 px/m
//   props_side.bmp        low oblique view looking +Z over the courtyard, 12 px/m
//   props_playground.bmp  the playground close up
//   props_garages.bmp     the garage row close up
//   props_lamp.bmp        one lamp close up
// Exit code: 0 ok, 1 validation failure, 2 setup error.
#include "geometry/block_gen.h"
#include "shared/light_desc.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery_parts.h"
#include "interfaces.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace sw;
namespace fs = std::filesystem;
using geo::V3;

namespace {

V3 ToV(const float3& f) { return {f.x, f.y, f.z}; }
bool Finite(float v) { return std::isfinite(v); }
bool Finite3(const float3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }

const char* kMatNames[MAT_COUNT] = {"panel", "concrete", "sealant", "glass", "frame", "rust_metal",
                                    "roof", "asphalt", "bark", "lamp", "dirt"};

struct Report
{
    struct Cat { std::string name; bool hard; size_t count = 0; std::vector<std::string> ex; };
    std::vector<Cat> cats;
    Cat& Get(const char* n, bool hard)
    {
        for (Cat& c : cats)
            if (c.name == n) return c;
        cats.push_back({n, hard, 0, {}});
        return cats.back();
    }
    void Add(bool hard, const char* name, const char* fmt, ...)
    {
        Cat& c = Get(name, hard);
        ++c.count;
        if (c.ex.size() >= 5) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        c.ex.push_back(buf);
    }
    int Hard() const
    {
        int n = 0;
        for (const Cat& c : cats) n += (c.hard && c.count) ? 1 : 0;
        return n;
    }
    void Print() const
    {
        if (cats.empty()) std::printf("  all checks passed, no warnings\n");
        for (int pass = 0; pass < 2; ++pass)
            for (const Cat& c : cats)
            {
                if (c.hard != (pass == 0)) continue;
                std::printf("  %s %-22s %zu\n", c.hard ? "FAIL" : "warn", c.name.c_str(), c.count);
                for (const std::string& e : c.ex) std::printf("         - %s\n", e.c_str());
            }
    }
};

fs::path FindRoot()
{
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    fs::path p = n ? fs::path(buf).parent_path() : fs::current_path();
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

bool InArea(const geo::Area& a, float x, float z, float m)
{
    return x > a.x0 - m && x < a.x1 + m && z > a.z0 - m && z < a.z1 + m;
}

// ------------------------------------------------------------------------------------------------
// Rasteriser
// ------------------------------------------------------------------------------------------------
struct View
{
    V3 o, R, U, F; // centre, image right, image up, depth direction (into the image)
    float ppm = 10;
    int W = 800, H = 600;
    float nearDepth = -1e30f; // surfaces closer than this (depth along F from the centre) are clipped
};

View MakeView(V3 centre, V3 F, float ppm, int W, int H)
{
    View v;
    v.o = centre;
    v.F = geo::Normalize(F);
    V3 up{0, 1, 0};
    if (std::fabs(v.F.y) > 0.99f) up = {0, 0, 1};
    v.R = geo::Normalize(geo::Cross(up, v.F));
    v.U = geo::Cross(v.F, v.R);
    v.ppm = ppm;
    v.W = W;
    v.H = H;
    return v;
}

struct Image
{
    int W, H;
    std::vector<float> rgb, depth;
    Image(int w, int h) : W(w), H(h), rgb(size_t(w) * h * 3, 0.0f), depth(size_t(w) * h, 1e30f) {}
    void Put(int x, int y, V3 c)
    {
        if (x < 0 || y < 0 || x >= W || y >= H) return;
        size_t i = (size_t(y) * W + x) * 3;
        rgb[i] = c.x;
        rgb[i + 1] = c.y;
        rgb[i + 2] = c.z;
    }
};

bool WriteBmp(const fs::path& path, const Image& im)
{
    const int rowBytes = (im.W * 3 + 3) & ~3;
    const uint32_t dataSize = uint32_t(rowBytes) * uint32_t(im.H);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    uint8_t hdr[54] = {};
    auto W32 = [&](int off, uint32_t v) { for (int k = 0; k < 4; ++k) hdr[off + k] = uint8_t(v >> (8 * k)); };
    hdr[0] = 'B';
    hdr[1] = 'M';
    W32(2, 54 + dataSize);
    W32(10, 54);
    W32(14, 40);
    W32(18, uint32_t(im.W));
    W32(22, uint32_t(im.H));
    hdr[26] = 1;
    hdr[28] = 24;
    W32(34, dataSize);
    W32(38, 2835);
    W32(42, 2835);
    std::fwrite(hdr, 1, 54, f);
    std::vector<uint8_t> row(size_t(rowBytes), 0);
    for (int y = im.H - 1; y >= 0; --y)
    {
        for (int x = 0; x < im.W; ++x)
        {
            size_t i = (size_t(y) * im.W + x) * 3;
            for (int c = 0; c < 3; ++c)
            {
                float v = std::pow(std::clamp(im.rgb[i + c], 0.0f, 1.0f), 1.0f / 2.2f);
                row[size_t(x) * 3 + (2 - c)] = uint8_t(v * 255.0f + 0.5f);
            }
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    return true;
}

V3 MatColor(uint32_t m)
{
    switch (m)
    {
    case MAT_PANEL: return {0.45f, 0.46f, 0.47f};
    case MAT_CONCRETE: return {0.5f, 0.5f, 0.5f};
    case MAT_SEALANT: return {0.05f, 0.05f, 0.05f};
    case MAT_GLASS: return {0.06f, 0.08f, 0.12f};
    case MAT_FRAME: return {0.5f, 0.36f, 0.22f};
    case MAT_RUST_METAL: return {0.42f, 0.2f, 0.1f};
    case MAT_ROOF: return {0.16f, 0.16f, 0.17f};
    case MAT_ASPHALT: return {0.2f, 0.2f, 0.2f};
    case MAT_BARK: return {0.2f, 0.16f, 0.12f};
    case MAT_LAMP: return {1.0f, 0.75f, 0.35f};
    case MAT_DIRT: return {0.36f, 0.29f, 0.2f};
    default: return {1, 0, 1};
    }
}

V3 Pools(const std::vector<PointLight>& lights, V3 p, V3 n, bool useN)
{
    V3 s{0, 0, 0};
    for (const PointLight& l : lights)
    {
        V3 d = ToV(l.pos) - p;
        float dist = geo::Length(d);
        if (dist >= l.range) continue;
        float w = 1.0f - std::pow(dist / l.range, 4.0f);
        float k = 0.65f * l.intensity / 60.0f * w * w / (dist * dist + 1.0f) * 65.0f / 60.0f;
        float ndl = useN ? std::max(0.0f, geo::Dot(n, d * (1.0f / std::max(dist, 1e-3f)))) : 1.0f;
        float g = k * ndl;
        s += V3{l.color.x * g, l.color.y * g, l.color.z * g};
    }
    return s;
}

struct Layer { const Mesh* mesh; float dim; };

void RenderView(const View& v, const std::vector<Layer>& layers, const std::vector<PointLight>& lights,
                const geo::ScenerySite& site, Image& im)
{
    const V3 Ldir = geo::Normalize(V3{-0.4f, 0.8f, -0.45f});
    // Background: ground plane y = 0 (or sky).
    for (int y = 0; y < im.H; ++y)
        for (int x = 0; x < im.W; ++x)
        {
            float a = (float(x) + 0.5f - im.W * 0.5f) / v.ppm, bb = (im.H * 0.5f - float(y) - 0.5f) / v.ppm;
            V3 p0 = v.o + v.R * a + v.U * bb;
            if (v.F.y > -1e-4f) { im.Put(x, y, {0.3f, 0.33f, 0.37f}); continue; }
            float t = -p0.y / v.F.y;
            V3 g = p0 + v.F * t;
            V3 c{0.07f, 0.07f, 0.075f};
            if (InArea(site.courtyard, g.x, g.z, 0)) c = {0.13f, 0.13f, 0.135f};
            for (const geo::Area& vg : site.verges)
                if (InArea(vg, g.x, g.z, 0)) c = {0.17f, 0.14f, 0.1f};
            for (const geo::Area& pa : site.paths)
                if (InArea(pa, g.x, g.z, 0)) c = {0.21f, 0.21f, 0.22f};
            for (const geo::Footprint& f : site.footprints)
                if (InArea(f.area, g.x, g.z, 0)) c = {0.03f, 0.03f, 0.05f};
            V3 pl = Pools(lights, g, {0, 1, 0}, true);
            c = {c.x * (0.6f + 3.0f * pl.x), c.y * (0.6f + 3.0f * pl.y), c.z * (0.6f + 3.0f * pl.z)};
            im.Put(x, y, c);
            im.depth[size_t(y) * im.W + x] = t;
        }
    for (const Layer& L : layers)
    {
        const Mesh& m = *L.mesh;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
        {
            const Vertex* vx[3] = {&m.vertices[m.indices[t]], &m.vertices[m.indices[t + 1]], &m.vertices[m.indices[t + 2]]};
            float sx[3], sy[3], sz[3];
            for (int k = 0; k < 3; ++k)
            {
                V3 d = ToV(vx[k]->pos) - v.o;
                sx[k] = im.W * 0.5f + geo::Dot(d, v.R) * v.ppm;
                sy[k] = im.H * 0.5f - geo::Dot(d, v.U) * v.ppm;
                sz[k] = geo::Dot(d, v.F);
            }
            int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]}))));
            int x1 = std::min(im.W - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
            int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]}))));
            int y1 = std::min(im.H - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
            if (x0 > x1 || y0 > y1) continue;
            float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
            V3 n = ToV(vx[0]->normal);
            V3 base = MatColor(vx[0]->material);
            bool emissive = vx[0]->material == MAT_LAMP;
            bool tiny = std::fabs(area) < 1.0f; // sub-pixel: splat the centre so thin pipes stay visible
            if (tiny)
            {
                float cxp = (sx[0] + sx[1] + sx[2]) / 3.0f, cyp = (sy[0] + sy[1] + sy[2]) / 3.0f;
                x0 = x1 = std::clamp(int(cxp), 0, im.W - 1);
                y0 = y1 = std::clamp(int(cyp), 0, im.H - 1);
            }
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    float w0, w1, w2;
                    if (tiny)
                        w0 = w1 = w2 = 1.0f / 3.0f;
                    else
                    {
                        w0 = ((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area;
                        w1 = ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area;
                        w2 = 1.0f - w0 - w1;
                        if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                    }
                    float z = w0 * sz[0] + w1 * sz[1] + w2 * sz[2];
                    float& zb = im.depth[size_t(y) * im.W + x];
                    if (z >= zb || z < v.nearDepth) continue;
                    zb = z;
                    V3 c;
                    if (emissive)
                        c = base;
                    else
                    {
                        V3 p = ToV(vx[0]->pos) * w0 + ToV(vx[1]->pos) * w1 + ToV(vx[2]->pos) * w2;
                        V3 nn = geo::Dot(n, v.F) > 0 ? -n : n; // light the visible side
                        float ndl = std::max(0.0f, geo::Dot(nn, Ldir));
                        V3 pl = Pools(lights, p, nn, true);
                        float amb = 0.32f + 0.68f * ndl;
                        c = {base.x * (amb + 2.5f * pl.x), base.y * (amb + 2.5f * pl.y), base.z * (amb + 2.5f * pl.z)};
                        if (vx[0]->flags & VF_NO_SNOW) c = c * 0.9f;
                    }
                    im.Put(x, y, c * L.dim);
                }
        }
    }
}

void Project(const View& v, const Image& im, V3 p, int& x, int& y)
{
    V3 d = p - v.o;
    x = int(im.W * 0.5f + geo::Dot(d, v.R) * v.ppm);
    y = int(im.H * 0.5f - geo::Dot(d, v.U) * v.ppm);
}

void Overlay(const View& v, Image& im, const SceneGeometry& props)
{
    for (const PointLight& l : props.lights)
    {
        int x, y;
        Project(v, im, ToV(l.pos), x, y);
        V3 c = static_cast<float>(LightFlickerChannel(l)) >= 0 ? V3{0.2f, 1.0f, 1.0f} : V3{1.0f, 0.85f, 0.2f};
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                if (std::abs(dx) == 2 || std::abs(dy) == 2) im.Put(x + dx, y + dy, c);
    }
    for (const SceneGeometry::Marker& m : props.markers)
    {
        int x, y;
        Project(v, im, ToV(m.pos), x, y);
        for (int k = -5; k <= 5; ++k)
        {
            im.Put(x + k, y + k, {1, 0, 1});
            im.Put(x + k, y - k, {1, 0, 1});
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    bool preview = true;
    fs::path outDir;
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        if (a == "--no-preview") preview = false;
        else if (a == "--out" && i + 1 < argc) outDir = argv[++i];
    }
    fs::path root = FindRoot();
    if (root.empty())
    {
        std::printf("propstest: data/scene.cfg not found above the exe or the current folder\n");
        return 2;
    }
    if (outDir.empty()) outDir = root / "build-props";
    Config cfg;
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err))
    {
        std::printf("propstest: cannot load scene.cfg: %s\n", err.c_str());
        return 2;
    }

    // Blocks (context only) ------------------------------------------------------------------
    SceneGeometry blockScene;
    geo::MeshBuilder bb(blockScene.mesh);
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (size_t i = 0; i < sections.size(); ++i)
        blocks.push_back(geo::BuildBlock(cfg, sections[i], sections[i] == "block.main" || i == 0, bb, blockScene));
    const geo::ScenerySite site = geo::ComputeSite(cfg, blocks);
    std::printf("site: courtyard (%.1f, %.1f)-(%.1f, %.1f), %zu footprints, %zu paths, %zu entrances, playground (%.1f, %.1f)\n",
                site.courtyard.x0, site.courtyard.z0, site.courtyard.x1, site.courtyard.z1, site.footprints.size(),
                site.paths.size(), site.entrances.size(), site.playground.x, site.playground.z);

    // Props ------------------------------------------------------------------------------------
    SceneGeometry props;
    geo::MeshBuilder b(props.mesh);
    b.xf = geo::Xform{};
    b.panel = nullptr;
    b.facade = false;
    geo::BuildProps(cfg, site, b, props);
    const Mesh& m = props.mesh;
    std::printf("props: %zu vertices, %zu triangles, %zu lights, %zu markers\n", m.vertices.size(), m.indices.size() / 3,
                props.lights.size(), props.markers.size());

    Report rep;
    size_t perMat[MAT_COUNT] = {}, noSnow = 0;
    for (size_t i = 0; i < m.vertices.size(); ++i)
    {
        const Vertex& v = m.vertices[i];
        if (!Finite3(v.pos) || !Finite3(v.normal) || !Finite3(v.tangent) || !Finite3(v.bitangent) || !Finite(v.uv.x) ||
            !Finite(v.uv.y) || !Finite(v.seed))
            rep.Add(true, "nan", "vertex %zu", i);
        float nl = geo::Length(ToV(v.normal));
        if (std::fabs(nl - 1.0f) > 1e-3f) rep.Add(true, "normal_not_unit", "vertex %zu |n| = %.5f", i, nl);
        if (v.material >= MAT_COUNT) rep.Add(true, "bad_material", "vertex %zu material %u", i, v.material);
        else ++perMat[v.material];
        if (v.seed < 0.0f || v.seed > 1.0f) rep.Add(true, "seed_range", "vertex %zu seed %.3f", i, v.seed);
        if (v.flags & ~uint32_t(VF_NO_SNOW)) rep.Add(true, "unexpected_flags", "vertex %zu flags 0x%x", i, v.flags);
        if (v.flags & VF_NO_SNOW) ++noSnow;
        if (v.material == MAT_LAMP && !(v.flags & VF_NO_SNOW)) rep.Add(true, "lamp_snow", "vertex %zu lamp lens without VF_NO_SNOW", i);
        for (const geo::Footprint& f : site.footprints)
            if (InArea(f.area, v.pos.x, v.pos.z, -0.05f))
                rep.Add(true, "inside_footprint", "vertex %zu at (%.2f, %.2f, %.2f)", i, v.pos.x, v.pos.y, v.pos.z);
        if (v.pos.y < 0.3f)
            for (const geo::Area& pa : site.paths)
                if (InArea(pa, v.pos.x, v.pos.z, -0.05f))
                {
                    rep.Add(v.material != MAT_DIRT, "ground_on_path", "vertex %zu mat %s at (%.2f, %.2f, %.2f)", i,
                            kMatNames[std::min<uint32_t>(v.material, MAT_COUNT - 1)], v.pos.x, v.pos.y, v.pos.z);
                    break;
                }
        if (!InArea(site.courtyard, v.pos.x, v.pos.z, 1.0f) || v.pos.y < -0.2f || v.pos.y > 10.0f)
            rep.Add(true, "out_of_bounds", "vertex %zu at (%.2f, %.2f, %.2f)", i, v.pos.x, v.pos.y, v.pos.z);
    }
    if (m.indices.size() % 3) rep.Add(true, "index_count", "%zu indices", m.indices.size());
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
    {
        uint32_t ia = m.indices[t], ib = m.indices[t + 1], ic = m.indices[t + 2];
        if (ia >= m.vertices.size() || ib >= m.vertices.size() || ic >= m.vertices.size())
        {
            rep.Add(true, "index_range", "triangle %zu", t / 3);
            continue;
        }
        V3 a = ToV(m.vertices[ia].pos), bp = ToV(m.vertices[ib].pos), c = ToV(m.vertices[ic].pos);
        V3 cr = geo::Cross(bp - a, c - a);
        float len = geo::Length(cr);
        if (len < 1e-10f)
        {
            rep.Add(true, "degenerate", "triangle %zu at (%.2f, %.2f, %.2f)", t / 3, a.x, a.y, a.z);
            continue;
        }
        for (uint32_t k : {ia, ib, ic})
            if (geo::Dot(cr, ToV(m.vertices[k].normal)) <= 0)
            {
                rep.Add(true, "winding", "triangle %zu at (%.2f, %.2f, %.2f)", t / 3, a.x, a.y, a.z);
                break;
            }
    }

    // Lights ---------------------------------------------------------------------------------------
    const int lampsCfg = cfg.Int("scenery", "lamps", 4);
    const float rangeCfg = cfg.Num("scenery", "lamp_range", 22.0f), intCfg = cfg.Num("scenery", "lamp_intensity", 60.0f);
    int flick1 = 0;
    for (size_t i = 0; i < props.lights.size(); ++i)
    {
        const PointLight& l = props.lights[i];
        if (static_cast<float>(LightFlickerChannel(l)) == 1.0f) ++flick1;
        else if (LightFlickerChannel(l) >= 0)
            rep.Add(true, "light_flicker", "light %zu channel %.1f (want 1 or the street circuit)", i, static_cast<float>(LightFlickerChannel(l)));
        if (std::fabs(l.range - rangeCfg) > 1e-4f || std::fabs(l.intensity - intCfg) > 1e-4f)
            rep.Add(true, "light_settings", "light %zu range %.2f intensity %.2f", i, l.range, l.intensity);
        if (std::fabs(l.color.x - 1.0f) > 1e-4f || std::fabs(l.color.y - 0.5f) > 1e-4f || std::fabs(l.color.z - 0.15f) > 1e-4f)
            rep.Add(true, "light_color", "light %zu", i);
        if (!Finite3(l.pos)) rep.Add(true, "nan", "light %zu", i);
        for (const geo::Footprint& f : site.footprints)
            if (InArea(f.area, l.pos.x, l.pos.z, 0.0f)) rep.Add(true, "light_in_footprint", "light %zu", i);
    }
    if (int(props.lights.size()) != lampsCfg)
        rep.Add(true, "lamp_count", "%zu lights, [scenery] lamps = %d", props.lights.size(), lampsCfg);
    if (flick1 != 1) rep.Add(true, "flicker_lamps", "%d lights with flickerChannel = 1 (want exactly 1)", flick1);
    float nearestPlay = 1e30f, minPair = 1e30f;
    for (size_t i = 0; i < props.lights.size(); ++i)
    {
        V3 p = ToV(props.lights[i].pos);
        float d = std::hypot(p.x - site.playground.x, p.z - site.playground.z);
        nearestPlay = std::min(nearestPlay, d);
        std::printf("  lamp %zu: light (%.2f, %.2f, %.2f) ch %.0f, %.1f m from playground\n", i, p.x, p.y, p.z,
                    static_cast<float>(LightFlickerChannel(props.lights[i])), d);
        for (size_t j = i + 1; j < props.lights.size(); ++j)
        {
            V3 q = ToV(props.lights[j].pos);
            minPair = std::min(minPair, std::hypot(p.x - q.x, p.z - q.z));
        }
    }
    std::printf("  nearest lamp to playground %.1f m; closest lamp pair %.1f m\n", nearestPlay, minPair);
    if (nearestPlay < 9.5f || nearestPlay > 14.5f) rep.Add(false, "playground_lamp", "nearest lamp %.1f m (want 10-14)", nearestPlay);

    // Markers --------------------------------------------------------------------------------------
    int pg = 0;
    for (const SceneGeometry::Marker& mk : props.markers)
        if (mk.name == "playground")
        {
            ++pg;
            if (std::fabs(mk.normal.y - 1.0f) > 1e-4f) rep.Add(true, "marker_normal", "playground normal not +Y");
            if (std::hypot(mk.pos.x - site.playground.x, mk.pos.z - site.playground.z) > 0.5f)
                rep.Add(true, "marker_pos", "playground marker at (%.2f, %.2f)", mk.pos.x, mk.pos.z);
        }
    if (pg != 1) rep.Add(true, "marker_playground", "%d playground markers", pg);

    std::printf("per material:");
    for (int k = 0; k < MAT_COUNT; ++k)
        if (perMat[k]) std::printf(" %s %zu", kMatNames[k], perMat[k]);
    std::printf("\nVF_NO_SNOW vertices: %zu\n", noSnow);
    rep.Print();

    // Previews -------------------------------------------------------------------------------------
    if (preview)
    {
        std::error_code ec;
        fs::create_directories(outDir, ec);
        auto shoot = [&](const char* name, const View& v, bool overlay) {
            Image im(v.W, v.H);
            RenderView(v, {{&blockScene.mesh, 0.55f}, {&props.mesh, 1.0f}}, props.lights, site, im);
            if (overlay) Overlay(v, im, props);
            fs::path p = outDir / name;
            bool ok = WriteBmp(p, im);
            std::printf("  %s %s (%dx%d)\n", ok ? "wrote" : "FAILED", p.string().c_str(), v.W, v.H);
        };
        const geo::Area& cy = site.courtyard;
        V3 cc{0.5f * (cy.x0 + cy.x1), 20.0f, 0.5f * (cy.z0 + cy.z1)};
        shoot("props_top.bmp", MakeView(cc, {0, -1, 0}, 6.0f, int((cy.x1 - cy.x0) * 6), int((cy.z1 - cy.z0) * 6)), true);
        shoot("props_top_near.bmp", MakeView({-5, 20, -16}, {0, -1, 0}, 12.0f, 1260, 500), true);
        shoot("props_side.bmp", MakeView({-5, 3.5f, -14}, {0.22f, -0.28f, 1}, 12.0f, 1400, 460), false);
        V3 pgc{site.playground.x, 1.4f, site.playground.z};
        shoot("props_playground.bmp", MakeView(pgc, {0.45f, -0.4f, 1}, 70.0f, 1050, 520), false);
        // Garage row: bounds of the roof material.
        V3 gmn{1e30f, 1e30f, 1e30f}, gmx{-1e30f, -1e30f, -1e30f};
        for (const Vertex& v : m.vertices)
            if (v.material == MAT_ROOF)
            {
                gmn = geo::Min(gmn, ToV(v.pos));
                gmx = geo::Max(gmx, ToV(v.pos));
            }
        if (gmn.x < gmx.x)
        {
            V3 gc = (gmn + gmx) * 0.5f;
            gc.y = 1.6f;
            View gv = MakeView(gc, {0.35f, -0.3f, -1}, 34.0f, 1300, 420);
            gv.nearDepth = -12.0f;
            shoot("props_garages.bmp", gv, false);
        }
        if (!props.lights.empty())
        {
            V3 lp = ToV(props.lights[0].pos);
            View lv = MakeView({lp.x, 4.3f, lp.z}, {1, -0.15f, 0.25f}, 55.0f, 520, 540);
            lv.nearDepth = -6.0f;
            shoot("props_lamp.bmp", lv, false);
            // The same lamp from below and behind the arm, to see the lens.
            View lu = MakeView({lp.x, 7.6f, lp.z}, {0.3f, 0.6f, 1.0f}, 120.0f, 360, 300);
            lu.nearDepth = -3.0f;
            shoot("props_lamp_under.bmp", lu, false);
        }
    }

    int hard = rep.Hard();
    std::printf("propstest: %s (%d failing categories)\n", hard ? "FAILED" : "OK", hard);
    return hard ? 1 : 0;
}

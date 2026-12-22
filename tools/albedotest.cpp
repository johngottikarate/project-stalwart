// albedotest.cpp - every [material.*] that declares a measured albedo really renders at it.
//
// A material's dry base colour is diffuse texture x tint (shaders/scene.hlsl). The texture's mean is a property of
// the scan, not of the material, so data/scene.cfg states what the material IS and derives the tint from the scan:
//   albedo       = r, g, b        target linear base colour (dry, before weathering / wetness / snow)
//   albedo_range = lo, hi         measured real-world luminance range it must lie in (source in the comment above it)
//   tint         = albedo / mean(texture), per channel, so a warm scan comes out neutral
// This test decodes each diffuse PNG (WIC, sRGB -> linear, every pixel), and checks per material that
//   1. lum(albedo) lies in albedo_range, and every channel is inside the sRGB 50..240 band (Lagarde 2011: 0.03..0.87);
//   2. mean(texture) x tint reproduces albedo within 2 % per channel (so swapping or re-exporting a scan, or hand-editing
//      a tint, fails here instead of silently changing the scene's brightness). Untextured: tint == albedo.
// The failure message prints the tint that would restore the target. --suggest prints it for every material.
// Without the asset cache (CI runners) check 2 is skipped for textured materials and said so.
#include "config.h"
#include "../shaders/weathering.hlsli"
#include "geometry/bark_relief.h"
#include "geometry/block_gen.h"
#include "shared/bark_shared.h"
#include "geometry/light_bake.h"   // MeanMaterialAlbedo: the same value the light bake bounces

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace {
namespace fs = std::filesystem;
using namespace sw;

int failures = 0;
void Fail(const std::string& message)
{
    ++failures;
    std::printf("  FAIL: %s\n", message.c_str());
}

float Lum(float3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

fs::path FindRoot()
{
    for (fs::path p = fs::current_path(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.root_path()) break;
    }
    return {};
}

// Decodes a PNG to 8-bit RGBA. Returns false if it cannot be read.
bool LoadRgba(const fs::path& png, UINT& w, UINT& h, std::vector<BYTE>& px)
{
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = SUCCEEDED(factory->CreateDecoderFromFilename(png.wstring().c_str(), nullptr, GENERIC_READ,
                                                           WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
              SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom));
    w = h = 0;
    if (ok && SUCCEEDED(conv->GetSize(&w, &h)) && w && h)
    {
        px.resize(size_t(w) * h * 4);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(px.size()), px.data()));
    }
    else ok = false;
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok;
}

// Linear-light mean of an sRGB PNG (IEC 61966-2-1 transfer), all pixels. Returns false if it cannot be read.
bool LinearMean(const fs::path& png, float3& mean)
{
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
    if (!LoadRgba(png, w, h, px)) return false;

    std::array<double, 256> lut{};
    for (int i = 0; i < 256; ++i)
    {
        const double v = i / 255.0;
        lut[i] = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    }
    double s[3] = {0, 0, 0};
    for (size_t i = 0; i < px.size(); i += 4)
        for (int c = 0; c < 3; ++c) s[c] += lut[px[i + c]];
    const double n = double(w) * h;
    mean = {float(s[0] / n), float(s[1] / n), float(s[2] / n)};
    return true;
}

// The four crops of a wall panel, over 256 seeds: where the seams may lie, that no step of one scan size shows the same
// crop again (sideways, up and diagonally), and how much of a window panel's bare wall repeats at all.
void TestPanelCrops()
{
    constexpr float W = 3.0f, H = 2.8f;
    constexpr int cells = 22;   // of 10 cm in one scan
    const float2 side = PANEL_SIDE_SHIFT, up = PANEL_UP_SHIFT;
    float low = 9.0f, high = 0.0f, worst = 0.0f, ownLow = 9.0f, ownHigh = 0.0f;
    bool sameCrop = false, notPeriodic = false, outside = false;
    for (int i = 0; i < 256; ++i)
    {
        const float seed = (static_cast<float>(i) + 0.5f) / 256.0f;
        float mean = 0.0f;
        for (int k = 0; k < 60; ++k)
        {
            const float along = 0.05f * static_cast<float>(k);
            const float x = PanelSeam(W, along, seed, 0u), y = PanelSeam(H, along, seed, 1u);
            outside |= x < W - PANEL_SKIN_M + PANEL_SEAM_M || x > PANEL_SKIN_M - PANEL_SEAM_M ||
                       y < H - PANEL_SKIN_M + PANEL_SEAM_M || y > PANEL_SKIN_M - PANEL_SEAM_M;
            notPeriodic |= std::fabs(PanelSeam(W, along + PANEL_SKIN_M, seed, 0u) - x) > 2e-3f ||
                           std::fabs(PanelSeam(H, along + PANEL_SKIN_M, seed, 1u) - y) > 2e-3f;
            low = std::min(low, y);
            high = std::max(high, y);
            mean += y / 60.0f;
        }
        ownLow = std::min(ownLow, mean);
        ownHigh = std::max(ownHigh, mean);
        // The crop a point is on, as its shift; only points outside the seams.
        const auto shift = [&](float u, float v, float2& s)
        {
            const float2 h = PanelHalves(u, v, W, H, seed);
            s = {h.x * side.x + h.y * up.x, h.x * side.y + h.y * up.y};
            return (h.x == 0.0f || h.x == 1.0f) && (h.y == 0.0f || h.y == 1.0f);
        };
        const auto whole = [](float d) { return std::fabs(d - std::round(d)) < 0.03f; };
        for (float u = 0.0f; u <= W; u += 0.05f)
            for (float v = 0.0f; v <= H; v += 0.05f)
                for (const auto& [du, dv] : {std::array{1, 0}, std::array{0, 1}, std::array{1, 1}, std::array{1, -1}})
                {
                    const float u1 = u + PANEL_SKIN_M * static_cast<float>(du), v1 = v + PANEL_SKIN_M * static_cast<float>(dv);
                    float2 a{}, b{};
                    if (u1 > W || v1 < 0.0f || v1 > H || !shift(u, v, a) || !shift(u1, v1, b)) continue;
                    sameCrop |= whole(b.x - a.x) && whole(b.y - a.y);
                }
        std::array<bool, cells * cells> seen{};
        int again = 0;
        for (int cx = 0; cx < 30; ++cx)
            for (int cy = 0; cy < 28; ++cy)
            {
                if (cx >= 7 && cx < 23 && cy >= 8 && cy < 23) continue;   // the window
                const float2 h = PanelHalves(0.1f * static_cast<float>(cx) + 0.05f, 0.1f * static_cast<float>(cy) + 0.05f, W, H, seed);
                const float r = h.x >= 0.5f ? 1.0f : 0.0f, t = h.y >= 0.5f ? 1.0f : 0.0f;
                const int sx = (cx + static_cast<int>(std::lround((r * side.x + t * up.x) * cells))) % cells;
                const int sy = (cy + static_cast<int>(std::lround((r * side.y + t * up.y) * cells))) % cells;
                bool& s = seen[static_cast<size_t>(sx + cells * sy)];
                again += s ? 1 : 0;
                s = true;
            }
        worst = std::max(worst, 0.01f * static_cast<float>(again));
    }
    if (outside) Fail("a wall panel's seam leaves the range in which one scan size always crosses it");
    if (notPeriodic) Fail("a wall panel's seam does not repeat every scan size: a step sideways can change both halves");
    if (sameCrop) Fail("a wall panel shows one crop of its skin twice, one scan size apart");
    if (high - low < 0.9f || ownHigh - ownLow < 0.4f) Fail("wall panels' level seams lie too close to one height");
    if (worst > 1.7f) Fail("a window panel repeats more than 1.7 m2 of its skin");
    std::printf("  panel crops: level seam %.2f..%.2f m, panel means %.2f..%.2f m, at most %.2f m2 of a window panel repeats\n",
                low, high, ownLow, ownHigh, worst);
}

void TestPanelWalls(const Config& cfg, const fs::path& assetRoot, bool requireAssets)
{
    for (const uint set : {TEXSET_PRECONCRETE, TEXSET_CONCRETE_PANELS})
    {
        const std::string prefix = cfg.Str("textures", "set" + std::to_string(set));
        const fs::path image = assetRoot / (prefix + "_diff_2k.png");
        float3 measured{};
        if (prefix.empty() || !LinearMean(image, measured))
        {
            if (requireAssets) Fail("cannot read panel set " + std::to_string(set));
            else std::printf("  panel set%u: asset unavailable, scan mean skipped\n", set);
            continue;
        }
        const float3 mean = PanelScanMean(set);
        const float contrast = PanelScanContrast(set);
        // Check that each source mean normalizes to unit grain in ShadePanelScan.
        const float grain = 0.218f * std::lerp(mean.x, measured.x, contrast) / mean.x
                          + 0.714f * std::lerp(mean.y, measured.y, contrast) / mean.y
                          + 0.068f * std::lerp(mean.z, measured.z, contrast) / mean.z;
        std::printf("  panel set%u normalized grain %.4f\n", set, grain);
        if (std::fabs(grain - 1.0f) > 0.015f) Fail("panel scan calibration drifted");
    }

    int links = 0;
    for (const auto& section : cfg.SectionsWithPrefix("block."))
    {
        SceneGeometry scene;
        geo::MeshBuilder builder(scene.mesh);
        const auto block = geo::BuildBlock(cfg, section, section == "block.main", builder, scene);
        std::map<std::array<int, 3>, const geo::FacadeSlot*> panels;
        for (const auto& slot : block.slots)
            if (slot.kind != geo::FacadeSlot::kStair)
                panels[{slot.wall, slot.column, slot.floor}] = &slot;
        auto orientation = [](const geo::FacadeSlot& slot) {
            // Same seed on both sides is the worst case for scan reuse.
            return PanelScanFrame(0.25f, geo::Dot(slot.panelOrigin, slot.right), slot.panelOrigin.y,
                                  slot.panelW, slot.panelH).orientation;
        };
        // A pixel knows its panel's corner only to rounding: 5 mm either way must not change the crop.
        for (const auto& [index, slot] : panels)
            for (const float d : {-0.005f, 0.005f})
                if (PanelScanFrame(0.25f, geo::Dot(slot->panelOrigin, slot->right) + d, slot->panelOrigin.y + d,
                                   slot->panelW, slot->panelH).orientation != orientation(*slot))
                {
                    Fail(section + " panel's crop sits on a rounding edge: its rows would flip between two mirrors");
                    break;
                }
        for (const auto& [index, slot] : panels)
            for (const auto& offset : {std::array{1, 0}, std::array{0, 1}})
            {
                const auto other = panels.find({index[0], index[1] + offset[0], index[2] + offset[1]});
                if (other == panels.end()) continue;
                ++links;
                if (orientation(*slot) == orientation(*other->second))
                    Fail(section + " neighbours share a mirror and can reuse the same scan");
            }
    }
    if (links == 0) Fail("no generated window or loggia neighbour pairs");
    TestPanelCrops();
    for (int i = 0; i < 256; ++i)
    {
        const float seed = static_cast<float>(i) / 256.0f;
        if (PanelTone(seed) < 0.92f || PanelTone(seed) > 1.08f)
            Fail("panel tone exceeded the 8 percent range");
    }
    for (float reach : {0.53f, 0.62f, 1.28f, 1.45f, 1.49f})
    {
        const float nearLip = PanelRunoff(0.005f, reach);
        const float midway = PanelRunoff(reach * 0.5f, reach);
        if (PanelRunoff(-0.01f, reach) != 0.0f || PanelRunoff(0.0f, reach) != 0.0f ||
            PanelRunoff(reach, reach) != 0.0f || nearLip < 0.95f || midway <= 0.0f || midway >= nearLip)
            Fail("runoff must start at the lip, peak immediately, and fade inside its interval");
    }
    std::printf("  panel walls: %d generated window/loggia neighbour pairs, downward-only runoff support\n", links);
}

// The bark scan against what bark_shared.h and bark_relief.h say about it: mean colour, the furrows' angle (structure
// tensor of the height map) and the relief table the geometry raises its furrows from.
void TestBark(const Config& cfg, const fs::path& assetRoot, bool requireAssets)
{
    const std::string prefix = cfg.Str("textures", "set" + std::to_string(TEXSET_BARK));
    float3 mean{};
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
    if (prefix.empty() || !LinearMean(assetRoot / (prefix + "_diff_2k.png"), mean) || !LoadRgba(assetRoot / (prefix + "_disp_2k.png"), w, h, px))
    {
        if (requireAssets) Fail("cannot read the bark set");
        else std::printf("  bark set%d: asset unavailable, scan constants skipped\n", TEXSET_BARK);
        return;
    }
    const float off = std::max({std::fabs(mean.x / BARK_SCAN_MEAN_R - 1), std::fabs(mean.y / BARK_SCAN_MEAN_G - 1), std::fabs(mean.z / BARK_SCAN_MEAN_B - 1),
                                std::fabs(Lum(mean) / BARK_SCAN_LUM - 1)});
    if (off > 0.02f) Fail("bark scan mean differs from bark_shared.h by more than 2 percent");

    constexpr int M = 256, T = geo::kBarkReliefSize;
    std::vector<double> d(M * M, 0.0), table(T * T, 0.0);
    double hm = 0;
    for (UINT y = 0; y < h; ++y)
        for (UINT x = 0; x < w; ++x)
        {
            const double v = px[(size_t(y) * w + x) * 4] / 255.0;
            d[size_t(y * M / h) * M + x * M / w] += v;
            table[size_t(y * T / h) * T + x * T / w] += v;
            hm += v;
        }
    hm /= double(w) * h;
    double jxx = 0, jyy = 0, jxy = 0, rms = 0;
    for (int y = 0; y < M; ++y)
        for (int x = 0; x < M; ++x)
        {
            const double gx = d[size_t(y) * M + (x + 1) % M] - d[size_t(y) * M + (x + M - 1) % M];
            const double gy = d[size_t((y + 1) % M) * M + x] - d[size_t((y + M - 1) % M) * M + x];
            jxx += gx * gx; jyy += gy * gy; jxy += gx * gy;
        }
    const double grain = -0.5 * std::atan2(2 * jxy, jxx - jyy) * 57.29577951;
    const double cell = double(w) * h / (T * T);
    for (int i = 0; i < T * T; ++i) rms += std::pow(table[size_t(i)] / cell - geo::kBarkRelief[i] / 255.0, 2);
    rms = std::sqrt(rms / (T * T));
    std::printf("  bark set%d: mean lum %.4f, furrows %.1f degrees off vertical, height mean %.4f, relief table rms error %.4f\n", TEXSET_BARK, Lum(mean),
                grain, hm, rms);
    if (std::fabs(grain - BARK_GRAIN_DEG) > 1.5) Fail("the bark scan's furrows do not run at BARK_GRAIN_DEG");
    if (std::fabs(hm - BARK_SCAN_HMEAN) > 0.005) Fail("the bark scan's mean height differs from BARK_SCAN_HMEAN");
    if (rms > 0.006) Fail("bark_relief.h is not this scan's height map");
}

void TestBuildingMetal(const Config& cfg)
{
    const SceneGeometry scene = BuildScene(cfg);
    std::array<size_t, 4> count{};
    size_t pipes = 0;
    for (const Vertex& v : scene.mesh.vertices)
    {
        const FacadeMetalPoint q{v.pos, {v.windowRect.x, v.windowRect.y, v.windowRect.z}, v.normal.y,
                                 v.panelSize.x, v.panelPos.x, v.windowRect.z, v.extra.y, v.seed,
                                 v.material, v.flags};
        const uint set = FacadeMetalSet(q);
        if (set == TEXSET_MAX) continue;
        if (set < TEXSET_RUSTY_PAINT || set > TEXSET_CORRUGATED)
        {
            Fail("building metal routed outside scan sets 10 through 13");
            break;
        }
        ++count[set - TEXSET_RUSTY_PAINT];
        if ((v.flags & VF_LOGGIA) != 0u && set == TEXSET_RUSTY_PAINT) ++pipes;
    }
    if (std::find(count.begin(), count.end(), 0) != count.end() || pipes == 0)
        Fail("a building metal scan or loggia pipe has no matching scene vertices");
    std::printf("  building metal vertices: set10 %zu, set11 %zu, set12 %zu, set13 %zu (%zu pipe)\n",
                count[0], count[1], count[2], count[3], pipes);

    const FacadeMetalPoint door{{7.5f, 1.5f, 0.1f}, {}, 0, 3, 1.5f, 2.8f, 0.1f, 0, MAT_RUST_METAL, 0};
    const FacadeMetalPoint roof{{7.5f, 27.3f, -0.03f}, {}, 0, 0, 0, 0, 0, 0, MAT_RUST_METAL, 0};
    const FacadeMetalPoint frame{{7.5f, 2.6f, 0.05f}, {}, 0, 3, 2.7f, 2.8f, 0.05f, 0, MAT_RUST_METAL, VF_LOGGIA};
    if (FacadeMetalSet(door) != TEXSET_MAX || FacadeMetalSet(roof) != TEXSET_MAX || FacadeMetalSet(frame) != TEXSET_MAX)
        Fail("building scans must leave the door, roof and loggia frame outside the scan route");
}

} // namespace

int main(int argc, char** argv)
{
    bool suggest = false;
    fs::path assetRoot;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--suggest") suggest = true;
        else if (arg == "--asset-root" && i + 1 < argc) assetRoot = argv[++i];
        else { std::puts("albedotest [--suggest] [--asset-root project-root]"); return 1; }
    }
    const fs::path root = FindRoot();
    if (root.empty()) { std::printf("albedotest: data/scene.cfg not found above %s\n", fs::current_path().string().c_str()); return 1; }
    Config cfg;
    std::string error;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &error)) { std::printf("albedotest: %s\n", error.c_str()); return 1; }
    const bool requirePanelAssets = !assetRoot.empty();
    if (assetRoot.empty()) assetRoot = root;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    std::map<int, float3> means;
    std::map<int, bool> readable;
    int declared = 0, measured = 0, skipped = 0;
    for (const std::string& sec : cfg.SectionsWithPrefix("material."))
    {
        const geo::MaterialAlbedo declaredAlbedo = geo::MeanMaterialAlbedo(cfg, sec);
        if (!declaredAlbedo.measured) continue;
        ++declared;
        const float3 albedo = declaredAlbedo.rgb;
        const float3 tint = cfg.Vec3(sec, "tint", {1, 1, 1});
        const int tex = cfg.Int(sec, "tex", -1);
        const std::vector<float> range = cfg.List(sec, "albedo_range");
        const float lum = Lum(albedo);
        char line[256];
        if (range.size() != 2) Fail("[" + sec + "] declares albedo but no albedo_range = lo, hi (cite the measurement)");
        else if (lum < range[0] || lum > range[1])
        {
            std::snprintf(line, sizeof line, "[%s] albedo luminance %.3f is outside its measured range %.2f..%.2f", sec.c_str(), lum, range[0], range[1]);
            Fail(line);
        }
        for (float c : {albedo.x, albedo.y, albedo.z})
            if (c < 0.03f || c > 0.87f)
            {
                std::snprintf(line, sizeof line, "[%s] albedo channel %.3f is outside sRGB 50..240 (0.03..0.87 linear)", sec.c_str(), c);
                Fail(line);
            }

        // A material whose shader computes the albedo itself (ShadeFrame) ignores texture x tint; it declares the
        // luminance its shader renders, measured by review/windows/albedo_exact.py at several distances.
        const std::vector<float> shaded = cfg.List(sec, "albedo_shader");
        if (!shaded.empty())
        {
            float lo = shaded[0], hi = shaded[0];
            for (float s : shaded)
            {
                lo = std::min(lo, s);
                hi = std::max(hi, s);
                if (range.size() == 2 && (s < range[0] || s > range[1]))
                {
                    std::snprintf(line, sizeof line, "[%s] shader-measured albedo %.3f is outside its range %.2f..%.2f", sec.c_str(), s, range[0], range[1]);
                    Fail(line);
                }
                if (std::abs(s / lum - 1) > 0.10f)
                {
                    std::snprintf(line, sizeof line, "[%s] shader-measured albedo %.3f is %.1f %% off the declared %.3f", sec.c_str(), s, 100.0f * std::abs(s / lum - 1), lum);
                    Fail(line);
                }
            }
            if (hi / lo - 1 > 0.05f)
            {
                std::snprintf(line, sizeof line, "[%s] shader-measured albedo drifts %.1f %% with distance", sec.c_str(), 100.0f * (hi / lo - 1));
                Fail(line);
            }
            std::printf("  %-22s shader-measured lum %.4f..%.4f over %zu distances, target lum %.3f in %.2f..%.2f\n", sec.c_str(), lo, hi,
                        shaded.size(), lum, range.size() == 2 ? range[0] : 0.f, range.size() == 2 ? range[1] : 0.f);
            ++measured;
            continue;
        }

        float3 mean = {1, 1, 1};
        if (tex >= 0)
        {
            if (!readable.count(tex))
            {
                const std::string prefix = cfg.Str("textures", "set" + std::to_string(tex));
                const fs::path png = assetRoot / (prefix + "_diff_2k.png");
                readable[tex] = !prefix.empty() && fs::exists(png) && LinearMean(png, means[tex]);
                if (readable[tex])
                    std::printf("  texture set%d %s: linear mean (%.4f, %.4f, %.4f), luminance %.4f\n", tex,
                                png.filename().string().c_str(), means[tex].x, means[tex].y, means[tex].z, Lum(means[tex]));
            }
            if (!readable[tex]) { ++skipped; continue; }
            mean = means[tex];
        }
        ++measured;
        const float3 eff = {mean.x * tint.x, mean.y * tint.y, mean.z * tint.z};
        const float3 want = {albedo.x / mean.x, albedo.y / mean.y, albedo.z / mean.z};
        const float err = std::max({std::abs(eff.x / albedo.x - 1), std::abs(eff.y / albedo.y - 1), std::abs(eff.z / albedo.z - 1)});
        std::snprintf(line, sizeof line, "%-22s effective (%.3f, %.3f, %.3f) lum %.3f, target lum %.3f in %.2f..%.2f, b/r %.2f",
                      sec.c_str(), eff.x, eff.y, eff.z, Lum(eff), lum, range.size() == 2 ? range[0] : 0.f,
                      range.size() == 2 ? range[1] : 0.f, eff.z / std::max(eff.x, 1e-6f));
        std::printf("  %s\n", line);
        if (err > 0.02f || suggest)
        {
            if (err > 0.02f)
            {
                std::snprintf(line, sizeof line, "[%s] texture mean x tint is %.1f %% off its albedo", sec.c_str(), 100.0f * err);
                Fail(line);
            }
            std::printf("    derived: tint = %.3f, %.3f, %.3f\n", want.x, want.y, want.z);
        }
    }
    TestPanelWalls(cfg, assetRoot, requirePanelAssets);
    TestBark(cfg, assetRoot, requirePanelAssets);
    TestBuildingMetal(cfg);
    if (declared == 0) Fail("no [material.*] declares albedo");
    std::printf("albedotest: %d materials declare a measured albedo, %d checked against their texture, %d texture checks skipped "
                "(asset cache missing), %d failures\n", declared, measured, skipped, failures);
    CoUninitialize();
    return failures == 0 ? 0 : 1;
}

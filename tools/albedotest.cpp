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

// Linear-light mean of an sRGB PNG (IEC 61966-2-1 transfer), all pixels. Returns false if it cannot be read.
bool LinearMean(const fs::path& png, float3& mean)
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
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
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
    if (!ok) return false;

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

} // namespace

int main(int argc, char** argv)
{
    const bool suggest = argc > 1 && std::string(argv[1]) == "--suggest";
    const fs::path root = FindRoot();
    if (root.empty()) { std::printf("albedotest: data/scene.cfg not found above %s\n", fs::current_path().string().c_str()); return 1; }
    Config cfg;
    std::string error;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &error)) { std::printf("albedotest: %s\n", error.c_str()); return 1; }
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

        float3 mean = {1, 1, 1};
        if (tex >= 0)
        {
            if (!readable.count(tex))
            {
                const std::string prefix = cfg.Str("textures", "set" + std::to_string(tex));
                const fs::path png = root / (prefix + "_diff_2k.png");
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
    if (declared == 0) Fail("no [material.*] declares albedo");
    std::printf("albedotest: %d materials declare a measured albedo, %d checked against their texture, %d texture checks skipped "
                "(asset cache missing), %d failures\n", declared, measured, skipped, failures);
    CoUninitialize();
    return failures == 0 ? 0 : 1;
}

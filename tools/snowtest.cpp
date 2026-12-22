// snowtest.cpp - the snow material (shaders/snow.hlsli), on the CPU: part 1 of the shader is compiled here as C++, so
// these checks run the very functions the GPU runs.
//
//   1. coverage noise has no grid: the directions of its level-set crossings (where the snow edge lies) spread evenly;
//      no 5-degree bin holds more than 1.2x its share and the axis bins (0 and 90 degrees) not over 1.12x. The old
//      value noise (VNoise on an axis-aligned lattice, rebuilt here as the mutation) fails it;
//   2. the slush skirt is exactly 0 at mask 0 and exactly 1 at mask 1 for any noise and heights, and never falls as the
//      mask rises;
//   3. the wrapped diffuse term integrates to pi over the sphere for w in 0..1 (energy as Lambert's), within 0.5 %;
//   4. glints: the expected mirror area per square metre is SNOW_GLINT_P0 at every level (within 3 % over 400k
//      cells), the same cell gives the same facet every call (a still camera sees still glints), and neighbouring cells
//      are unrelated (no two adjacent cells share a facet more often than chance);
//   5. where the asset cache exists: the scans' linear luminance means match SNOW_MEAN_* within 2 %;
//   6. the ground's cover from its causes (roof_shared.h, as SnowGround in part 2 calls it): cover never falls as the
//      depth rises; thin snow lies in the scan's hollows before its tops; the edge is a ramp at least 1.5 cm of depth wide,
//      never a cut; a heating main's line is bare at the open fall, a trodden line on a lawn is not; full cover keeps
//      none of the fall. Each with a mutation the check must catch;
//   7. no large-scale noise in the ground's cover (grep on shaders/snow.hlsli): SnowGround calls no SnowNoise /
//      SnowSimplex and no vertex AO, and ApplySnow sends VF_GROUND there before its noise term. Mutations: the
//      same scan on a copy with a noise call or the branch moved after the noise must fail.
#include "shared/texset_shared.h"
#include "shared/roof_shared.h"
#include "geometry/street_snow.h"
namespace sw {
#include "../shaders/snow.hlsli"
}

#include <windows.h>
#include <wincodec.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace {
namespace fs = std::filesystem;
using namespace sw;

int failures = 0, checks = 0;
void Check(bool ok, const char* what, const std::string& detail = "")
{
    ++checks;
    if (!ok) ++failures;
    std::printf("  %s %s: %s\n", ok ? "ok  " : "FAIL", what, detail.c_str());
}
std::string Fmt(const char* f, double a = 0, double b = 0, double c = 0)
{
    char buf[256];
    std::snprintf(buf, sizeof buf, f, a, b, c);
    return buf;
}

// The mutation for check 1: value noise on an axis-aligned lattice, as weathering.hlsli's VNoise was.
float AxisValueNoise(float x, float y)
{
    const float fx = std::floor(x), fy = std::floor(y);
    auto h = [](float i, float j) { return float(TexHash(uint(int(i)) * 0x9E3779B1u ^ TexHash(uint(int(j)))) >> 8) / 16777216.0f; };
    float ux = x - fx, uy = y - fy;
    ux = ux * ux * (3 - 2 * ux);
    uy = uy * uy * (3 - 2 * uy);
    const float a = h(fx, fy) + (h(fx + 1, fy) - h(fx, fy)) * ux;
    const float b = h(fx, fy + 1) + (h(fx + 1, fy + 1) - h(fx, fy + 1)) * ux;
    return a + (b - a) * uy;
}

// Histogram (36 bins over 180 degrees) of the gradient direction where the field crosses its median, sampled on a
// fine grid; returns the largest bin over the mean and the axis bins' share over the mean.
template <class F>
void EdgeDirections(F f, float& peak, float& axis)
{
    const int n = 900;
    const float step = 0.013f, e = 0.002f;
    std::array<double, 36> bins{};
    double total = 0;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
        {
            const float x = i * step + 0.123f, y = j * step + 0.457f;
            const float v = f(x, y);
            if (std::fabs(v - 0.5f) > 0.03f) continue;   // near the edge
            const float gx = (f(x + e, y) - f(x - e, y)), gy = (f(x, y + e) - f(x, y - e));
            const float gl = std::hypot(gx, gy);
            if (gl < 1e-7f) continue;
            float ang = std::atan2(gy, gx) * 180.0f / 3.14159265f;
            if (ang < 0) ang += 180.0f;
            bins[std::min(35, int(ang / 5.0f))] += 1;
            total += 1;
        }
    const double mean = total / 36.0;
    double mx = 0;
    for (double b : bins) mx = std::max(mx, b);
    peak = float(mx / std::max(mean, 1.0));
    axis = float((bins[0] + bins[35] + bins[17] + bins[18]) / 4.0 / std::max(mean, 1.0));
}

fs::path FindRoot()
{
    for (fs::path p = fs::current_path(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.root_path()) break;
    }
    return {};
}

// Linear-light luminance mean of an sRGB PNG (IEC 61966-2-1), every pixel; false if it cannot be read.
bool LinearLum(const fs::path& png, double& lum)
{
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = SUCCEEDED(factory->CreateDecoderFromFilename(png.wstring().c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
              SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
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
    double s = 0;
    for (size_t i = 0; i < px.size(); i += 4) s += 0.2126 * lut[px[i]] + 0.7152 * lut[px[i + 1]] + 0.0722 * lut[px[i + 2]];
    lum = s / (double(w) * h);
    return true;
}
} // namespace

int main()
{
    std::printf("snowtest: shaders/snow.hlsli part 1 on the CPU\n");

    // 1. no grid in the coverage noise
    {
        float peak, axis, mPeak, mAxis;
        EdgeDirections([](float x, float y) { return SnowNoise(x, y, 0x13u); }, peak, axis);
        EdgeDirections([](float x, float y) { return 0.6f * AxisValueNoise(x, y) + 0.4f * AxisValueNoise(x * 2.03f, y * 2.03f); }, mPeak, mAxis);
        Check(peak < 1.2f && axis < 1.12f, "snow edges have no preferred direction",
              Fmt("largest 5-degree bin %.2fx its share, axis bins %.2fx", peak, axis));
        Check(mPeak >= 1.2f || mAxis >= 1.12f, "the check catches an axis-aligned lattice (mutation)", Fmt("value noise: largest bin %.2fx, axis bins %.2fx", mPeak, mAxis));
    }

    // 2. skirt limits and monotonicity
    {
        int bad0 = 0, bad1 = 0, badMono = 0;
        for (int a = 0; a <= 20; ++a)
            for (int b = 0; b <= 20; ++b)
                for (int c = 0; c <= 10; ++c)
                {
                    const float n = c / 10.0f, hG = a / 20.0f, hS = b / 20.0f;
                    bad0 += SnowSkirt(0.0f, n, hG, hS) != 0.0f;
                    bad1 += SnowSkirt(1.0f, n, hG, hS) != 1.0f;
                    float prev = -1;
                    for (int k = 0; k <= 200; ++k)
                    {
                        const float w = SnowSkirt(k / 200.0f, n, hG, hS);
                        badMono += w < prev - 1e-6f;
                        prev = w;
                    }
                }
        Check(bad0 == 0 && bad1 == 0, "slush is exactly 0 at the reach and 1 under the store", Fmt("%.0f / %.0f cases off", bad0, bad1));
        Check(badMono == 0, "slush never falls as the mask rises", Fmt("%.0f decreasing steps", badMono));
    }

    // 3. wrapped diffuse conserves energy: integral over the sphere of SnowWrap(cos) = pi (2 pi integral over cos)
    {
        float worst = 0;
        for (int k = 0; k <= 10; ++k)
        {
            const float w = k / 10.0f;
            double sum = 0;
            const int n = 200000;
            for (int i = 0; i < n; ++i)
            {
                const float c = -1.0f + 2.0f * (i + 0.5f) / n;
                sum += SnowWrap(c, w) * (2.0 / n);
            }
            worst = std::max(worst, float(std::fabs(2.0 * 3.14159265358979 * sum / 3.14159265358979 - 1.0)));
        }
        Check(worst < 0.005f, "wrapped diffuse integrates to pi (Lambert's energy) for w 0..1", Fmt("worst %.4f %%", worst * 100.0));
    }

    // 4. glints
    {
        float worst = 0;
        for (int level = 0; level <= 6; ++level)
        {
            double area = 0;
            const int n = 400000;
            for (int i = 0; i < n; ++i)
            {
                float tx, ty;
                area += SnowGlint(SnowCellHash(float(i % 997), float(i / 997), 7.0f, float(level)), float(level), tx, ty);
            }
            worst = std::max(worst, float(std::fabs(area / n / SNOW_GLINT_P0 - 1.0)));
        }
        Check(worst < 0.03f, "mirror area per cell is the same at every distance (level 0..6)", Fmt("worst %.2f %%", worst * 100.0));
        int same = 0, diff = 0, present = 0;
        for (int i = 0; i < 20000; ++i)
        {
            float ax, ay, bx, by, cx, cy;
            const float ca = SnowGlint(SnowCellHash(float(i), 3.0f, -2.0f, 0.0f), 0.0f, ax, ay);
            const float cb = SnowGlint(SnowCellHash(float(i), 3.0f, -2.0f, 0.0f), 0.0f, bx, by);
            const float cc = SnowGlint(SnowCellHash(float(i + 1), 3.0f, -2.0f, 0.0f), 0.0f, cx, cy);
            diff += (ca != cb || ax != bx || ay != by);
            if (ca > 0 && cc > 0) same += std::fabs(ax - cx) < 0.02f && std::fabs(ay - cy) < 0.02f;
            present += ca > 0;
        }
        Check(diff == 0, "a cell gives the same facet every call (still camera, still glints)", Fmt("%.0f differ", diff));
        Check(present > 20000 * SNOW_GLINT_P0 * 0.8 && present < 20000 * SNOW_GLINT_P0 * 1.2 && same < 5,
              "facets are sparse and neighbours unrelated", Fmt("%.0f of 20000 cells, %.0f neighbour pairs alike", present, same));
    }

    // 5. scan means
    {
        const fs::path root = FindRoot();
        const fs::path dir = root / "assets" / "third_party" / "polyhaven";
        struct Scan { const char* name; float declared; };
        const Scan scans[] = {{"snow_02", SNOW_MEAN_02}, {"snow_03", SNOW_MEAN_03}, {"asphalt_snow", SNOW_MEAN_AS}};
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (const Scan& s : scans)
        {
            const fs::path png = dir / s.name / (std::string(s.name) + "_diff_2k.png");
            double lum = 0;
            if (root.empty() || !fs::exists(png) || !LinearLum(png, lum))
            {
                std::printf("  skip %s: no asset cache here\n", s.name);
                continue;
            }
            Check(std::fabs(lum / s.declared - 1.0) < 0.02, (std::string("SNOW_MEAN of ") + s.name).c_str(),
                  Fmt("measured %.4f, declared %.4f", lum, s.declared));
        }
    }

    // 6. the ground's cover from its causes
    {
        std::printf("[6] ground cover from its causes (roof_shared.h)\n");
        using CoverFn = std::function<float(float, float)>;
        const CoverFn real = [](float d, float gr) { return SnowCoverFromDepth(d, gr); };
        const CoverFn cut = [](float d, float gr) { return d * (0.55f + 0.9f * gr) > 0.03f ? 1.0f : 0.0f; };   // mutation: a hard edge
        const CoverFn tops = [](float d, float gr) { return SnowCoverFromDepth(d, 1.0f - gr); };              // mutation: tops first
        auto monotone = [](const CoverFn& f) {
            int bad = 0;
            for (int g = 0; g <= 10; ++g)
            {
                float prev = -1.0f;
                for (int i = 0; i <= 400; ++i)
                {
                    const float c = f(0.0005f * static_cast<float>(i), 0.1f * static_cast<float>(g));
                    if (c < prev - 1e-6f) ++bad;
                    prev = c;
                }
            }
            return bad;
        };
        auto rampWidth = [](const CoverFn& f, float gr) {   // depth from 5 % to 95 % cover (m)
            float d5 = -1, d95 = -1;
            for (int i = 0; i <= 4000; ++i)
            {
                const float d = 0.00005f * static_cast<float>(i), c = f(d, gr);
                if (d5 < 0 && c >= 0.05f) d5 = d;
                if (d95 < 0 && c >= 0.95f) d95 = d;
            }
            return d95 - d5;
        };
        // Hollows first: thin snow covers more where the scan is low (grain = 1 - height, as SnowGround passes it).
        auto hollowsFirst = [](const CoverFn& f) {
            int wrong = 0;
            for (int i = 1; i <= 30; ++i)
            {
                const float d = 0.001f * static_cast<float>(i);
                if (f(d, 1.0f - 0.1f) < f(d, 1.0f - 0.9f)) ++wrong;
            }
            return wrong;
        };
        Check(monotone(real) == 0, "ground cover never falls as the depth rises", Fmt("%d steps", monotone(real)));
        float narrow = 1.0f;
        for (int g = 0; g <= 10; ++g) narrow = std::min(narrow, rampWidth(real, 0.1f * static_cast<float>(g)));
        Check(narrow >= 0.015f, "the snow edge is a ramp >= 1.5 cm of depth wide, not a cut", Fmt("narrowest %.1f cm", narrow * 100.0f));
        Check(rampWidth(cut, 0.5f) < 0.015f, "the ramp check catches a hard threshold (mutation)", Fmt("%.2f cm", rampWidth(cut, 0.5f) * 100.0f));
        Check(hollowsFirst(real) == 0, "thin snow lies in the scan's hollows before its tops", Fmt("%d depths wrong", hollowsFirst(real)));
        Check(hollowsFirst(tops) > 0, "the hollows check catches tops-first grain (mutation)");
        // The default scene: [weather] snow 0.35 on the open fall, open ground's thin wind crust (exposure 0.3).
        const float fall = SNOW_FALL_DEPTH_M * 0.35f;
        auto mainBare = [&](float meltFactor) { return real(SnowDepthFromCauses(0.0f, 0.3f, meltFactor * 0.95f, 0.0f) * fall, 1.0f) == 0.0f; };
        Check(mainBare(1.0f), "a heating main's line (melt 0.95) is bare at the default fall, even in the hollows");
        Check(!mainBare(0.0f), "the bare-line check catches a melt that does nothing (mutation)");
        auto lawnLine = [&](float wear) { return real(SnowDepthFromCauses(0.0f, 0.3f, 0.0f, wear) * fall, 1.0f); };
        Check(lawnLine(0.85f) > 0.0f && lawnLine(0.85f) < real(fall * 0.724f, 1.0f), "a trodden lawn line keeps packed snow in its hollows, less than the lawn",
              Fmt("%.2f vs %.2f", lawnLine(0.85f), real(fall * 0.724f, 1.0f)));
        Check(SnowDepthUnderCover(1.0f, 1.0f) == 0.0f && SnowDepthUnderCover(2.0f, 0.0f) == 2.0f && SnowDepthUnderCover(1.0f, 0.25f) == 0.75f,
              "cover keeps none of the fall under a slab, all of it in the open, the rest in between");
    }

    // 7. no large-scale noise in the ground's cover (grep)
    {
        std::printf("[7] the ground's cover has no noise term (shaders/snow.hlsli)\n");
        const fs::path root = FindRoot();
        std::string src;
        if (!root.empty())
        {
            std::ifstream in(root / "shaders" / "snow.hlsli", std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            src = ss.str();
        }
        auto body = [](const std::string& t, const std::string& head) {
            const size_t a = t.find(head);
            if (a == std::string::npos) return std::string();
            const size_t b = t.find("\n}\n", a);
            return t.substr(a, b == std::string::npos ? std::string::npos : b - a);
        };
        auto clean = [&](const std::string& t) {
            const std::string g = body(t, "float SnowGround(PixelIn");
            const std::string a = body(t, "float ApplySnow(PixelIn");
            if (g.empty() || a.empty()) return false;
            for (const char* bad : {"SnowNoise(", "SnowSimplex(", "pin.ao"})
                if (g.find(bad) != std::string::npos) return false;
            const size_t branch = a.find("return SnowGround("), noise = a.find("SnowNoise(");
            return branch != std::string::npos && (noise == std::string::npos || branch < noise);
        };
        if (src.empty())
            Check(false, "shaders/snow.hlsli readable", "not found");
        else
        {
            Check(clean(src), "SnowGround has no noise or AO term, and ApplySnow returns it before its own noise");
            Check(src.find("#define KERB_TOP -8.0 ") != std::string::npos && sw::geo::kKerbTop == -8.0f,
                  "the kerb top mark is the same number in the shader and the scene", "KERB_TOP != kKerbTop");
            Check(src.find("#define BED_EARTH -9.0 ") != std::string::npos && sw::geo::kBedEarth == -9.0f,
                  "the flower bed mark is the same number in the shader and the scene", "BED_EARTH != kBedEarth");
            Check(src.find("#define GROUND_STEP_FACE -7.0 ") != std::string::npos && sw::geo::kGroundStepFace == -7.0f,
                  "the ground step mark is the same number in the shader and the scene", "GROUND_STEP_FACE != kGroundStepFace");
            std::string m1 = src;
            const size_t at = m1.find("float SnowGround(PixelIn");
            m1.insert(m1.find("{", at) + 1, "\n    float n = SnowNoise(pin.wpos.x, pin.wpos.z, 1u);");
            Check(!clean(m1), "the grep catches a noise call in SnowGround (mutation)");
            std::string m2 = src;
            const size_t ap = m2.find("float ApplySnow(PixelIn");
            const size_t br = m2.find("    if (ground && SnowGroundMapOn()) return SnowGround(", ap);
            Check(ap != std::string::npos && br != std::string::npos, "the ground branch is where the mutation looks for it");
            if (ap == std::string::npos || br == std::string::npos) return 1;
            const size_t eol = m2.find('\n', br);
            const std::string line = m2.substr(br, eol - br + 1);
            m2.erase(br, line.size());
            m2.insert(m2.find('\n', m2.find("SnowNoise(xz.x * 0.8", ap)) + 1, line);
            Check(!clean(m2), "the grep catches the ground branch after the noise term (mutation)");
        }
    }

    std::printf("snowtest: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

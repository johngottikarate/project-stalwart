// texsettest.cpp - checks the texture-set contract (src/shared/texset_shared.h) on the CPU, with the same code the
// shaders compile: the slot layout, ScanUv's determinism and orientation spread, that ScanNormal is the exact
// tangent-frame transform of ScanApply's uv map (against a finite difference of a height field), and HeightBlend's
// limits, monotonicity and symmetry. With the asset cache present (or --assets <dir>) it also checks that every
// [textures] set of data/scene.cfg has its maps on disk.
#include "config.h"
#include "shared/shader_shared.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace sw;

namespace {

int checks = 0;
int failures = 0;

void Check(bool ok, const char* label, const std::string& detail = {})
{
    ++checks;
    if (ok) return;
    ++failures;
    std::printf("  FAIL: %s%s%s\n", label, detail.empty() ? "" : ": ", detail.c_str());
}

// ---- slots ---------------------------------------------------------------------------------------------------------
void TestSlots()
{
    // Every fixed slot named in shader_shared.h, which must sit outside the texture-set range and the legacy range.
    const std::array<uint32_t, 18> fixed = {SLOT_VERTICES, SLOT_MATERIALS, SLOT_LIGHTS, SLOT_SHADOWMAP, SLOT_SCENE_HDR,
                                            SLOT_SKY, SLOT_SCENE_DEPTH, SLOT_LAMP_SHADOW, SLOT_BLOOM_QUARTER,
                                            SLOT_BLOOM_SIXTEENTH, SLOT_LAMP_SHADOW_DATA, SLOT_BAKE, SLOT_PPR_INDEX_UAV,
                                            SLOT_PPR_INDEX_SRV, SLOT_SCENE_HDR_UAV, SLOT_AA_GLOW, SLOT_SCENE_HDR_MS,
                                            SLOT_SCENE_DEPTH_MS};
    std::set<uint32_t> used;
    for (uint32_t s : fixed)
    {
        Check(s < SLOT_TEXSET_BASE, "fixed slot below the texture sets", std::to_string(s));
        Check(s < SLOT_TEXSET_LEGACY_BEGIN || s >= SLOT_TEXSET_LEGACY_END, "fixed slot outside the reserved 8..18",
              std::to_string(s));
        used.insert(s);
    }
    Check(used.size() == 18, "the 18 fixed slots are distinct", std::to_string(used.size()));
    std::set<uint32_t> texSlots;
    for (uint32_t s = 0; s < TEXSET_MAX; ++s)
        for (uint32_t k = 0; k < TEXSET_MAPS; ++k)
        {
            const uint32_t slot = TexSetSlot(s, k);
            if (slot >= SLOT_COUNT || used.count(slot) || slot < SLOT_TEXSET_BASE)
                Check(false, "texture-set slot inside its range", "set " + std::to_string(s) + " map " + std::to_string(k));
            texSlots.insert(slot);
        }
    Check(texSlots.size() == TEXSET_MAX * TEXSET_MAPS, "every (set, map) has its own slot");
    Check(*texSlots.begin() == SLOT_TEXSET_BASE && *texSlots.rbegin() == SLOT_COUNT - 1, "the sets fill the heap's end",
          std::to_string(*texSlots.begin()) + ".." + std::to_string(*texSlots.rbegin()));
    Check(SLOT_COUNT == 32 + 4 * TEXSET_MAX, "SLOT_COUNT = 32 + 4 * TEXSET_MAX", std::to_string(SLOT_COUNT));
    Check(TEXSET_PRECAST == 0 && TEXSET_CONCRETE == 1 && TEXSET_RUST == 2 && TEXSET_ASPHALT == 3,
          "the first four set ids are unchanged");
}

// ---- ScanUv -------------------------------------------------------------------------------------------------------
// A smooth, non-symmetric test height field in image axes e = (u, -v) (normal-map xy axes).
double Height(double ex, double ey)
{
    return 0.03 * std::sin(6.1 * ex + 0.7) + 0.02 * std::cos(4.3 * ey - 1.1) + 0.015 * std::sin(3.0 * ex + 5.0 * ey);
}
// Its normal-map xy (unnormalised, z = 1): n = (-dh/dex, -dh/dey).
void HeightNormal(double ex, double ey, double& nx, double& ny)
{
    nx = -(0.03 * 6.1 * std::cos(6.1 * ex + 0.7) + 0.015 * 3.0 * std::cos(3.0 * ex + 5.0 * ey));
    ny = -(-0.02 * 4.3 * std::sin(4.3 * ey - 1.1) + 0.015 * 5.0 * std::cos(3.0 * ex + 5.0 * ey));
}

void TestScanUv()
{
    // Determinism: the same seed gives the same frame, bit for bit; the frame is orthogonal with det +-1.
    std::array<int, 8> counts{};
    const int n = 80000;
    int diffNeighbours = 0;
    uint32_t prev = 99;
    double offsetSum[2] = {0, 0};
    for (int i = 0; i < n; ++i)
    {
        const float seed = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        const ScanFrame a = ScanUvFrame(seed, SCAN_ALL), b = ScanUvFrame(seed, SCAN_ALL);
        if (std::memcmp(&a, &b, sizeof a) != 0) Check(false, "ScanUvFrame is deterministic", std::to_string(seed));
        if (a.orientation > 7u) { Check(false, "orientation in 0..7"); continue; }
        ++counts[a.orientation];
        diffNeighbours += a.orientation != prev;
        prev = a.orientation;
        offsetSum[0] += a.ox;
        offsetSum[1] += a.oy;
        if (a.ox < 0.0f || a.ox >= 1.0f || a.oy < 0.0f || a.oy >= 1.0f) Check(false, "offset in [0, 1)");
        const float det = a.m00 * a.m11 - a.m01 * a.m10;
        const float c0 = a.m00 * a.m00 + a.m10 * a.m10, c1 = a.m01 * a.m01 + a.m11 * a.m11, d = a.m00 * a.m01 + a.m10 * a.m11;
        if (std::abs(std::abs(det) - 1.0f) > 0 || c0 != 1.0f || c1 != 1.0f || d != 0.0f)
            Check(false, "the frame is a rotation or reflection", std::to_string(a.orientation));
        if ((det < 0.0f) != ((a.orientation & 4u) != 0u)) Check(false, "mirror bit flips the handedness");
    }
    // Even use: each of the 8 orientations within 4 % of n / 8 (binomial sigma is about 1 %).
    for (int o = 0; o < 8; ++o)
    {
        const double share = counts[o] * 8.0 / n;
        Check(std::abs(share - 1.0) < 0.04, "orientation evenly used", "o=" + std::to_string(o) + " share " + std::to_string(share));
    }
    std::printf("  orientations over %d seeds:", n);
    for (int c : counts) std::printf(" %d", c);
    std::printf("; neighbouring seeds differ %.1f %%\n", 100.0 * diffNeighbours / n);
    Check(diffNeighbours > n * 0.8, "neighbouring seeds rarely share an orientation (expected 7/8 differ)");
    Check(std::abs(offsetSum[0] / n - 0.5) < 0.01 && std::abs(offsetSum[1] / n - 0.5) < 0.01, "offsets average 0.5");

    // Flags: no rotation keeps every frame's "down" down; none at all is the identity.
    for (int i = 0; i < 2000; ++i)
    {
        const float seed = static_cast<float>(i) / 2000.0f;
        const ScanFrame up = ScanUvFrame(seed, SCAN_UPRIGHT);
        if (up.m10 != 0.0f || up.m01 != 0.0f || up.m11 != 1.0f) Check(false, "SCAN_UPRIGHT keeps v (down) down");
        const ScanFrame id = ScanUvFrame(seed, 0u);
        if (id.m00 != 1.0f || id.m11 != 1.0f || id.m01 != 0.0f || id.m10 != 0.0f || id.ox != 0.0f || id.oy != 0.0f)
            Check(false, "flags 0 is the identity");
        const float2 uv = {0.37f + seed, -1.25f * seed};
        const float2 p = ScanUv(uv, seed), q = ScanApply(ScanUvFrame(seed, SCAN_ALL), uv);
        if (p.x != q.x || p.y != q.y) Check(false, "ScanUv = ScanApply(ScanUvFrame(seed, SCAN_ALL))");
    }

    // ScanNormal against a finite difference: the surface's height H(uv) = h(e'), e' = S (M uv + o), S = diag(1, -1).
    // The surface normal xy in the surface's own image axes e = S uv is -grad_e H; ScanNormal must give it from the
    // map's normal at e'.
    double worst = 0.0;
    for (uint32_t o = 0; o < 8; ++o)
    {
        const ScanFrame f = ScanFrameOf(o, 0.31f, 0.77f);
        for (int s = 0; s < 64; ++s)
        {
            const double ex = 0.1 + 0.037 * s, ey = -0.4 + 0.023 * s;   // surface point in image axes (small: float uv)
            auto H = [&](double x, double y) {
                const float2 uv = {static_cast<float>(x), static_cast<float>(-y)};
                const float2 t = ScanApply(f, uv);
                return Height(t.x, -static_cast<double>(t.y));
            };
            const double eps = 1e-3;
            const double fx = -(H(ex + eps, ey) - H(ex - eps, ey)) / (2 * eps);
            const double fy = -(H(ex, ey + eps) - H(ex, ey - eps)) / (2 * eps);
            const float2 t = ScanApply(f, float2(static_cast<float>(ex), static_cast<float>(-ey)));
            double nx, ny;
            HeightNormal(t.x, -static_cast<double>(t.y), nx, ny);
            const float3 r = ScanNormal(f, float3(static_cast<float>(nx), static_cast<float>(ny), 1.0f));
            worst = std::max({worst, std::abs(r.x - fx), std::abs(r.y - fy)});
            if (r.z != 1.0f) Check(false, "ScanNormal keeps z");
        }
    }
    std::printf("  ScanNormal vs finite difference: worst |error| %.2e over 8 orientations x 64 points\n", worst);
    Check(worst < 5e-5, "ScanNormal matches the finite-difference normal", std::to_string(worst));
}

// ---- HeightBlend ---------------------------------------------------------------------------------------------------
void TestHeightBlend()
{
    const float hs[] = {0.0f, 0.1f, 0.33f, 0.5f, 0.71f, 0.9f, 1.0f};
    const float cs[] = {0.0f, 0.5f, 1.0f, 2.0f, 8.0f, 64.0f};
    for (float hA : hs)
        for (float hB : hs)
            for (float c : cs)
            {
                if (HeightBlend(hA, hB, 0.0f, c) != 0.0f) Check(false, "mask 0 gives 0");
                if (HeightBlend(hA, hB, 1.0f, c) != 1.0f) Check(false, "mask 1 gives 1");
                if (HeightBlend(hA, hB, -0.3f, c) != 0.0f || HeightBlend(hA, hB, 1.7f, c) != 1.0f)
                    Check(false, "mask clamps to 0..1");
                float prevW = -1.0f;
                for (int i = 0; i <= 100; ++i)
                {
                    const float m = i / 100.0f;
                    const float w = HeightBlend(hA, hB, m, c);
                    if (w < 0.0f || w > 1.0f) Check(false, "weight in 0..1");
                    if (w < prevW - 1e-6f) Check(false, "weight never falls as the mask rises");
                    prevW = w;
                    const float sym = 1.0f - HeightBlend(hB, hA, 1.0f - m, c);
                    if (std::abs(w - sym) > 1e-5f) Check(false, "swapping the layers mirrors the blend");
                }
                // Higher B wins more at the same mask.
                if (hB > hA && HeightBlend(hA, hB, 0.5f, c) < HeightBlend(hB, hA, 0.5f, c)) Check(false, "the higher layer shows first");
            }
    Check(HeightBlend(0.4f, 0.4f, 0.5f, 8.0f) == 0.5f, "equal heights, mask 0.5: half and half");
    Check(HeightBlend(0.2f, 0.8f, 0.5f, 8.0f) == 1.0f && HeightBlend(0.8f, 0.2f, 0.5f, 8.0f) == 0.0f,
          "at mask 0.5 a crisp blend picks the higher layer");
    // The transition narrows with contrast: count mask steps strictly between 0 and 1.
    auto band = [](float c) { int k = 0; for (int i = 1; i < 1000; ++i) { float w = HeightBlend(0.3f, 0.6f, i / 1000.0f, c); k += w > 0.0f && w < 1.0f; } return k; };
    Check(band(16.0f) < band(2.0f) && band(2.0f) < band(0.5f), "higher contrast, narrower edge",
          std::to_string(band(16.0f)) + " < " + std::to_string(band(2.0f)) + " < " + std::to_string(band(0.5f)));
}

// ---- scene.cfg [textures] -------------------------------------------------------------------------------------------
fs::path FindRoot()
{
    for (fs::path p = fs::current_path(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.root_path()) break;
    }
    return {};
}

void TestConfig(const fs::path& assetRoot)
{
    const fs::path root = FindRoot();
    if (root.empty()) { std::printf("  data/scene.cfg not found: [textures] not checked\n"); return; }
    Config cfg;
    if (!cfg.Load((root / "data" / "scene.cfg").string())) { Check(false, "load data/scene.cfg"); return; }
    uint32_t sets = 0;
    while (sets < TEXSET_MAX && cfg.Has("textures", "set" + std::to_string(sets))) ++sets;
    Check(sets >= TEXSET_COUNT, "[textures] has every required set (TEXSET_COUNT)", std::to_string(sets) + " sets");
    Check(sets == TEXSET_BARK + 1, "[textures] lists every TEXSET_* id", std::to_string(sets) + " sets");
    const char* expect[] = {"precast_concrete_wall", "concrete_wall_008", "rusty_metal_02", "asphalt_02", "snow_02", "snow_03",
                            "asphalt_snow", "concrete_panels", "preconcrete_wall_001", "concrete_wall_006",
                            "rusty_painted_metal", "painted_metal_shutter", "metal_plate", "rusty_corrugated_iron",
                            "wood_peeling_paint_weathered", "weathered_pvc_tank", "plywood", "tarred_gravel",
                            "concrete_floor_worn_001", "dirt", "cotton_jersey", "glass_imperfections", "bark_willow"};
    static_assert(std::size(expect) == TEXSET_COUNT, "one expected scan per TEXSET_* id: add the new set here too");
    int present = 0, heights = 0;
    for (uint32_t s = 0; s < sets && s < std::size(expect); ++s)
    {
        const std::string prefix = cfg.Str("textures", "set" + std::to_string(s));
        const std::string id = fs::path(prefix).filename().string();
        Check(id == expect[s], "set id matches its TEXSET_* name", "set" + std::to_string(s) + " = " + id);
        bool all = true;
        const fs::path assets = assetRoot.empty() ? root : assetRoot;
        for (const char* map : {"_diff_2k.png", "_nor_gl_2k.png", "_arm_2k.png"}) all &= fs::exists(assets / (prefix + map));
        present += all;
        heights += fs::exists(assets / (prefix + "_disp_2k.png"));
    }
    // CI has no asset cache: the maps are checked only where at least one set is on disk.
    if (present > 0) Check(present == static_cast<int>(sets), "every set has its three colour maps on disk",
                           std::to_string(present) + " of " + std::to_string(sets));
    std::printf("  [textures]: %u sets, %d with maps on disk, %d with a height map\n", sets, present, heights);
}

} // namespace

// texsettest [--assets <dir>]: look for the maps under <dir> (a checkout with the asset cache) instead of this one.
int main(int argc, char** argv)
{
    fs::path assetRoot;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--assets") assetRoot = argv[++i];
    const auto start = std::chrono::steady_clock::now();
    TestSlots();
    TestScanUv();
    TestHeightBlend();
    TestConfig(assetRoot);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    std::printf("texsettest: %d checks, %d failed (%.1f ms)\n", checks, failures, elapsed.count());
    return failures == 0 ? 0 : 1;
}

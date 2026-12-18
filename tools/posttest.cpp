// posttest.cpp - CPU checks for the shared bloom blend and the shader filter math.
#include "config.h"
#include "shared/post_bloom.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <system_error>

namespace {

int checks = 0;
int failures = 0;

void CheckNear(const char* label, double actual, double expected, double tolerance = 1e-12)
{
    ++checks;
    if (std::abs(actual - expected) <= tolerance) return;
    ++failures;
    std::printf("  FAIL: %s: got %.12g, expected %.12g\n", label, actual, expected);
}

// shaders/bloom.hlsl:24-28, 32-40 and 48-52. SV_Position is at the
// destination pixel centre. Convert normalized UV to source texel space.
int TentWeight(int tap) { return 2 - std::abs(tap); }

double SourcePosition(int dstPixel, int srcSize, int dstSize, int tap)
{
    return (dstPixel + 0.5) * srcSize / dstSize - 0.5 + 1.75 * tap;
}

int TentTotal()
{
    int total = 0;
    for (int tap = -1; tap <= 1; ++tap)
        total += TentWeight(tap);
    return total;
}

double LinearClampImpulse(double position, int srcSize, int pixel)
{
    // shaders/bloom.hlsl:39 and shaders/common.hlsli:14: sClamp is linear clamp.
    const int left = static_cast<int>(std::floor(position));
    const double fraction = position - left;
    const double leftValue = std::clamp(left, 0, srcSize - 1) == pixel ? 1.0 : 0.0;
    const double rightValue = std::clamp(left + 1, 0, srcSize - 1) == pixel ? 1.0 : 0.0;
    return std::lerp(leftValue, rightValue, fraction);
}

double AxisImpulseEnergy(int srcSize, int pixel)
{
    const int dstSize = std::max(srcSize / 4, 1);
    double outputSum = 0;
    for (int dst = 0; dst < dstSize; ++dst)
        for (int tap = -1; tap <= 1; ++tap)
            outputSum += TentWeight(tap) * LinearClampImpulse(SourcePosition(dst, srcSize, dstSize, tap), srcSize, pixel);
    // Compare energy in source-pixel units. Each output texel covers srcSize/dstSize per axis.
    return outputSum * srcSize / (dstSize * TentTotal());
}

void TestDownsample()
{
    const int axisWeight = TentTotal();
    CheckNear("normalized 2D tent weight", axisWeight * axisWeight / 16.0, 1.0);
    CheckNear("firefly damping is disabled", POST_BLOOM_FIREFLY, 0.0);

    // shaders/bloom.hlsl:39-52. Linear clamp always returns the same value from
    // a flat field. Take unit exposure, so the weighted normalization preserves it.
    for (const double luma : {0.0, 0.05, 50.0})
    {
        double weighted = 0.0;
        double totalWeight = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
            {
                const double weight = TentWeight(x) * TentWeight(y) / (1.0 + POST_BLOOM_FIREFLY * luma);
                weighted += luma * weight;
                totalWeight += weight;
            }
        CheckNear("flat downsample preserves luminance", weighted / totalWeight, luma);
    }

    // With firefly damping off, the 2D impulse response is the product of the
    // two axis responses. Check all integer positions including clamped edges.
    // A sub-pixel impulse is a bilinear splat over adjacent texels, so linearity
    // extends the result to every fractional phase on the exact 4:1 grid.
    constexpr int extent = 32;
    std::array<double, extent> response{};
    for (int pixel = 0; pixel < extent; ++pixel)
    {
        response[pixel] = AxisImpulseEnergy(extent, pixel);
        CheckNear("4:1 axis impulse energy", response[pixel], 1.0);
    }
    constexpr int phases = 64;
    for (int x = 12; x < 16; ++x)
        for (int y = 12; y < 16; ++y)
            for (int phaseX = 0; phaseX < phases; ++phaseX)
                for (int phaseY = 0; phaseY < phases; ++phaseY)
                {
                    const double horizontal = std::lerp(response[x], response[x + 1], static_cast<double>(phaseX) / phases);
                    const double vertical = std::lerp(response[y], response[y + 1], static_cast<double>(phaseY) / phases);
                    CheckNear("4:1 sub-pixel impulse energy", horizontal * vertical, 1.0);
                }

    // Floor division in bloom.hlsl:27 gives 33 -> 8 and changes the sampling
    // grid. Flat-field normalization still holds, but exact impulse energy does not.
    CheckNear("33-to-8 axis edge impulse (known non-4:1 limit)", AxisImpulseEnergy(33, 0), 1.03125);
}

void TestCompositeAndReconstruction()
{
    CheckNear("k = 0 returns scene", sw::PostBloomComposite(2.0f, 8.0f, 0.0f), 2.0);
    CheckNear("k = 1 returns bloom", sw::PostBloomComposite(2.0f, 8.0f, 1.0f), 8.0);
    CheckNear("bloom level weights", POST_BLOOM_QUARTER_WEIGHT + POST_BLOOM_SIXTEENTH_WEIGHT, 1.0);

    for (int phase = 0; phase <= 1024; ++phase)
    {
        const double f = static_cast<double>(phase) / 1024;
        CheckNear("flat composite", sw::PostBloomComposite(6.25f, 6.25f, static_cast<float>(f)), 6.25);

        // shaders/post.hlsl:68-83, SampleBloom. Check the four cubic weights
        // and the grouped bilinear fetch weights used by the separable filter.
        const double f2 = f * f;
        const double f3 = f2 * f;
        const double oneMinusF = 1.0 - f;
        const std::array weights{
            oneMinusF * oneMinusF * oneMinusF / 6.0,
            (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0,
            (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0,
            f3 / 6.0,
        };
        CheckNear("cubic B-spline weight sum", std::accumulate(weights.begin(), weights.end(), 0.0), 1.0);
        const double lower = weights[0] + weights[1];
        const double upper = weights[2] + weights[3];
        CheckNear("paired bilinear weight sum", lower + upper, 1.0);
    }
}

void TestConfig()
{
    // CMakeLists.txt builds frame_setup.cpp into stalwart, outside stalwart_core.
    // Use the real Config parser and mirror ReadEngineSettings at frame_setup.cpp:25.
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path() / ("stalwart-posttest-" + std::to_string(stamp));
    if (!std::filesystem::create_directory(directory))
    {
        CheckNear("create temporary config directory", 0, 1);
        return;
    }
    const auto path = directory / "post.cfg";
    struct Case { const char* entry; float expected; const char* label; };
    const Case inputs[]{
        {"", static_cast<float>(POST_BLOOM_BLEND), "missing blend uses shared default"},
        {"bloom_blend = -0.5\n", 0.0f, "blend clamps to zero"},
        {"bloom_blend = 0.25\n", 0.25f, "blend passes through in range"},
        {"bloom_blend = 1.5\n", 1.0f, "blend clamps to one"},
    };
    for (const auto& input : inputs)
    {
        std::ofstream(path) << "[post]\n" << input.entry;
        sw::Config cfg;
        if (!cfg.Load(path.string()))
        {
            CheckNear("load temporary bloom config", 0, 1);
            break;
        }
        const float blend = std::clamp(cfg.Num("post", "bloom_blend", static_cast<float>(POST_BLOOM_BLEND)), 0.0f, 1.0f);
        CheckNear(input.label, blend, input.expected);
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    std::filesystem::remove(directory, error);
}

} // namespace

int main()
{
    const auto start = std::chrono::steady_clock::now();
    TestCompositeAndReconstruction();
    TestDownsample();
    TestConfig();
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    std::printf("posttest: %d checks, %d failed (%.3f ms)\n", checks, failures, elapsed.count());
    return failures == 0 ? 0 : 1;
}

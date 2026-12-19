// bc_encode.h - unsigned BC4 and BC5 endpoint fitting for texture-set mips.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace sw::bc {

using Indices = std::array<int, 16>;

struct ScalarBlock
{
    int a = 0, b = 0;
    Indices index{};
    int error = std::numeric_limits<int>::max();
};

inline ScalarBlock ScoreBc4(const std::array<int, 16>& src, int a, int b)
{
    ScalarBlock fit{a, b, {}, 0};
    const int steps = a > b ? 7 : 5;
    int palette[8] = {a, b, 0, 0, 0, 0, 0, 255};
    for (int j = 1; j < steps; ++j)
        palette[j + 1] = ((steps - j) * a + j * b) / steps;
    const float scale = a == b ? 0.0f : static_cast<float>(steps) / static_cast<float>(b - a);
    for (size_t i = 0; i < src.size(); ++i)
    {
        const int guess = std::clamp(int(static_cast<float>(src[i] - a) * scale + 0.5f), 0, steps);
        int bestIndex = 0, bestError = 256;
        auto tryIndex = [&](int j) {
            const int d = std::abs(src[i] - palette[j]);
            if (d < bestError) { bestIndex = j; bestError = d; }
        };
        for (int j = std::max(0, guess - 1); j <= std::min(steps, guess + 1); ++j)
            tryIndex(j == 0 ? 0 : (j == steps ? 1 : j + 1));
        if (steps == 5)
        {
            tryIndex(6);
            tryIndex(7);
        }
        fit.index[i] = bestIndex;
        fit.error += bestError * bestError;
    }
    return fit;
}

inline ScalarBlock RefineBc4(const std::array<int, 16>& src, ScalarBlock best)
{
    const int steps = best.a > best.b ? 7 : 5;
    int aa = 0, ab = 0, bb = 0, ax = 0, bx = 0;
    for (size_t i = 0; i < src.size(); ++i)
    {
        const int j = best.index[i];
        if (steps == 5 && j >= 6) continue;
        const int b = j == 0 ? 0 : (j == 1 ? steps : j - 1);
        const int a = steps - b;
        aa += a*a; ab += a*b; bb += b*b;
        ax += a*src[i]; bx += b*src[i];
    }
    const int det = aa*bb - ab*ab;
    if (det == 0) return best;
    const double scale = double(steps) / det;
    const int a = std::clamp(int(std::lround((ax*bb - bx*ab)*scale)), 0, 255);
    const int b = std::clamp(int(std::lround((bx*aa - ax*ab)*scale)), 0, 255);
    for (int da = -1; da <= 1; ++da)
        for (int db = -1; db <= 1; ++db)
        {
            const int qa = std::clamp(a+da,0,255), qb = std::clamp(b+db,0,255);
            if ((qa > qb) != (steps == 7)) continue;
            const ScalarBlock fit = ScoreBc4(src, qa, qb);
            if (fit.error < best.error) best = fit;
        }
    return best;
}

inline void EncodeBc4(const std::array<int, 16>& src, uint8_t* dst)
{
    const auto [minIt, maxIt] = std::minmax_element(src.begin(), src.end());
    const int lo = *minIt, hi = *maxIt;
    if (hi-lo <= 7)
    {
        // Endpoints seven codes apart produce every integer between them.
        const int a = std::max(7,hi), b = a-7;
        uint64_t bits = static_cast<uint64_t>(a | (b << 8));
        for (size_t i=0;i<src.size();++i)
        {
            const int j = a-src[i];
            const int index = j == 0 ? 0 : (j == 7 ? 1 : j+1);
            bits |= static_cast<uint64_t>(index) << (16+3*i);
        }
        for (unsigned i=0;i<8;++i) dst[i]=static_cast<uint8_t>(bits>>(i*8));
        return;
    }
    ScalarBlock best;
    for (int mode = 0; mode < 2; ++mode)
    {
        ScalarBlock local;
        const int delta = std::max(1, (hi - lo) / 14);
        for (int l = -1; l <= 2; ++l)
            for (int h = -1; h <= 2; ++h)
            {
                const int low = std::clamp(lo + l * delta, 0, 255);
                const int high = std::clamp(hi - h * delta, 0, 255);
                if (high < low) continue;
                const auto candidate = ScoreBc4(src, mode == 0 ? high : low, mode == 0 ? low : high);
                if (candidate.error < local.error) local = candidate;
            }
        if (local.error > 6) local = RefineBc4(src, local);
        if (local.error < best.error) best = local;
        if (best.error == 0) break;
    }

    uint64_t bits = static_cast<uint64_t>(best.a | (best.b << 8));
    for (size_t i = 0; i < src.size(); ++i) bits |= static_cast<uint64_t>(best.index[i]) << (16 + i * 3);
    for (unsigned i = 0; i < 8; ++i) dst[i] = static_cast<uint8_t>(bits >> (i * 8));
}

} // namespace sw::bc

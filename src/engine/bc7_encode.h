// bc7_encode.h - opaque RGB BC7 encoder, using modes 6, 1 and 3.
#pragma once
#include "bc_encode.h"
#include <bit>
#include <utility>

namespace sw::bc {

using Samples = std::array<std::array<int, 3>, 16>;
using Endpoint = std::array<int, 3>;

// BC7 two-subset masks and anchors from the Khronos Data Format, tables 114 and 118.
inline constexpr uint16_t kPartitions[] = {
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80,
    0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00, 0xfff0, 0xf000,
    0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce,
    0x088c, 0x3110, 0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c,
    0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a,
    0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660,
    0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c,
    0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22
};
inline constexpr unsigned kAnchors[] = {
    15,15,15,15,15,15,15,15, 15,15,15,15,15,15,15,15,
    15,2,8,2,2,8,8,15, 2,8,2,2,8,8,2,2,
    15,15,6,8,2,8,15,15, 2,8,2,2,2,15,15,6,
    6,2,6,8,15,15,2,2, 15,15,15,15,15,2,2,15
};

inline constexpr int kWeight2[] = {0,21,43,64};
inline constexpr int kWeight3[] = {0,9,18,27,37,46,55,64};
inline constexpr int kWeight4[] = {0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64};

struct BitWriter
{
    uint8_t* dst;
    unsigned bit = 0;

    void Put(unsigned value, unsigned count)
    {
        while (count)
        {
            const unsigned offset = bit % 8;
            const unsigned n = std::min(count, 8 - offset);
            dst[bit / 8] |= static_cast<uint8_t>((value & ((1u << n) - 1)) << offset);
            value >>= n;
            bit += n;
            count -= n;
        }
    }
};


struct ColorFit
{
    Endpoint a{}, b{};
    Indices index{};
    int error = std::numeric_limits<int>::max();
};

struct ColorMode
{
    const int* weights;
    unsigned indexBits;
    unsigned endpointBits;
};
inline constexpr ColorMode kMode6{kWeight4, 4, 7};
inline constexpr ColorMode kMode1{kWeight3, 3, 6};
inline constexpr ColorMode kMode3{kWeight2, 2, 7};

inline int QuantizeColor(float v, unsigned bits, int parity)
{
    const int limit = (1 << bits) - 1;
    const float scale = static_cast<float>(2 * limit + 1) / 510.0f;
    const int q = 2 * std::clamp(int(v * scale + 0.5f - 0.5f * static_cast<float>(parity)), 0, limit) + parity;
    return bits == 7 ? q : ((q << 1) | (q >> 6));
}

inline ColorFit AssignColor(const Samples& src, uint32_t mask, ColorMode mode, int greenWeight,
                            const Endpoint& a, const Endpoint& b)
{
    ColorFit fit{a, b, {}, 0};
    const int n = (1 << mode.indexBits) - 1;
    const Endpoint axis{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const int length2 = axis[0]*axis[0] + greenWeight*axis[1]*axis[1] + axis[2]*axis[2];
    const float scale = length2 ? static_cast<float>(n) / static_cast<float>(length2) : 0.0f;
    Endpoint palette[16]{};
    for (int k = 0; k <= n; ++k)
        for (int c = 0; c < 3; ++c)
        {
            const int w = mode.weights[k];
            palette[k][c] = ((64 - w) * a[c] + w * b[c] + 32) >> 6;
        }

    for (uint32_t remaining = mask; remaining; remaining &= remaining - 1)
    {
        const unsigned i = static_cast<unsigned>(std::countr_zero(remaining));
        const auto& p = src[i];
        const int projection = (p[0]-a[0])*axis[0] + greenWeight*(p[1]-a[1])*axis[1] + (p[2]-a[2])*axis[2];
        const int guess = std::clamp(int(static_cast<float>(projection) * scale + 0.5f), 0, n);
        int best = std::numeric_limits<int>::max();
        // Standard interpolation weights differ slightly from equal steps.
        // Test the neighbouring entries as well as the projection estimate.
        for (int k = std::max(0,guess-1); k <= std::min(n,guess+1); ++k)
        {
            const int r = p[0]-palette[k][0], g = p[1]-palette[k][1], bl = p[2]-palette[k][2];
            const int error = r*r + greenWeight*g*g + bl*bl;
            if (error >= best) continue;
            best = error;
            fit.index[i] = k;
        }
        fit.error += best;
    }
    return fit;
}

struct ColorLine
{
    std::array<float, 3> a{}, b{};
};

inline ColorLine InitialColorLine(const Samples& src, uint32_t mask, int greenWeight)
{
    Endpoint sum{};
    int products[3][3]{};
    const int count = std::popcount(mask);
    for (uint32_t remaining = mask; remaining; remaining &= remaining - 1)
    {
        const auto& p = src[std::countr_zero(remaining)];
        for (int c = 0; c < 3; ++c)
        {
            sum[c] += p[c];
            for (int d = 0; d <= c; ++d) products[c][d] += p[c]*p[d];
        }
    }
    float cov[3][3]{};
    for (int c = 0; c < 3; ++c)
        for (int d = 0; d <= c; ++d)
            cov[c][d] = cov[d][c] = static_cast<float>(count*products[c][d]-sum[c]*sum[d]);
    const float gWeight = static_cast<float>(greenWeight);
    const int c0 = cov[0][0] >= cov[2][2] ? 0 : 2;
    const int major = cov[1][1] * gWeight >= cov[c0][c0] ? 1 : c0;
    std::array<float, 3> axis{};
    axis[major] = 1.0f;
    for (int it = 0; it < 2; ++it)
    {
        std::array<float, 3> next{};
        for (int c = 0; c < 3; ++c)
            next[c] = cov[c][0] * axis[0] + cov[c][1] * axis[1] * gWeight + cov[c][2] * axis[2];
        const float m = std::max({std::abs(next[0]),std::abs(next[1]),std::abs(next[2])});
        if (m == 0) break;
        for (int c = 0; c < 3; ++c) axis[c] = next[c] / m;
    }

    std::array<float, 3> mean{};
    for (int c = 0; c < 3; ++c) mean[c] = static_cast<float>(sum[c]) / static_cast<float>(count);
    const float norm = axis[0]*axis[0] + gWeight*axis[1]*axis[1] + axis[2]*axis[2];
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (uint32_t remaining = mask; remaining; remaining &= remaining - 1)
    {
        const auto& p = src[std::countr_zero(remaining)];
        const float proj = (static_cast<float>(p[0])-mean[0])*axis[0] +
                           (static_cast<float>(p[1])-mean[1])*axis[1]*gWeight +
                           (static_cast<float>(p[2])-mean[2])*axis[2];
        lo = std::min(lo,proj);
        hi = std::max(hi,proj);
    }
    ColorLine line;
    for (int c = 0; c < 3; ++c)
    {
        line.a[c] = mean[c] + lo * axis[c] / norm;
        line.b[c] = mean[c] + hi * axis[c] / norm;
    }
    return line;
}

inline ColorFit FitColor(const Samples& src, uint32_t mask, ColorMode mode, const ColorLine& start,
                         int greenWeight, int pa, int pb)
{
    Endpoint a{}, b{};
    for (int c = 0; c < 3; ++c)
    {
        a[c] = QuantizeColor(start.a[c],mode.endpointBits,pa);
        b[c] = QuantizeColor(start.b[c],mode.endpointBits,pb);
    }
    ColorFit fit = AssignColor(src,mask,mode,greenWeight,a,b);
    for (int it = 0; it < 2 && fit.error > 18; ++it)
    {
        int aa = 0, bb = 0, ab = 0;
        Endpoint ax{}, bx{};
        for (uint32_t remaining = mask; remaining; remaining &= remaining - 1)
        {
            const unsigned i = static_cast<unsigned>(std::countr_zero(remaining));
            const int w = mode.weights[fit.index[i]], iw = 64 - w;
            aa += iw*iw;
            bb += w*w;
            ab += iw*w;
            for (int c = 0; c < 3; ++c)
            {
                ax[c] += iw*src[i][c];
                bx[c] += w*src[i][c];
            }
        }
        const float det = static_cast<float>(aa)*static_cast<float>(bb) -
                          static_cast<float>(ab)*static_cast<float>(ab);
        if (det <= 0) break;
        const float q = 64.0f / det;
        for (int c = 0; c < 3; ++c)
        {
            const float xa = static_cast<float>(ax[c]), xb = static_cast<float>(bx[c]);
            a[c] = QuantizeColor((xa*static_cast<float>(bb)-xb*static_cast<float>(ab))*q,mode.endpointBits,pa);
            b[c] = QuantizeColor((xb*static_cast<float>(aa)-xa*static_cast<float>(ab))*q,mode.endpointBits,pb);
        }
        const auto trial = AssignColor(src,mask,mode,greenWeight,a,b);
        if (trial.error >= fit.error) break;
        fit = trial;
    }
    return fit;
}

inline void OrientColor(ColorFit& fit, unsigned anchor, unsigned indexBits)
{
    if (fit.index[anchor] < (1 << (indexBits-1))) return;
    std::swap(fit.a,fit.b);
    for (int& i : fit.index) i = (1 << indexBits) - 1 - i;
}

inline unsigned EncodeBc7(const Samples& src, uint8_t* dst, bool arm,
                          unsigned columns = 4, unsigned rows = 4)
{
    const int gWeight = arm ? 12 : 1;
    const ColorLine whole = InitialColorLine(src,0xffffu,gWeight);
    ColorFit single = FitColor(src,0xffffu,kMode6,whole,gWeight,1,1);
    int bestError = single.error;
    unsigned partition = 64;
    ColorMode choice = kMode1;
    ColorFit pair[2]{};
    if (bestError > (arm ? 275 : 132))
    {
        // Use rank-one residuals to score all 64 patterns cheaply. Splitting
        // orthogonal color residuals matters more than a shift along the line.
        constexpr int countBest = 4;
        std::array<std::pair<float,unsigned>,countBest> top{};
        for (auto& item : top) item.first = -1.0f;
        const float dr = whole.b[0]-whole.a[0], dg = whole.b[1]-whole.a[1], db = whole.b[2]-whole.a[2];
        const float wg = static_cast<float>(gWeight);
        const float len = dr*dr + wg*dg*dg + db*db + 1e-4f;
        Endpoint total{};
        for (auto p : src)
            for (int c = 0; c < 3; ++c) total[c] += p[c];
        const auto transform = [&](Endpoint delta) {
            const float x=static_cast<float>(delta[0]), y=static_cast<float>(delta[1]), z=static_cast<float>(delta[2]);
            const float dot=x*dr + wg*y*dg + z*db;
            return x*x + wg*y*y + z*z - 0.72f*dot*dot/len;
        };
        for (unsigned p = 0; p < 64; ++p)
        {
            const uint32_t mask = kPartitions[p];
            const int count = std::popcount(mask);
            Endpoint sum{};
            for (uint32_t bits=mask; bits; bits&=bits-1)
                for (int c=0;c<3;++c) sum[c] += src[std::countr_zero(bits)][c];
            const Endpoint delta{16*sum[0]-count*total[0],16*sum[1]-count*total[1],16*sum[2]-count*total[2]};
            std::pair item{transform(delta)/static_cast<float>(count*(16-count)),p};
            for (auto& candidate : top)
                if (item.first > candidate.first) std::swap(item,candidate);
        }
        for (const auto& candidate : top)
        {
            const uint32_t mask1 = kPartitions[candidate.second];
            const uint32_t mask[2] = {0xffffu ^ mask1, mask1};
            const ColorLine line[2] = {InitialColorLine(src,mask[0],gWeight), InitialColorLine(src,mask[1],gWeight)};
            for (const auto mode : {kMode1,kMode3})
            {
                ColorFit fit[2]{};
                for (unsigned k=0;k<2;++k)
                {
                    if (mode.indexBits == 3)
                    {
                        fit[k] = FitColor(src,mask[k],mode,line[k],gWeight,0,0);
                        const auto odd = FitColor(src,mask[k],mode,line[k],gWeight,1,1);
                        if (odd.error < fit[k].error) fit[k] = odd;
                    }
                    else
                    {
                        // Mode 3's independent P-bits can be chosen from the
                        // continuous endpoints, then held fixed for refitting.
                        auto parity = [gWeight](const std::array<float,3>& endpoint) {
                            const Endpoint weight{1,gWeight,1};
                            int vote = 0;
                            for (unsigned c = 0; c < 3; ++c)
                                vote += (std::clamp(int(endpoint[c]+0.5f),0,255)&1) ? weight[c] : -weight[c];
                            return vote > 0 ? 1 : 0;
                        };
                        fit[k] = FitColor(src,mask[k],mode,line[k],gWeight,parity(line[k].a),parity(line[k].b));
                    }
                }
                if (fit[0].error + fit[1].error >= bestError) continue;
                bestError = fit[0].error + fit[1].error;
                pair[0] = fit[0];
                pair[1] = fit[1];
                partition = candidate.second;
                choice = mode;
            }
        }
    }
    // Measure the selected palette using exactly BC7's integer interpolation.
    // Count real texels only, and only roughness for ARM.
    unsigned squaredError = 0;
    if (!arm && columns == 4 && rows == 4)
        squaredError = static_cast<unsigned>(bestError);
    else
        for (unsigned y = 0; y < rows; ++y)
            for (unsigned x = 0; x < columns; ++x)
            {
                const unsigned i = 4*y+x;
                const auto& fit = partition == 64 ? single : pair[(kPartitions[partition] >> i) & 1u];
                const auto& mode = partition == 64 ? kMode6 : choice;
                const int weight = mode.weights[fit.index[i]];
                for (unsigned c = arm ? 1u : 0u; c < (arm ? 2u : 3u); ++c)
                {
                    const int decoded = ((64-weight)*fit.a[c]+weight*fit.b[c]+32) >> 6;
                    const int error = src[i][c]-decoded;
                    squaredError += static_cast<unsigned>(error*error);
                }
            }

    std::fill_n(dst,16,uint8_t{});
    BitWriter bits{dst};
    if (partition == 64)
    {
        OrientColor(single,0,4);
        bits.Put(64,7);
        for (int c=0;c<3;++c)
        {
            bits.Put(static_cast<unsigned>(single.a[c] >> 1),7);
            bits.Put(static_cast<unsigned>(single.b[c] >> 1),7);
        }
        bits.Put(127,7);
        bits.Put(127,7);
        bits.Put(3,2);
        for (size_t i=0;i<16;++i) bits.Put(static_cast<unsigned>(single.index[i]),i==0?3:4);
        return squaredError;
    }

    const bool mode1 = choice.indexBits == 3;
    const unsigned anchor[2] = {0,kAnchors[partition]};
    for (unsigned k=0;k<2;++k) OrientColor(pair[k],anchor[k],choice.indexBits);
    bits.Put(mode1 ? 2u : 8u, mode1 ? 2u : 4u);
    bits.Put(partition,6);
    const int shift = mode1 ? 2 : 1;
    for (int c=0;c<3;++c)
        for (const auto& f: pair)
        {
            bits.Put(static_cast<unsigned>(f.a[c]>>shift),choice.endpointBits);
            bits.Put(static_cast<unsigned>(f.b[c]>>shift),choice.endpointBits);
        }
    for (const auto& f: pair)
    {
        bits.Put(static_cast<unsigned>((f.a[0] >> (shift-1)) & 1),1);
        if (!mode1) bits.Put(static_cast<unsigned>(f.b[0] & 1),1);
    }
    for (unsigned i=0;i<16;++i)
    {
        const unsigned k = (kPartitions[partition] >> i) & 1;
        bits.Put(static_cast<unsigned>(pair[k].index[i]),choice.indexBits - (i==anchor[k] ? 1u : 0u));
    }
    return squaredError;
}

} // namespace sw::bc

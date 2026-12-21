// aa_reference.h - the ground truth for anti-aliasing (stalwart.exe --jitter-average N; engine track).
// A pixel's correct colour is the mean of the picture over the pixel's area. N frames whose cameras are shifted by
// sub-pixel offsets sample that area, so their mean converges to it for every cause of aliasing at once: geometry edges,
// thin twigs, textures, shadows and highlights. Every method is measured against this picture (tools/aa_error.py).
//   - The mean is taken in display-linear light: the captured sRGB values are decoded, summed and encoded again. That is
//     what an eye does with a finer screen, and it keeps a lamp's edge smooth. A mean before the tone map would let one
//     sample on a bulb outweigh every other sample of its pixel.
//   - Offsets are the Halton (2, 3) sequence centred on the pixel centre: any N covers the pixel evenly.
// CPU only and header-only, so tools/aatest.cpp checks it without a GPU.
#pragma once
#include "shared/shader_shared.h"
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sw {

inline float RadicalInverse(uint32_t i, uint32_t base)
{
    float f = 1.0f, r = 0.0f;
    for (; i > 0; i /= base)
    {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(i % base);
    }
    return r;
}

// Offset of frame i in pixels, each axis in [-0.5, 0.5).
inline float2 AaJitter(uint32_t i) { return {RadicalInverse(i + 1, 2) - 0.5f, RadicalInverse(i + 1, 3) - 0.5f}; }

// Shifts the picture by offset pixels (+x right, +y down): clip.xy += offset in NDC * clip.w, for row vectors. The
// inverse is rebuilt, so view rays, puddles and depth reconstruction all follow the shifted camera.
inline void JitterViewProj(FrameConstants& fc, float2 offset)
{
    using namespace DirectX;
    const float dx = 2.0f * offset.x / fc.screenSize.x, dy = -2.0f * offset.y / fc.screenSize.y;
    XMFLOAT4X4 m = fc.viewProj;
    for (int r = 0; r < 4; ++r)
    {
        m.m[r][0] += dx * m.m[r][3];
        m.m[r][1] += dy * m.m[r][3];
    }
    fc.viewProj = m;
    XMVECTOR det;
    XMStoreFloat4x4(&fc.invViewProj, XMMatrixInverse(&det, XMLoadFloat4x4(&m)));
}

class AaReference
{
public:
    AaReference(uint32_t width, uint32_t height) : width_(width), height_(height), sum_(size_t{width} * height * 3, 0.0f)
    {
        for (int v = 0; v < 256; ++v)
        {
            const double c = v / 255.0;
            toLinear_[static_cast<size_t>(v)] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
    }

    // One captured frame: sRGB-encoded RGBA8 rows.
    void Add(const uint8_t* rgba, size_t rowPitch)
    {
        for (uint32_t y = 0; y < height_; ++y)
        {
            const uint8_t* p = rgba + size_t{y} * rowPitch;
            float* s = sum_.data() + size_t{y} * width_ * 3;
            for (uint32_t x = 0; x < width_; ++x, p += 4, s += 3)
                for (int c = 0; c < 3; ++c) s[c] += toLinear_[p[c]];
        }
        ++frames_;
    }

    // Writes the mean back as sRGB RGBA8 into rgba (the size and pitch of the frames added).
    void Resolve(std::vector<uint8_t>& rgba, size_t rowPitch) const
    {
        const float inv = 1.0f / static_cast<float>(std::max(1u, frames_));
        for (uint32_t y = 0; y < height_; ++y)
        {
            uint8_t* p = rgba.data() + size_t{y} * rowPitch;
            const float* s = sum_.data() + size_t{y} * width_ * 3;
            for (uint32_t x = 0; x < width_; ++x, p += 4, s += 3)
                for (int c = 0; c < 3; ++c)
                {
                    const float v = std::clamp(s[c] * inv, 0.0f, 1.0f);
                    const float e = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
                    p[c] = static_cast<uint8_t>(e * 255.0f + 0.5f);
                }
        }
    }

    uint32_t Frames() const { return frames_; }

private:
    uint32_t width_, height_, frames_ = 0;
    std::vector<float> sum_;
    std::array<float, 256> toLinear_{};
};

} // namespace sw

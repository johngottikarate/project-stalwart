// image_io.h - CPU image loading (WIC PNG, Radiance .hdr), mip generation and PNG writing.
// All functions throw sw::EngineError on failure. Loaders are safe to call from worker
// threads (each call initialises COM for its thread if needed).
#pragma once
#include "common.h"
#include <vector>

namespace sw {

struct TextureData
{
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0, height = 0;
    uint32_t bytesPerPixel = 0;
    std::vector<std::vector<uint8_t>> mips;  // tightly packed rows, mip 0 first

    uint32_t MipWidth(size_t level) const  { return width  >> level ? width  >> level : 1u; }
    uint32_t MipHeight(size_t level) const { return height >> level ? height >> level : 1u; }

    uint32_t BlockBytes() const
    {
        switch (format)
        {
        case DXGI_FORMAT_BC4_UNORM: return 8;
        case DXGI_FORMAT_BC5_UNORM:
        case DXGI_FORMAT_BC7_UNORM:
        case DXGI_FORMAT_BC7_UNORM_SRGB: return 16;
        default: return 0;
        }
    }

    size_t MipPitch(size_t level) const
    {
        const uint32_t block = BlockBytes();
        return block ? size_t((MipWidth(level) + 3) / 4) * block : size_t(MipWidth(level)) * bytesPerPixel;
    }

    uint32_t MipRows(size_t level) const
    {
        return BlockBytes() ? (MipHeight(level) + 3) / 4 : MipHeight(level);
    }

    size_t MipBytes(size_t level) const { return MipPitch(level) * MipRows(level); }
};

enum class TexEncoding
{
    Srgb,    // albedo: R8G8B8A8_UNORM_SRGB, mips filtered in linear light
    Linear,  // normal / ARM data: R8G8B8A8_UNORM, mips filtered on stored values
    Height,  // height / displacement: R16_UNORM from the first channel (8-bit sources scaled by 257), mips on values
};

// The size a scan is loaded at, per axis: block compression needs whole 4x4 blocks, so the last 1-3 rows or columns
// of an odd-sized scan are cropped (every map of a set alike). Below 4 the size is kept, and a block-compressed map
// then fails at startup. One rule for LoadPngTexture and tools/assetcheck, which checks every manifest image with it.
constexpr uint32_t ScanLoadExtent(uint32_t n) { return n >= 4 ? (n & ~3u) : n; }
constexpr uint32_t kMaxImageExtent = 16384;   // LoadPngTexture refuses anything larger

// PNG (8- or 16-bit; gray, gray + alpha, RGB or RGBA) -> RGBA8 (Srgb, Linear) or R16 (Height) with a full
// box-filtered mip chain. 16-bit colour is rounded to 8 bits, not truncated; albedo stays sRGB-encoded.
TextureData LoadPngTexture(const std::wstring& path, TexEncoding encoding);

// Radiance RGBE (.hdr, flat or new-style RLE scanlines) -> R16G16B16A16_FLOAT with full mips.
TextureData LoadRadianceHdr(const std::wstring& path);

// Writes 8-bit RGBA pixels (alpha ignored) to a 24-bit PNG.
void SavePngRgb(const std::wstring& path, uint32_t width, uint32_t height, const uint8_t* rgba, size_t rowPitch);

} // namespace sw

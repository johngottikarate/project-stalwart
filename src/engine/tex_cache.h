// tex_cache.h - caches full mip chains in their upload format in
// <exe dir>/texcache/ (gitignored). Later runs read the bytes back instead of decoding and filtering the PNG or HDR
// again. Compressed entries also skip block encoding on every warm start.
//
// BC scan keys include a hash of the source bytes, the destination format and encoder version.
// The inherited HDR cache continues to use file metadata and the decoder version.
#pragma once
#include "image_io.h"
#include <filesystem>

namespace sw {

// Bump when the decoders' output changes (image_io.cpp), so every cached file is rebuilt once.
constexpr uint32_t kTexCacheVersion = 3;   // 2: gray height maps copied as stored; 3: scans cropped to multiples of 4
constexpr uint32_t kBcEncoderVersion = 3;

struct TexCacheKey
{
    std::filesystem::path file;   // where the cached copy lives
    std::string text;             // the full key, stored in the file
    DXGI_FORMAT expectedFormat = DXGI_FORMAT_UNKNOWN;
    bool valid = false;           // false: the source cannot be stat'ed; skip the cache
};

// kind: 0..2 TexEncoding, 3 Radiance HDR.
TexCacheKey MakeTexCacheKey(const std::filesystem::path& cacheDir, const std::filesystem::path& source, uint32_t kind,
                            DXGI_FORMAT output = DXGI_FORMAT_UNKNOWN);

// Encodes every mip. BC5 stores two stereographic normal coordinates. BC4 stores scalar height.
TextureData EncodeScanTexture(const TextureData& source, DXGI_FORMAT output);
// Allocate and validate once, then encode non-overlapping block rows on the loader's workers.
TextureData PrepareScanTexture(const TextureData& source, DXGI_FORMAT output);
// Reports squared error for the BC7 base level (RGB for albedo, green for ARM).
uint64_t EncodeScanRows(const TextureData& source, TextureData& encoded, size_t level, uint32_t first, uint32_t last);
// Returns the BC7 candidate's PSNR and replaces it with its original mip chain below the floor.
double ApplyScanColorFloor(TextureData& source, TextureData& encoded, uint64_t squaredError);

// true and tex filled when a cached copy with this key exists and is complete.
bool ReadTexCache(const TexCacheKey& key, TextureData& tex);

// Writes atomically (temporary file, then rename). Returns false (and leaves no partial file) on any failure.
bool WriteTexCache(const TexCacheKey& key, const TextureData& tex);

} // namespace sw

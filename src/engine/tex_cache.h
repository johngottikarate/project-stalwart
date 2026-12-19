// tex_cache.h - the decoded-texture cache: each source image's full mip chain, exactly as the decoder made it, in
// <exe dir>/texcache/ (gitignored). Later runs read the bytes back instead of decoding and filtering the PNG or HDR
// again, so a warm start costs one file read per image and the picture is byte-identical to a cold one.
//
// Key: the source's absolute path, byte size and last-write time, the encoding (TexEncoding or HDR) and
// kTexCacheVersion. Any change to the source or the decoder gives a new key; the old file is ignored (see
// docs/design/texsets.md "Cache" for clean-up). The key text is stored in the file and compared on read, so a hash
// collision falls back to decoding instead of loading the wrong image.
#pragma once
#include "image_io.h"
#include <filesystem>

namespace sw {

// Bump when the decoders' output changes (image_io.cpp), so every cached file is rebuilt once.
constexpr uint32_t kTexCacheVersion = 2;   // 2: gray height maps copied as stored

struct TexCacheKey
{
    std::filesystem::path file;   // where the cached copy lives
    std::string text;             // the full key, stored in the file
    bool valid = false;           // false: the source cannot be stat'ed; skip the cache
};

// kind: 0..2 TexEncoding, 3 Radiance HDR.
TexCacheKey MakeTexCacheKey(const std::filesystem::path& cacheDir, const std::filesystem::path& source, uint32_t kind);

// true and tex filled when a cached copy with this key exists and is complete.
bool ReadTexCache(const TexCacheKey& key, TextureData& tex);

// Writes atomically (temporary file, then rename). Returns false (and leaves no partial file) on any failure.
bool WriteTexCache(const TexCacheKey& key, const TextureData& tex);

} // namespace sw

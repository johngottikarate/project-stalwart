// tex_cache.cpp - the decoded-texture cache (tex_cache.h).
#include "tex_cache.h"
#include "bc_encode.h"
#include "bc7_encode.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <system_error>

namespace fs = std::filesystem;

namespace sw {

namespace {

constexpr uint32_t kMagic = 0x58545753;   // "SWTX"

DXGI_FORMAT ScanColorFallback(DXGI_FORMAT format)
{
    if (format == DXGI_FORMAT_BC7_UNORM_SRGB) return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (format == DXGI_FORMAT_BC7_UNORM) return DXGI_FORMAT_R8G8B8A8_UNORM;
    return DXGI_FORMAT_UNKNOWN;
}

uint64_t Fnv1a64(const std::string& s)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

struct File
{
    FILE* f = nullptr;
    File(const fs::path& p, const wchar_t* mode) { if (_wfopen_s(&f, p.c_str(), mode) != 0) f = nullptr; }
    ~File() { if (f) fclose(f); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool Read(void* dst, size_t n) { return n == 0 || fread(dst, 1, n, f) == n; }
    bool Write(const void* src, size_t n) { return n == 0 || fwrite(src, 1, n, f) == n; }
    template <class T> bool Get(T& v) { return Read(&v, sizeof v); }
    template <class T> bool Put(const T& v) { return Write(&v, sizeof v); }
};

bool HashSource(const fs::path& path, uint64_t& hash)
{
    File source(path, L"rb");
    if (!source.f) return false;
    std::array<uint8_t, 64 * 1024> buffer;
    hash = 14695981039346656037ull;
    for (size_t n; (n = fread(buffer.data(), 1, buffer.size(), source.f)) != 0;)
        for (size_t i = 0; i < n; ++i)
        {
            hash ^= buffer[i];
            hash *= 1099511628211ull;
        }
    return !ferror(source.f);
}

} // namespace

TexCacheKey MakeTexCacheKey(const fs::path& cacheDir, const fs::path& source, uint32_t kind, DXGI_FORMAT output)
{
    TexCacheKey k;
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(source, ec);
    if (ec) return k;
    const uintmax_t size = fs::file_size(abs, ec);
    if (ec) return k;
    const auto mtime = fs::last_write_time(abs, ec);
    if (ec) return k;
    char tail[160];
    if (output != DXGI_FORMAT_UNKNOWN)
    {
        uint64_t hash = 0;
        if (!HashSource(abs, hash)) return k;
        std::snprintf(tail, sizeof tail, "source%016llx|%llu|kind%u|decode%u|format%u|bc%u",
                      static_cast<unsigned long long>(hash), static_cast<unsigned long long>(size),
                      kind, kTexCacheVersion, static_cast<unsigned>(output), kBcEncoderVersion);
        k.text = tail;
        k.expectedFormat = output;
    }
    else
    {
        std::snprintf(tail, sizeof tail, "|%llu|%lld|kind%u|v%u", static_cast<unsigned long long>(size),
                      static_cast<long long>(mtime.time_since_epoch().count()), kind, kTexCacheVersion);
        k.text = Narrow(abs.wstring()) + tail;
    }
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(Fnv1a64(k.text)));
    const std::wstring suffix = output == DXGI_FORMAT_UNKNOWN ? L"_" + abs.stem().wstring() : L"_bc";
    k.file = cacheDir / (Widen(name) + suffix + L".swtex");
    k.valid = true;
    return k;
}

TextureData PrepareScanTexture(const TextureData& source, DXGI_FORMAT output)
{
    TextureData encoded;
    encoded.format = output;
    encoded.width = source.width;
    encoded.height = source.height;
    const bool height = output == DXGI_FORMAT_BC4_UNORM;
    if (!encoded.BlockBytes() || source.bytesPerPixel != (height ? 2u : 4u) ||
        source.width == 0 || source.height == 0 || source.mips.empty() || source.mips.size() > 16)
        Fail("PrepareScanTexture: incompatible source or block format");

    encoded.mips.resize(source.mips.size());
    for (size_t level = 0; level < source.mips.size(); ++level)
    {
        if (source.mips[level].size() != source.MipBytes(level)) Fail("PrepareScanTexture: incomplete mip");
        encoded.mips[level].resize(encoded.MipBytes(level));
    }
    return encoded;
}

uint64_t EncodeScanRows(const TextureData& source, TextureData& encoded, size_t level, uint32_t first, uint32_t last)
{
    const uint32_t w = source.MipWidth(level), h = source.MipHeight(level);
    const auto* scan = source.mips[level].data();
    auto* mip = encoded.mips[level].data();
    const size_t pitch = encoded.MipPitch(level);
    const uint32_t block = encoded.BlockBytes();
    const bool height = encoded.format == DXGI_FORMAT_BC4_UNORM;
    const bool normal = encoded.format == DXGI_FORMAT_BC5_UNORM;
    const bool arm = encoded.format == DXGI_FORMAT_BC7_UNORM;
    uint64_t squaredError = 0;

    for (uint32_t by = first; by < last; ++by)
        for (uint32_t bx = 0; bx < (w + 3) / 4; ++bx)
        {
            uint8_t* dst = mip + size_t(by) * pitch + size_t(bx) * block;
            const auto pixel = [&](uint32_t row, uint32_t col) {
                const size_t pos = size_t(std::min(by * 4 + row, h - 1)) * w + std::min(bx * 4 + col, w - 1);
                return scan + pos * source.bytesPerPixel;
            };
            if (!height && !normal)
            {
                bc::Samples rgb;
                for (uint32_t row = 0; row < 4; ++row)
                    for (uint32_t col = 0; col < 4; ++col)
                    {
                        const uint8_t* p = pixel(row,col);
                        rgb[row*4+col] = {p[0],p[1],p[2]};
                    }
                const unsigned error = bc::EncodeBc7(rgb,dst,arm,std::min(4u,w-bx*4),std::min(4u,h-by*4));
                if (level == 0) squaredError += error;
                continue;
            }
            std::array<int, 16> x{}, y{};
            for (uint32_t row = 0; row < 4; ++row)
                for (uint32_t col = 0; col < 4; ++col)
                {
                    const uint8_t* p = pixel(row,col);
                    const size_t i = row*4+col;
                    if (height)
                        x[i] = (int(p[0]) + (int(p[1]) << 8) + 128) / 257;
                    else
                    {
                        const float nx = 2.0f * p[0] - 255.0f;
                        const float ny = 2.0f * p[1] - 255.0f;
                        const float nz = 2.0f * p[2] - 255.0f;
                        const float length = std::sqrt(nx*nx + ny*ny + nz*nz);
                        const float scale = 127.5f / (length + std::max(nz,0.0f));
                        x[i] = int(128.0f + nx*scale);
                        y[i] = int(128.0f + ny*scale);
                    }
                }
            bc::EncodeBc4(x,dst);
            if (normal) bc::EncodeBc4(y,dst+8);
        }
    return squaredError;
}

double ApplyScanColorFloor(TextureData& source, TextureData& encoded, uint64_t squaredError)
{
    if (ScanColorFallback(encoded.format) == DXGI_FORMAT_UNKNOWN)
        Fail("ApplyScanColorFloor: expected BC7 scan colour");
    const bool arm = encoded.format == DXGI_FORMAT_BC7_UNORM;
    const double samples = double(source.width)*source.height*(arm ? 1 : 3);
    const double psnr = squaredError == 0 ? std::numeric_limits<double>::infinity() :
        10.0*std::log10(255.0*255.0*samples/static_cast<double>(squaredError));
    if (psnr < (arm ? 40.0 : 38.5)) encoded = std::move(source);
    return psnr;
}

TextureData EncodeScanTexture(const TextureData& source, DXGI_FORMAT output)
{
    TextureData encoded = PrepareScanTexture(source,output);
    for (size_t level = 0; level < source.mips.size(); ++level)
        EncodeScanRows(source,encoded,level,0,encoded.MipRows(level));
    return encoded;
}

bool ReadTexCache(const TexCacheKey& key, TextureData& tex)
{
    if (!key.valid) return false;
    File f(key.file, L"rb");
    if (!f.f) return false;
    uint32_t magic = 0, keyLen = 0;
    if (!f.Get(magic) || magic != kMagic || !f.Get(keyLen) || keyLen != key.text.size()) return false;
    std::string text(keyLen, '\0');
    if (!f.Read(text.data(), keyLen) || text != key.text) return false;
    uint32_t format = 0, mipCount = 0;
    TextureData t;
    if (!f.Get(format) || !f.Get(t.width) || !f.Get(t.height) || !f.Get(t.bytesPerPixel) || !f.Get(mipCount)) return false;
    if (t.width == 0 || t.height == 0 || t.width > 32768 || t.height > 32768 || mipCount == 0 || mipCount > 16 ||
        t.bytesPerPixel > 16)
        return false;
    t.format = static_cast<DXGI_FORMAT>(format);
    if ((t.BlockBytes() != 0) != (t.bytesPerPixel == 0)) return false;
    if (key.expectedFormat != DXGI_FORMAT_UNKNOWN && t.format != key.expectedFormat)
    {
        const DXGI_FORMAT fallback = ScanColorFallback(key.expectedFormat);
        if (fallback == DXGI_FORMAT_UNKNOWN || t.format != fallback || t.bytesPerPixel != 4) return false;
    }
    t.mips.resize(mipCount);
    for (uint32_t m = 0; m < mipCount; ++m)
    {
        const size_t bytes = t.MipBytes(m);
        t.mips[m].resize(bytes);
        if (!f.Read(t.mips[m].data(), bytes)) return false;
    }
    uint32_t end = 0;
    if (!f.Get(end) || end != kMagic) return false;   // a file cut short never loads
    tex = std::move(t);
    return true;
}

bool WriteTexCache(const TexCacheKey& key, const TextureData& tex)
{
    if (!key.valid || tex.mips.empty()) return false;
    std::error_code ec;
    fs::create_directories(key.file.parent_path(), ec);
    if (ec) return false;
    // Unique per process and thread, so two runs or two workers never write the same temporary file.
    const fs::path tmp = key.file.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L"_" +
                         std::to_wstring(GetCurrentThreadId()) + L".tmp";
    bool ok = false;
    {
        File f(tmp, L"wb");
        if (f.f)
        {
            const uint32_t keyLen = static_cast<uint32_t>(key.text.size());
            const uint32_t mipCount = static_cast<uint32_t>(tex.mips.size());
            ok = f.Put(kMagic) && f.Put(keyLen) && f.Write(key.text.data(), keyLen) &&
                 f.Put(static_cast<uint32_t>(tex.format)) && f.Put(tex.width) && f.Put(tex.height) &&
                 f.Put(tex.bytesPerPixel) && f.Put(mipCount);
            for (size_t m = 0; ok && m < tex.mips.size(); ++m)
                ok = tex.mips[m].size() == tex.MipBytes(m) &&
                     f.Write(tex.mips[m].data(), tex.mips[m].size());
            ok = ok && f.Put(kMagic) && fflush(f.f) == 0;
        }
    }
    if (ok) fs::rename(tmp, key.file, ec);
    if (!ok || ec)
    {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

} // namespace sw

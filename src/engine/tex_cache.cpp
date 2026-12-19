// tex_cache.cpp - the decoded-texture cache (tex_cache.h).
#include "tex_cache.h"
#include <cstdio>
#include <cstring>
#include <system_error>

namespace fs = std::filesystem;

namespace sw {

namespace {

constexpr uint32_t kMagic = 0x58545753;   // "SWTX"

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

} // namespace

TexCacheKey MakeTexCacheKey(const fs::path& cacheDir, const fs::path& source, uint32_t kind)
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
    std::snprintf(tail, sizeof tail, "|%llu|%lld|kind%u|v%u", static_cast<unsigned long long>(size),
                  static_cast<long long>(mtime.time_since_epoch().count()), kind, kTexCacheVersion);
    k.text = Narrow(abs.wstring()) + tail;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(Fnv1a64(k.text)));
    k.file = cacheDir / (Widen(name) + L"_" + abs.stem().wstring() + L".swtex");
    k.valid = true;
    return k;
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
        t.bytesPerPixel == 0 || t.bytesPerPixel > 16)
        return false;
    t.format = static_cast<DXGI_FORMAT>(format);
    t.mips.resize(mipCount);
    for (uint32_t m = 0; m < mipCount; ++m)
    {
        const size_t bytes = static_cast<size_t>(t.MipWidth(m)) * t.MipHeight(m) * t.bytesPerPixel;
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
                ok = tex.mips[m].size() == static_cast<size_t>(tex.MipWidth(m)) * tex.MipHeight(m) * tex.bytesPerPixel &&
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

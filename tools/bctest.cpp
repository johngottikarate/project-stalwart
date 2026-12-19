// bctest.cpp - CPU format, cache and scan-quality checks.
#include "config.h"
#include "engine/tex_cache.h"
#include "shared/texset_shared.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>

namespace {
using namespace sw;
namespace fs = std::filesystem;

int checks = 0;
int failures = 0;

void Check(bool ok, const char* label)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", label);
    }
}

double DecodeScalar(const uint8_t* data, unsigned texel)
{
    uint64_t indices = 0;
    for (unsigned i = 0; i < 6; ++i) indices |= uint64_t(data[2 + i]) << (8 * i);
    const unsigned index = static_cast<unsigned>((indices >> (3 * texel)) & 7);
    if (index < 2) return data[index];
    const unsigned a = data[0], b = data[1];
    if (a <= b && index >= 6) return index == 6 ? 0.0 : 255.0;
    const unsigned steps = a > b ? 7 : 5;
    return double((steps + 1 - index) * a + (index - 1) * b) / steps;
}

TextureData SampleBlock(DXGI_FORMAT format, int pattern)
{
    TextureData source;
    source.width = source.height = 4;
    const bool height = format == DXGI_FORMAT_BC4_UNORM;
    source.format = height ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    source.bytesPerPixel = height ? 2u : 4u;
    source.mips.resize(3);
    for (size_t m = 0; m < source.mips.size(); ++m)
    {
        auto& mip = source.mips[m];
        mip.resize(source.MipBytes(m));
        for (size_t i = 0; i < mip.size() / source.bytesPerPixel; ++i)
        {
            const unsigned v = pattern == 0 ? 129 : (pattern == 1 ? (i % 2 ? 255 : 1) : 1 + 16 * static_cast<unsigned>(i));
            uint8_t* p = mip.data() + i * source.bytesPerPixel;
            p[0] = static_cast<uint8_t>(v);
            p[1] = static_cast<uint8_t>(v);
            if (!height)
            {
                p[2] = format == DXGI_FORMAT_BC5_UNORM ? 255 : static_cast<uint8_t>(v);
                if (format == DXGI_FORMAT_BC5_UNORM) p[0] = p[1] = static_cast<uint8_t>(128 + int(v) / 4);
                p[3] = 0; // scan RGB is meaningful; output must be opaque
            }
        }
    }
    return source;
}

void CheckSynthetic()
{
    for (const auto format : {DXGI_FORMAT_BC5_UNORM, DXGI_FORMAT_BC4_UNORM})
        for (int pattern = 0; pattern < 3; ++pattern)
        {
            const auto source = SampleBlock(format, pattern);
            const auto encoded = EncodeScanTexture(source, format);
            Check(encoded.format == format && encoded.mips.size() == 3, "format and mip count");
            double maxError = 0.0;
            for (size_t m = 0; m < encoded.mips.size(); ++m)
            {
                Check(encoded.mips[m].size() == encoded.BlockBytes(), "one block even on tiny mips");
                for (unsigned y = 0; y < source.MipHeight(m); ++y)
                    for (unsigned x = 0; x < source.MipWidth(m); ++x)
                    {
                        const uint8_t* const p = encoded.mips[m].data();
                        const unsigned index = y * 4 + x;
                        const unsigned expected = source.mips[m][(y * source.MipWidth(m) + x) * source.bytesPerPixel];
                        double target = expected;
                        if (format == DXGI_FORMAT_BC5_UNORM)
                        {
                            const double xy = 2.0 * expected - 255;
                            target = 127.5 + 127.5 * xy / (255 + std::sqrt(255*255 + 2 * xy * xy));
                            maxError = std::max(maxError, std::abs(DecodeScalar(p + 8, index) - target));
                        }
                        maxError = std::max(maxError, std::abs(DecodeScalar(p, index) - target));
                    }
            }
            Check(maxError <= (pattern == 2 ? 19.0 : (format == DXGI_FORMAT_BC5_UNORM ? 6.0 : 1.0)), "flat, two-color and gradient error");
        }
}

// A scan whose size is not a multiple of four (Poly Haven's cotton_jersey maps are 2048x2050) must still encode: the
// loader crops it to whole blocks, keeping the top-left pixels, so every map of a set stays aligned.
void CheckOddSizeCrop()
{
    const fs::path path = fs::temp_directory_path() /
        (L"stalwart-bctest-odd-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".png");
    const uint32_t w = 10, h = 7;
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
        {
            uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
            p[0] = uint8_t(20 * x); p[1] = uint8_t(30 * y); p[2] = 128; p[3] = 255;
        }
    SavePngRgb(path.wstring(), w, h, rgba.data(), size_t(w) * 4);
    const TextureData t = LoadPngTexture(path.wstring(), TexEncoding::Linear);
    Check(t.width == 8 && t.height == 4, "odd-size scan cropped to whole 4x4 blocks (10x7 -> 8x4)");
    Check(!t.mips.empty() && t.mips[0].size() == size_t(8) * 4 * 4 && t.mips[0][(1 * 8 + 3) * 4 + 0] == 60 &&
          t.mips[0][(1 * 8 + 3) * 4 + 1] == 30, "the crop keeps the top-left pixels in place");
    const TextureData bc = EncodeScanTexture(t, DXGI_FORMAT_BC5_UNORM);
    Check(bc.format == DXGI_FORMAT_BC5_UNORM && bc.width == 8, "the cropped scan encodes as BC5");
    std::error_code ec;
    fs::remove(path, ec);
}

void CheckCache()
{
    struct TempFiles
    {
        fs::path root = fs::temp_directory_path() /
            (L"stalwart-bctest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::vector<fs::path> files;
        ~TempFiles()
        {
            std::error_code ec;
            for (const auto& file : files) fs::remove(file, ec);
            fs::remove(root, ec);
        }
    } temp;

    fs::create_directories(temp.root);
    const fs::path source = temp.root / "source.bin";
    temp.files.push_back(source);
    std::ofstream(source, std::ios::binary) << "ABCD";
    const auto stamp = fs::last_write_time(source);
    const auto key = MakeTexCacheKey(temp.root, source, 1, DXGI_FORMAT_BC5_UNORM);
    const auto heightKey = MakeTexCacheKey(temp.root, source, 1, DXGI_FORMAT_BC4_UNORM);
    Check(key.valid && heightKey.valid && key.file != heightKey.file, "cache key separates codecs");
    temp.files.push_back(key.file);
    const auto original = EncodeScanTexture(SampleBlock(DXGI_FORMAT_BC5_UNORM, 2), DXGI_FORMAT_BC5_UNORM);
    Check(WriteTexCache(key, original), "cache writes compressed chain");
    TextureData restored;
    Check(ReadTexCache(key, restored) && restored.format == original.format && restored.mips == original.mips,
          "cache round trip preserves every block");
    std::ofstream(source, std::ios::binary | std::ios::trunc) << "ABCE";
    fs::last_write_time(source, stamp);
    const auto changed = MakeTexCacheKey(temp.root, source, 1, DXGI_FORMAT_BC5_UNORM);
    Check(changed.valid && changed.file != key.file && !ReadTexCache(changed, restored),
          "same-size and same-timestamp source change invalidates cache");
    fs::resize_file(key.file, fs::file_size(key.file) - 1);
    Check(!ReadTexCache(key, restored), "truncated cache entry rejected");
}

std::array<double, 3> Unit(double x, double y, double z)
{
    const double length = std::sqrt(x * x + y * y + z * z);
    if (length < 1e-12) return {0.0, 0.0, 1.0};
    return {x / length, y / length, z / length};
}

struct Error
{
    double sum = 0;
    size_t count = 0;
};

Error Measure(const TextureData& source, const TextureData& encoded, bool full)
{
    Error error;
    const bool height = encoded.format == DXGI_FORMAT_BC4_UNORM;
    for (size_t m = 0; m < source.mips.size(); ++m)
    {
        const uint32_t w = source.MipWidth(m), h = source.MipHeight(m);
        const uint32_t stride = full ? 1u : std::max(1u, w / 108u);
        for (uint32_t y = 0; y < h; y += stride)
            for (uint32_t x = 0; x < w; x += stride)
            {
                const uint8_t* p = source.mips[m].data() + (size_t(y) * w + x) * source.bytesPerPixel;
                const uint8_t* block = encoded.mips[m].data() + size_t(y / 4) * encoded.MipPitch(m) + size_t(x / 4) * encoded.BlockBytes();
                const unsigned i = (y % 4) * 4 + x % 4;
                if (height)
                {
                    const double d = double(unsigned(p[0]) + 256u * p[1]) / 257.0 - DecodeScalar(block, i);
                    error.sum += d * d;
                    ++error.count;
                }
                else
                {
                    const double a = 2.0 * DecodeScalar(block, i) / 255.0 - 1.0;
                    const double b = 2.0 * DecodeScalar(block + 8, i) / 255.0 - 1.0;
                    const double r2 = a * a + b * b;
                    const auto actual = Unit(2.0 * a, 2.0 * b, 1.0 - r2);
                    const auto original = Unit(2.0 * p[0] / 255.0 - 1.0, 2.0 * p[1] / 255.0 - 1.0, 2.0 * p[2] / 255.0 - 1.0);
                    const double dot = actual[0] * original[0] + actual[1] * original[1] + actual[2] * original[2];
                    error.sum += std::acos(std::clamp(dot, -1.0, 1.0)) * (180.0 / 3.14159265358979323846);
                    ++error.count;
                }
            }
    }
    return error;
}

fs::path ProjectRoot()
{
    for (fs::path p = fs::current_path();; p = p.parent_path())
    {
        if (fs::exists(p / "data/scene.cfg")) return p;
        if (p == p.root_path()) return {};
    }
}

void CheckRealTiles(const fs::path& root, const fs::path& assets, bool full, bool required, int onlySet)
{
    Config cfg;
    std::string message;
    if (!cfg.Load((root / "data/scene.cfg").string(), &message))
    {
        Check(false, "load the scan registry");
        return;
    }

    Error normalTotal;
    for (unsigned set = 0; set < TEXSET_COUNT; ++set)
    {
        if (onlySet >= 0 && set != static_cast<unsigned>(onlySet)) continue;
        const std::string prefix = cfg.Str("textures", "set" + std::to_string(set));
        if (!required && !fs::exists(assets / (prefix + "_nor_gl_2k.png")))
        {
            std::puts("scan assets unavailable; pass --asset-root to enforce the real-tile checks");
            return;
        }
        for (bool height : {false, true})
        {
            const fs::path path = assets / (prefix + (height ? "_disp_2k.png" : "_nor_gl_2k.png"));
            if (height && !fs::exists(path)) continue;
            auto source = LoadPngTexture(path.wstring(), height ? TexEncoding::Height : TexEncoding::Linear);
            if (!full)
            {
                // Four separated 128-square windows keep routine CI and local checks quick.
                // --full encodes and compares the complete asset of every registered map.
                const uint32_t tile = std::min({128u, source.width, source.height});
                TextureData cut;
                cut.format = source.format;
                cut.width = cut.height = tile * 2;
                cut.bytesPerPixel = source.bytesPerPixel;
                cut.mips.resize(1);
                cut.mips[0].resize(cut.MipBytes(0));
                for (uint32_t cell = 0; cell < 4; ++cell)
                {
                    const uint32_t sx = (cell % 2 ? 3 : 1) * (source.width - tile) / 4;
                    const uint32_t sy = (cell / 2 ? 3 : 1) * (source.height - tile) / 4;
                    for (uint32_t row = 0; row < tile; ++row)
                    {
                        const size_t dst = (size_t(cell / 2 * tile + row) * cut.width + cell % 2 * tile) * cut.bytesPerPixel;
                        const size_t src = (size_t(sy + row) * source.width + sx) * source.bytesPerPixel;
                        std::copy_n(source.mips[0].data() + src, size_t(tile) * source.bytesPerPixel, cut.mips[0].data() + dst);
                    }
                }
                source = std::move(cut);
            }
            const auto result = EncodeScanTexture(source, height ? DXGI_FORMAT_BC4_UNORM : DXGI_FORMAT_BC5_UNORM);
            const Error error = Measure(source, result, full);
            const double average = error.sum / static_cast<double>(error.count);
            if (!height)
            {
                std::printf("set %u normal %.3f deg\n", set, average);
                normalTotal.sum += error.sum;
                normalTotal.count += error.count;
            }
            else
            {
                const double psnr = 10.0 * std::log10(255.0 * 255.0 / average);
                std::printf("set %u height %.3f dB\n", set, psnr);
                Check(psnr >= 40.0, "height scan PSNR >= 40 dB");
            }
        }
    }
    if (normalTotal.count)
    {
        const double mean = normalTotal.sum / static_cast<double>(normalTotal.count);
        std::printf("scan normal mean %.3f deg (%zu texels)\n", mean, normalTotal.count);
        if (onlySet < 0) Check(mean <= 2.0, "scan-wide normal mean angular error <= 2 degrees");
    }
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        fs::path assets;
        bool full = false;
        int onlySet = -1;
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            if (arg == "--full") full = true;
            else if (arg == "--set" && i + 1 < argc)
            {
                onlySet = std::stoi(argv[++i]);
                if (onlySet < 0 || onlySet >= static_cast<int>(TEXSET_COUNT)) return 2;
            }
            else if (arg == "--asset-root" && i + 1 < argc) assets = argv[++i];
            else
            {
                std::puts("bctest [--asset-root project-root] [--full] [--set ID]");
                return 2;
            }
        }
        const auto root = ProjectRoot();
        CheckSynthetic();
        CheckOddSizeCrop();
        CheckCache();
        CheckRealTiles(root, assets.empty() ? root : assets, full, !assets.empty(), onlySet);
    }
    catch (const std::exception& e) { Check(false, e.what()); }
    std::printf("bctest: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

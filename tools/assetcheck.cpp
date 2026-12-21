// assetcheck.cpp - the startup smoke test that runs where the assets are not.
//
// Startup loads every map of every [textures] set and the sky (main.cpp AssetLoader). CI has neither the scans (they
// are not in git) nor a GPU, so twice a pair of pull requests that each passed CI stopped startup on main (2026-12-19:
// cotton_jersey's 2048x2050 maps against BC blocks; set 21 missing from the manifest a fresh checkout fetches from).
// This tool replays startup's file checks from assets/manifest.json, which records each image's header
// (tools/fetch_assets.py --record-headers), using the engine's own code wherever it can:
//   1. the file list comes from ReadEngineSettings and kScanMapFiles, as startup builds it;
//   2. every file startup needs must be one the manifest supplies (downloaded, or made by a tool that exists);
//   3. each recorded header must pass the loader's rules: ScanLoadExtent, the BC block rule, kMaxImageExtent,
//      and the maps of one set must load at one size (else they slide against each other);
//   4. stand-ins: for each distinct header, a flat PNG with that exact header goes through the real LoadPngTexture,
//      and each distinct loaded size through the real EncodeScanTexture (BC5, BC4), so a loader change that
//      contradicts these rules fails here too;
//   5. where the assets exist (the owner's PC), every recorded header is compared with the file's own, so the
//      records cannot drift from the files.
// --selftest plants each fault the checks exist for and requires each to be caught.
//
//   assetcheck [--selftest] [--manifest PATH] [--assets DIR] [--write-standins DIR]
#include "config.h"
#include "engine/frame_setup.h"
#include "engine/image_io.h"
#include "engine/tex_cache.h"
#include "shared/texset_shared.h"

#include <wincodec.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace {
using namespace sw;
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

int checks = 0;
int failures = 0;

void Check(bool ok, const std::string& label)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", label.c_str());
    }
}

// ---- the manifest: a small JSON reader for its one shape (an object holding a "files" array of flat objects) --------
struct Entry
{
    std::string path, url, madeBy;
    int64_t width = 0, height = 0, bits = 0, colorType = -1;
};

class Json
{
public:
    explicit Json(std::string text) : s_(std::move(text)) {}

    std::vector<Entry> Files()
    {
        std::vector<Entry> files;
        Ws();
        Expect('{');
        for (bool first = true;; first = false)
        {
            Ws();
            if (Peek() == '}') { ++i_; break; }
            if (!first) { Expect(','); Ws(); }
            const std::string key = String();
            Ws();
            Expect(':');
            Ws();
            if (key != "files") { Skip(); continue; }
            Expect('[');
            for (bool firstItem = true;; firstItem = false)
            {
                Ws();
                if (Peek() == ']') { ++i_; break; }
                if (!firstItem) { Expect(','); Ws(); }
                files.push_back(Object());
            }
        }
        return files;
    }

private:
    Entry Object()
    {
        Entry e;
        Expect('{');
        for (bool first = true;; first = false)
        {
            Ws();
            if (Peek() == '}') { ++i_; return e; }
            if (!first) { Expect(','); Ws(); }
            const std::string key = String();
            Ws();
            Expect(':');
            Ws();
            if (Peek() == '"')
            {
                const std::string v = String();
                if (key == "path") e.path = v;
                else if (key == "url") e.url = v;
                else if (key == "made_by") e.madeBy = v;
            }
            else if (Peek() == '-' || (Peek() >= '0' && Peek() <= '9'))
            {
                const int64_t v = Number();
                if (key == "width") e.width = v;
                else if (key == "height") e.height = v;
                else if (key == "bits") e.bits = v;
                else if (key == "color_type") e.colorType = v;
            }
            else Skip();
        }
    }
    void Skip()   // any value
    {
        Ws();
        const char c = Peek();
        if (c == '"') { String(); return; }
        if (c == '{' || c == '[')
        {
            const char close = c == '{' ? '}' : ']';
            ++i_;
            for (bool first = true;; first = false)
            {
                Ws();
                if (Peek() == close) { ++i_; return; }
                if (!first) { Expect(','); Ws(); }
                if (c == '{') { String(); Ws(); Expect(':'); }
                Skip();
            }
        }
        while (i_ < s_.size() && s_[i_] != ',' && s_[i_] != '}' && s_[i_] != ']') ++i_;   // number, true, false, null
    }
    std::string String()
    {
        Expect('"');
        std::string out;
        while (i_ < s_.size() && s_[i_] != '"')
        {
            if (s_[i_] == '\\' && i_ + 1 < s_.size())
            {
                const char e = s_[++i_];
                if (e == 'u') { out += '?'; i_ += 4; }   // only in free text (licences, notes), never in a path
                else out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                ++i_;
                continue;
            }
            out += s_[i_++];
        }
        Expect('"');
        return out;
    }
    int64_t Number()
    {
        const size_t start = i_;
        while (i_ < s_.size() && (s_[i_] == '-' || (s_[i_] >= '0' && s_[i_] <= '9'))) ++i_;
        if (i_ < s_.size() && (s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E')) Skip();
        return std::stoll(s_.substr(start, i_ - start));
    }
    void Ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\n' || s_[i_] == '\r' || s_[i_] == '\t')) ++i_; }
    char Peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }
    void Expect(char c)
    {
        if (Peek() != c) throw std::runtime_error(std::string("manifest: expected '") + c + "' at byte " + std::to_string(i_));
        ++i_;
    }
    std::string s_;
    size_t i_ = 0;
};

// ---- what startup loads ---------------------------------------------------------------------------------------------
struct Need
{
    std::string path;
    int set = -1;          // -1: the sky
    uint32_t map = 0;      // TEXMAP_*
    bool optional = false;
};

std::vector<Need> StartupFiles(const Config& cfg)
{
    const EngineSettings s = ReadEngineSettings(cfg);   // the same reader startup uses
    std::vector<Need> needs;
    for (size_t set = 0; set < s.texSetPrefixes.size(); ++set)
        for (uint32_t m = 0; m < TEXSET_MAPS; ++m)
            needs.push_back({s.texSetPrefixes[set] + kScanMapFiles[m].suffix, static_cast<int>(set), m, kScanMapFiles[m].optional});
    needs.push_back({s.skyFile, -1, 0, false});
    return needs;
}

// ---- the checks, as a pure function so --selftest can plant faults ---------------------------------------------------
std::vector<std::string> CheckStartup(const std::vector<Need>& needs, const std::vector<Entry>& files, const fs::path& root)
{
    std::vector<std::string> problems;
    std::map<std::string, const Entry*> byPath;
    for (const auto& e : files) byPath[e.path] = &e;
    std::map<int, std::pair<std::string, std::pair<uint32_t, uint32_t>>> setSize;   // first map's loaded size per set
    for (const auto& n : needs)
    {
        const auto it = byPath.find(n.path);
        if (it == byPath.end())
        {
            if (!n.optional)
                problems.push_back("startup loads " + n.path + ", which assets/manifest.json does not supply: a fresh "
                                   "checkout (tools/fetch_assets.py) stops at startup");
            continue;
        }
        const Entry& e = *it->second;
        if (e.url.empty() && e.madeBy.empty())
            problems.push_back(n.path + ": its manifest entry has neither \"url\" nor \"made_by\"");
        if (!e.madeBy.empty() && !root.empty() && !fs::exists(root / e.madeBy))
            problems.push_back(n.path + ": made by " + e.madeBy + ", which is not in the repository");
        if (e.width <= 0 || e.height <= 0)
        {
            problems.push_back(n.path + ": no recorded size (run python -I tools/fetch_assets.py --record-headers)");
            continue;
        }
        if (e.width > kMaxImageExtent || e.height > kMaxImageExtent)
        {
            problems.push_back(n.path + ": " + std::to_string(e.width) + "x" + std::to_string(e.height) +
                               " is larger than the loader accepts (" + std::to_string(kMaxImageExtent) + ")");
            continue;
        }
        if (n.set < 0) continue;   // the sky: Radiance HDR, no blocks
        if (e.bits != 8 && e.bits != 16)
            problems.push_back(n.path + ": " + std::to_string(e.bits) + "-bit PNG; the loader reads 8 and 16");
        if (e.colorType != 0 && e.colorType != 2 && e.colorType != 4 && e.colorType != 6)
            problems.push_back(n.path + ": PNG colour type " + std::to_string(e.colorType) +
                               "; the loader reads gray, gray + alpha, RGB and RGBA");
        const uint32_t w = ScanLoadExtent(static_cast<uint32_t>(e.width)), h = ScanLoadExtent(static_cast<uint32_t>(e.height));
        // Every scan map: the normal (BC5) and height (BC4) today, albedo and ARM with BC7 next.
        if (w % 4 != 0 || h % 4 != 0)
            problems.push_back(n.path + ": loads at " + std::to_string(w) + "x" + std::to_string(h) +
                               ", not whole 4x4 blocks: block compression stops startup");
        const auto [first, inserted] = setSize.try_emplace(n.set, n.path, std::make_pair(w, h));
        if (!inserted && first->second.second != std::make_pair(w, h))
            problems.push_back("set" + std::to_string(n.set) + ": " + n.path + " loads at " + std::to_string(w) + "x" +
                               std::to_string(h) + " but " + first->second.first + " at " +
                               std::to_string(first->second.second.first) + "x" + std::to_string(first->second.second.second) +
                               ": its maps would slide against each other");
    }
    return problems;
}

// ---- headers of real files ------------------------------------------------------------------------------------------
bool ReadPngHeader(const fs::path& path, Entry& out)
{
    std::ifstream f(path, std::ios::binary);
    unsigned char b[26] = {};
    if (!f.read(reinterpret_cast<char*>(b), sizeof(b))) return false;
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (!std::equal(sig, sig + 8, b) || std::string(reinterpret_cast<char*>(b + 12), 4) != "IHDR") return false;
    out.width = (int64_t(b[16]) << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
    out.height = (int64_t(b[20]) << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
    out.bits = b[24];
    out.colorType = b[25];
    return true;
}

// ---- stand-ins: flat PNGs with a recorded header, through the real loader and encoder -------------------------------
struct WicFormat { GUID guid; uint32_t bytesPerPixel; bool exact; };

WicFormat WicFormatFor(int64_t colorType, int64_t bits)
{
    const bool wide = bits == 16;
    switch (colorType)
    {
    case 0: return {wide ? GUID_WICPixelFormat16bppGray : GUID_WICPixelFormat8bppGray, wide ? 2u : 1u, true};
    case 2: return {wide ? GUID_WICPixelFormat48bppRGB : GUID_WICPixelFormat24bppBGR, wide ? 6u : 3u, true};
    case 6: return {wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppBGRA, wide ? 8u : 4u, true};
    default: return {wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppBGRA, wide ? 8u : 4u, false};  // gray + alpha: WIC writes no such PNG
    }
}

bool WriteStandIn(const fs::path& path, const Entry& e)
{
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr)))
        return false;
    const WicFormat f = WicFormatFor(e.colorType, e.bits);
    WICPixelFormatGUID format = f.guid;
    const UINT w = static_cast<UINT>(e.width), h = static_cast<UINT>(e.height);
    if (FAILED(frame->SetSize(w, h)) || FAILED(frame->SetPixelFormat(&format)) || format != f.guid) return false;
    std::vector<uint8_t> pixels(size_t(w) * h * f.bytesPerPixel, 0x80);   // flat mid-grey: deflates to almost nothing
    return SUCCEEDED(frame->WritePixels(h, w * f.bytesPerPixel, static_cast<UINT>(pixels.size()), pixels.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

bool WriteStandInSky(const fs::path& path, const Entry& e)
{
    if (e.width < 1 || e.height < 1 || e.width > kMaxImageExtent || e.height > kMaxImageExtent)
        return false;
    std::ofstream out(path, std::ios::binary);
    out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << e.height << " +X " << e.width << '\n';
    std::string row;
    row.reserve(static_cast<size_t>(e.width) * 4);
    for (int64_t x = 0; x < e.width; ++x) row.append("\x80\x80\x80\x80", 4);
    for (int64_t y = 0; y < e.height; ++y) out.write(row.data(), static_cast<std::streamsize>(row.size()));
    out.close();
    return bool(out);
}

void WriteStandInTree(const fs::path& sourceConfig, const fs::path& dir,
                      const std::vector<Need>& needs, const std::vector<Entry>& files)
{
    const auto start = std::chrono::steady_clock::now();
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SW_CHECK(hr);
    struct ComScope { ~ComScope() { CoUninitialize(); } } com;
    std::map<std::string, const Entry*> byPath;
    for (const auto& entry : files) byPath.emplace(entry.path, &entry);
    size_t written = 0;
    for (const auto& need : needs)
    {
        const auto it = byPath.find(need.path);
        if (it == byPath.end() && need.optional) continue;
        if (it == byPath.end()) throw std::runtime_error("no manifest entry for " + need.path);
        const fs::path path = dir / need.path;
        fs::create_directories(path.parent_path());
        const bool ok = need.set < 0 ? WriteStandInSky(path, *it->second) : WriteStandIn(path, *it->second);
        if (!ok) throw std::runtime_error("could not write " + path.string());
        ++written;
    }

    fs::create_directories(dir / "data");
    std::ifstream input(sourceConfig);
    std::ofstream output(dir / "data/scene.cfg");
    if (!input || !output) throw std::runtime_error("could not open stand-in scene config");
    const std::string prefix = Narrow(dir.generic_wstring()) + "/";
    bool renderSection = false;
    for (std::string line; std::getline(input, line);)
    {
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line[first] == '[')
        {
            renderSection = line.compare(first, 8, "[render]") == 0;
            if (renderSection)
            {
                output << line << "\nshadow_map_size = 512\nlamp_shadow_size = 256\n";
                continue;
            }
        }
        const auto equals = line.find('=');
        if (equals != std::string::npos)
        {
            if (renderSection && first < equals)
            {
                const auto last = line.find_last_not_of(" \t", equals - 1);
                const auto key = line.substr(first, last - first + 1);
                if (key == "shadow_map_size" || key == "lamp_shadow_size") continue;
            }
            const auto value = line.find_first_not_of(" \t", equals + 1);
            if (value != std::string::npos && line.compare(value, 7, "assets/") == 0)
                line.insert(value, prefix);
        }
        output << line << '\n';
    }
    output.close();
    if (input.bad() || !output) throw std::runtime_error("could not write stand-in scene config");
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("assetcheck: wrote %zu stand-in images in %.3f s\n", written, seconds);
}

void CheckStandIns(const std::vector<Need>& needs, const std::vector<Entry>& files)
{
    struct Com { Com() { (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED); } ~Com() { CoUninitialize(); } } com;
    std::map<std::string, const Entry*> byPath;
    for (const auto& e : files) byPath[e.path] = &e;
    const fs::path dir = fs::temp_directory_path() / (L"stalwart-assetcheck-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(dir);
    std::set<std::tuple<int64_t, int64_t, int64_t, int64_t, uint32_t>> loaded;   // header + map kind
    std::set<std::tuple<uint32_t, uint32_t, int>> encoded;                        // loaded size + BC format
    int standIns = 0, encodes = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (const auto& n : needs)
    {
        const auto it = byPath.find(n.path);
        if (n.set < 0 || it == byPath.end() || it->second->width <= 0) continue;
        const Entry& e = *it->second;
        if (!loaded.insert({e.width, e.height, e.bits, e.colorType, n.map}).second) continue;
        const std::string label = std::to_string(e.width) + "x" + std::to_string(e.height) + " " + std::to_string(e.bits) +
                                  "-bit colour type " + std::to_string(e.colorType) + " (" + kScanMapFiles[n.map].suffix + ")";
        const fs::path png = dir / ("standin_" + std::to_string(standIns++) + ".png");
        if (!WriteStandIn(png, e)) { Check(false, "write a stand-in " + label); continue; }
        Entry written;
        Check(ReadPngHeader(png, written) && written.width == e.width && written.height == e.height &&
                  (!WicFormatFor(e.colorType, e.bits).exact || (written.bits == e.bits && written.colorType == e.colorType)),
              "stand-in carries the recorded header: " + label);
        const TexEncoding enc = n.map == TEXMAP_ALBEDO ? TexEncoding::Srgb : n.map == TEXMAP_HEIGHT ? TexEncoding::Height : TexEncoding::Linear;
        try
        {
            const TextureData t = LoadPngTexture(png.wstring(), enc);
            const uint32_t w = ScanLoadExtent(static_cast<uint32_t>(e.width)), h = ScanLoadExtent(static_cast<uint32_t>(e.height));
            Check(t.width == w && t.height == h && !t.mips.empty(), "the real loader loads " + label + " at " +
                  std::to_string(w) + "x" + std::to_string(h) + " (got " + std::to_string(t.width) + "x" + std::to_string(t.height) + ")");
            const DXGI_FORMAT bc = n.map == TEXMAP_NORMAL ? DXGI_FORMAT_BC5_UNORM : n.map == TEXMAP_HEIGHT ? DXGI_FORMAT_BC4_UNORM
                                                                                                         : DXGI_FORMAT_UNKNOWN;
            if (bc != DXGI_FORMAT_UNKNOWN && encoded.insert({t.width, t.height, static_cast<int>(bc)}).second)
            {
                ++encodes;
                const TextureData out = EncodeScanTexture(t, bc);
                Check(out.format == bc && out.width == t.width && out.mips.size() == t.mips.size(),
                      "the real encoder takes a " + std::to_string(t.width) + "x" + std::to_string(t.height) +
                      (bc == DXGI_FORMAT_BC5_UNORM ? " normal (BC5)" : " height (BC4)"));
            }
        }
        catch (const std::exception& ex)
        {
            Check(false, "startup's loader on a stand-in " + label + ": " + ex.what());
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  stand-ins: %d distinct headers through LoadPngTexture, %d sizes through EncodeScanTexture, %.0f ms\n",
                standIns, encodes, ms);
}

// ---- --selftest: each fault the checks exist for, planted once ------------------------------------------------------
void SelfTest()
{
    const std::vector<Need> needs = {{"a_diff.png", 0, TEXMAP_ALBEDO, false}, {"a_nor.png", 0, TEXMAP_NORMAL, false},
                                     {"a_disp.png", 0, TEXMAP_HEIGHT, true}, {"sky.hdr", -1, 0, false}};
    const Entry good = {"", "https://dl.polyhaven.org/x", "", 2048, 2048, 16, 2};
    auto with = [&](auto change) {
        std::vector<Entry> files;
        for (const char* p : {"a_diff.png", "a_nor.png", "a_disp.png", "sky.hdr"}) { Entry e = good; e.path = p; files.push_back(e); }
        files[3].bits = 0; files[3].colorType = -1; files[3].height = 1024;
        change(files);
        return CheckStartup(needs, files, {});
    };
    auto caught = [](const std::vector<std::string>& p, const char* needle) {
        return std::any_of(p.begin(), p.end(), [&](const std::string& s) { return s.find(needle) != std::string::npos; });
    };
    Check(with([](auto&) {}).empty(), "selftest: a clean set passes");
    Check(caught(with([](auto& f) { f.erase(f.begin() + 1); }), "does not supply"), "selftest: a map missing from the manifest is caught");
    Check(with([](auto& f) { f.erase(f.begin() + 2); }).empty(), "selftest: a missing optional height is not a fault");
    Check(caught(with([](auto& f) { f.erase(f.begin() + 3); }), "sky.hdr"), "selftest: a missing sky is caught");
    Check(caught(with([](auto& f) { f[1].width = 2; f[1].height = 2; }), "4x4 blocks"), "selftest: a 2x2 map is caught (no whole block)");
    Check(caught(with([](auto& f) { f[0].height = 1024; }), "slide"), "selftest: maps of one set at two sizes are caught");
    Check(caught(with([](auto& f) { f[1].width = 0; }), "no recorded size"), "selftest: an unrecorded header is caught");
    Check(caught(with([](auto& f) { f[1].width = 32768; }), "larger than"), "selftest: an oversized image is caught");
    Check(caught(with([](auto& f) { f[1].url.clear(); }), "neither"), "selftest: an entry nobody can supply is caught");
    Check(caught(with([](auto& f) { f[1].colorType = 3; }), "colour type"), "selftest: a palette PNG is caught");
    Check(with([](auto& f) { for (int i = 0; i < 3; ++i) f[i].height = 2050; }).empty(),
          "selftest: 2048x2050 (cotton_jersey) loads cropped and passes");
}

fs::path FindRoot()
{
    for (fs::path p = fs::current_path(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.root_path()) break;
    }
    return {};
}
} // namespace

int main(int argc, char** argv)
{
    std::string manifestArg, assetsArg, standInsArg;
    bool selftest = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--selftest") selftest = true;
        else if (a == "--manifest" && i + 1 < argc) manifestArg = argv[++i];
        else if (a == "--assets" && i + 1 < argc) assetsArg = argv[++i];
        else if (a == "--write-standins")
        {
            if (i + 1 == argc) { std::puts("FAIL: --write-standins requires a directory"); return 1; }
            standInsArg = argv[++i];
        }
    }
    try
    {
        SelfTest();
        if (selftest)
        {
            std::printf("assetcheck selftest: %d checks, %d failures\n", checks, failures);
            return failures ? 1 : 0;
        }
        const fs::path root = FindRoot();
        if (root.empty()) { std::printf("assetcheck: data/scene.cfg not found\n"); return 1; }
        Config cfg;
        std::string err;
        if (!cfg.Load((root / "data" / "scene.cfg").string(), &err)) { std::printf("FAIL: data/scene.cfg: %s\n", err.c_str()); return 1; }
        const fs::path manifestPath = manifestArg.empty() ? root / "assets" / "manifest.json" : fs::path(manifestArg);
        std::ifstream mf(manifestPath, std::ios::binary);
        std::stringstream text;
        text << mf.rdbuf();
        const std::vector<Entry> files = Json(text.str()).Files();
        const std::vector<Need> needs = StartupFiles(cfg);
        std::printf("  startup loads %zu files (%zu sets and the sky); the manifest lists %zu\n", needs.size(),
                    (needs.size() - 1) / TEXSET_MAPS, files.size());
        for (const auto& p : CheckStartup(needs, files, root)) Check(false, p);
        Check(files.size() > 0, "assets/manifest.json lists files");

        if (!standInsArg.empty())
        {
            if (failures) return 1;
            WriteStandInTree(root / "data/scene.cfg", fs::absolute(fs::path(standInsArg)), needs, files);
            return 0;
        }
        CheckStandIns(needs, files);

        // Where the assets exist, the records must match the files (the owner's PC; CI has none).
        const fs::path assets = assetsArg.empty() ? root : fs::path(assetsArg);
        int compared = 0;
        for (const auto& e : files)
        {
            const fs::path p = assets / e.path;
            Entry real;
            if (e.path.ends_with(".png") && fs::exists(p) && ReadPngHeader(p, real))
            {
                ++compared;
                Check(real.width == e.width && real.height == e.height && real.bits == e.bits && real.colorType == e.colorType,
                      e.path + ": the recorded header differs from the file (run python -I tools/fetch_assets.py --record-headers)");
            }
        }
        if (compared) std::printf("  %d recorded headers compared with the files\n", compared);
        else std::printf("  no assets here (CI): the recorded headers are not compared with files\n");
    }
    catch (const std::exception& e)
    {
        Check(false, std::string("assetcheck: ") + e.what());
    }
    std::printf("assetcheck: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

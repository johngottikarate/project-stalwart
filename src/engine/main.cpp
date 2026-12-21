// main.cpp - Stalwart entry point: windowed Director loop, or --shot screenshot mode.
//
//   stalwart.exe                                   windowed, Director running
//   stalwart.exe --shot N --time T --out file.png [--width W --height H] [--warmup K]
//                                                  hidden window, render shot N at local time T,
//                                                  K frames (default 4), write PNG, exit 0
//     [--view NAME]                                camera from [view.NAME] in scene.cfg (inspection views)
//     [--camera ex,ey,ez,tx,ty,tz[,fov]]           explicit camera (world metres)
//     [--hero 0|1]                                 force the hero window lamp off or on
//     [--ppr PLANE|off]                            mirrored puddles on that SceneGeometry::PuddlePlane id, or off
//     [--msaa 1|2|4|8]                             samples per pixel (overrides [render] msaa)
//     [--draw-all]                                 draw what the camera cannot see too (same picture, for timing)
//     [--jitter-average N]                         reference picture: the mean of N frames whose cameras are shifted by
//                                                  sub-pixel offsets (aa_reference.h). It is what an ideal
//                                                  anti-aliasing would show; never a picture of the running scene.
//     [--steady S]                                 timing: warm the GPU up, then measure S seconds of back-to-back
//                                                  frames in 5 blocks; logs the median block and the blocks' spread
//     [--batch FILE]                               many captures from one startup: each line of FILE holds the options of
//                                                  one capture (--shot --time --view --camera --hero --warmup --steady
//                                                  --jitter-average --out; # starts a comment). Options on the command
//                                                  line are the defaults. Each picture is the one its own run would give.
//   any mode:
//     [--d3d-debug [on|gpu|off]]                   D3D12 debug layer (bare: on; gpu adds GPU-based validation),
//                                                  messages and a "D3D12 debug: N errors, M warnings" line in
//                                                  stalwart.log; overrides [render] d3d_debug (default off)
//     [--adapter warp]                            use the Windows software D3D12 adapter
#include "aa_reference.h"
#include "common.h"
#include "frame_setup.h"
#include "image_io.h"
#include "input_pad.h"
#include "platform.h"
#include "renderer.h"
#include "tex_cache.h"
#include "window.h"
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

using namespace DirectX;
namespace fs = std::filesystem;

namespace sw {
namespace {

struct Args
{
    bool shotMode = false;
    int shot = 0;
    double time = 0.0;
    std::wstring out;
    uint32_t width = 0, height = 0;  // 0 = [render] size
    int warmup = 4;
    bool noVsync = false;
    std::string view;    // [view.<name>]
    std::string camera;  // --camera text
    float hero = -1.0f;  // --hero
    std::string debugView;   // --debug-view NAME (frame_setup.cpp DebugViewFromName)
    int debugLight = -1;     // --debug-light INDEX into SceneGeometry::lights
    std::string dropCircuit; // fixed-time reference capture only
    std::string switches;    // --switch living=0,street=1
    std::string ppr;         // --ppr <PuddlePlane id> | off (overrides [ppr] enabled and plane)
    std::string d3dDebug;    // --d3d-debug [on|gpu|off] (overrides [render] d3d_debug)
    bool warp = false;
    int msaa = 0;            // --msaa (0 = [render] msaa)
    bool drawAll = false;    // --draw-all
    int jitterAverage = 0;   // --jitter-average N (0 = off)
    double steady = 0.0;     // --steady S (0 = the plain frame average)
    std::wstring batch;      // --batch FILE
};

bool g_interactive = false;  // windowed mode: also show errors in a message box

void ErrorOut(const std::string& msg)
{
    Log("ERROR: %s", msg.c_str());
    if (g_interactive) MessageBoxW(nullptr, Widen(msg).c_str(), L"Stalwart", MB_OK | MB_ICONERROR);
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE)
    {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) h = GetStdHandle(STD_ERROR_HANDLE);
    }
    if (h && h != INVALID_HANDLE_VALUE)
    {
        std::string line = "stalwart: " + msg + "\n";
        DWORD written = 0;
        WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

std::vector<std::wstring> SplitCommandLine(const std::wstring& text)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(text.c_str(), &argc);
    if (!argv) Fail("cannot split the command line");
    std::vector<std::wstring> out(argv, argv + argc);
    LocalFree(argv);
    return out;
}

// Parses argv[1..] on top of the defaults in a. perCapture: a line of a --batch file, which may only set what one
// capture can change (the window, the device and the scene are shared by the whole batch).
Args ParseArgs(const std::vector<std::wstring>& argv, Args a = {}, bool perCapture = false)
{
    const int argc = static_cast<int>(argv.size());
    auto need = [&](int i, const wchar_t* name) -> std::wstring {
        if (i + 1 >= argc) Fail("missing value after " + Narrow(name));
        return argv[static_cast<size_t>(i) + 1];
    };
    auto toInt = [](const std::wstring& v, const char* name) {
        wchar_t* end = nullptr;
        long r = wcstol(v.c_str(), &end, 10);
        if (!end || *end) Fail(std::string("bad integer for ") + name + ": " + Narrow(v));
        return static_cast<int>(r);
    };
    for (int i = 1; i < argc; ++i)
    {
        std::wstring k = argv[static_cast<size_t>(i)];
        if (perCapture)
        {
            static constexpr const wchar_t* kPerCapture[] = {L"--shot", L"--time", L"--out", L"--warmup", L"--view", L"--camera",
                                                             L"--hero", L"--jitter-average", L"--steady"};
            if (std::none_of(std::begin(kPerCapture), std::end(kPerCapture), [&](const wchar_t* o) { return k == o; }))
                Fail("--batch: " + Narrow(k) + " belongs on the command line: the whole batch shares it");
            // A line's camera replaces the default one instead of colliding with it.
            if (k == L"--view") a.camera.clear();
            else if (k == L"--camera") a.view.clear();
            else if (k == L"--shot") { a.view.clear(); a.camera.clear(); }
        }
        if (k == L"--shot") { a.shot = toInt(need(i, L"--shot"), "--shot"); a.shotMode = true; ++i; }
        else if (k == L"--time")
        {
            std::wstring v = need(i, L"--time");
            wchar_t* end = nullptr;
            a.time = wcstod(v.c_str(), &end);
            if (!end || *end) Fail("bad number for --time: " + Narrow(v));
            ++i;
        }
        else if (k == L"--out") { a.out = need(i, L"--out"); ++i; }
        else if (k == L"--width") { a.width = static_cast<uint32_t>(std::max(16, toInt(need(i, L"--width"), "--width"))); ++i; }
        else if (k == L"--height") { a.height = static_cast<uint32_t>(std::max(16, toInt(need(i, L"--height"), "--height"))); ++i; }
        else if (k == L"--warmup") { a.warmup = std::max(1, toInt(need(i, L"--warmup"), "--warmup")); ++i; }
        else if (k == L"--novsync") { a.noVsync = true; }
        else if (k == L"--view") { a.view = Narrow(need(i, L"--view")); a.shotMode = true; ++i; }
        else if (k == L"--camera") { a.camera = Narrow(need(i, L"--camera")); a.shotMode = true; ++i; }
        else if (k == L"--hero") { a.hero = static_cast<float>(toInt(need(i, L"--hero"), "--hero")); ++i; }
        else if (k == L"--debug-view") { a.debugView = Narrow(need(i, L"--debug-view")); ++i; }
        else if (k == L"--debug-light") { a.debugLight = toInt(need(i, L"--debug-light"), "--debug-light"); ++i; }
        else if (k == L"--drop-circuit") { a.dropCircuit = Narrow(need(i, L"--drop-circuit")); ++i; }
        else if (k == L"--switch") { a.switches = Narrow(need(i, L"--switch")); ++i; }
        else if (k == L"--ppr") { a.ppr = Narrow(need(i, L"--ppr")); ++i; }
        else if (k == L"--draw-all") a.drawAll = true;
        else if (k == L"--msaa") { a.msaa = toInt(need(i, L"--msaa"), "--msaa"); ++i; }
        else if (k == L"--jitter-average") { a.jitterAverage = toInt(need(i, L"--jitter-average"), "--jitter-average"); ++i; }
        else if (k == L"--steady")
        {
            const std::wstring v = need(i, L"--steady");
            wchar_t* end = nullptr;
            a.steady = wcstod(v.c_str(), &end);
            if (!end || *end || !(a.steady > 0.0) || a.steady > 60.0) Fail("--steady expects 0 to 60 seconds: " + Narrow(v));
            ++i;
        }
        else if (k == L"--batch") { a.batch = need(i, L"--batch"); a.shotMode = true; ++i; }
        else if (k == L"--adapter")
        {
            if (need(i, L"--adapter") != L"warp") Fail("--adapter expects warp");
            a.warp = true;
            ++i;
        }
        else if (k == L"--d3d-debug")
        {
            // The value is optional: take the next argument only if it is a mode, so "--d3d-debug --view x" works.
            D3dDebugMode mode = D3dDebugMode::Off;
            const std::string next = i + 1 < argc ? Narrow(argv[static_cast<size_t>(i) + 1]) : std::string();
            if (ParseD3dDebugMode(next, mode)) { a.d3dDebug = next; ++i; }
            else a.d3dDebug = "on";
        }
        else Fail("unknown argument " + Narrow(k));
    }
    if (!a.batch.empty()) return a;   // its lines are checked one by one (ReadBatch)
    if (a.shotMode && a.out.empty()) Fail("--shot, --view and --camera need --out file.png");
    if (!a.view.empty() && !a.camera.empty()) Fail("use --view or --camera, not both");
    if (!a.shotMode && !a.out.empty()) a.shotMode = true;  // --out alone: shot 0 at t = 0
    if (a.jitterAverage < 0 || a.jitterAverage > 1024) Fail("--jitter-average expects 1 to 1024 frames");
    if (a.jitterAverage > 0 && !a.shotMode) Fail("--jitter-average needs a capture (--shot, --view or --camera)");
    return a;
}

// The captures of a run: the command line itself, or one per line of --batch FILE.
std::vector<Args> ReadCaptures(const Args& args)
{
    if (args.batch.empty()) return {args};
    std::ifstream f(fs::path(args.batch), std::ios::binary);
    if (!f) Fail("--batch: cannot read " + Narrow(args.batch));
    Args defaults = args;
    defaults.batch.clear();
    std::vector<Args> jobs;
    std::string line;
    while (std::getline(f, line))
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        jobs.push_back(ParseArgs(SplitCommandLine(L"capture " + Widen(line)), defaults, true));
        for (size_t i = 0; i + 1 < jobs.size(); ++i)
            if (jobs[i].out == jobs.back().out) Fail("--batch: two captures write " + Narrow(jobs.back().out));
    }
    if (jobs.empty()) Fail("--batch: no captures in " + Narrow(args.batch));
    return jobs;
}

fs::path ExeDir()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) Fail("GetModuleFileName failed");
        if (n < buf.size()) { buf.resize(n); break; }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path();
}

fs::path FindProjectRoot(const fs::path& start)
{
    for (fs::path p = start; !p.empty(); p = p.parent_path())
    {
        std::error_code ec;
        if (fs::exists(p / "data" / "scene.cfg", ec)) return p;
        if (p == p.root_path()) break;
    }
    Fail("could not find data/scene.cfg in " + Narrow(start.wstring()) + " or any parent folder");
}

// Loads texture-set maps and the sky HDR on worker threads. Normal and height mips are encoded on a cache miss.
// Each image comes from the decoded-texture cache (<exe dir>/texcache, tex_cache.h) when it holds a copy for this exact
// source, else it is decoded and its mip chain written there for the next run. A set without a height map gets a
// 1x1 mid-grey one (0.5: the scan's mean plane), so every set has all TEXSET_MAPS maps.
class AssetLoader
{
public:
    void Start(const fs::path& root, const fs::path& cacheDir, const EngineSettings& s)
    {
        cacheDir_ = cacheDir;
        for (const auto& prefix : s.texSetPrefixes)
        {
            static constexpr TexEncoding encodings[TEXSET_MAPS] = {TexEncoding::Srgb, TexEncoding::Linear, TexEncoding::Linear,
                                                                   TexEncoding::Height};
            for (uint32_t m = 0; m < TEXSET_MAPS; ++m)
                jobs_.push_back({root / Widen(prefix + kScanMapFiles[m].suffix), encodings[m], false, kScanMapFiles[m].optional});
        }
        jobs_.push_back({root / Widen(s.skyFile), TexEncoding::Linear, true});
        results_.resize(jobs_.size());
        errors_.resize(jobs_.size());
        cached_.assign(jobs_.size(), 0);
        unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        n = std::min<unsigned>(n, static_cast<unsigned>(jobs_.size()));
        threads_ = n;
        pending_.resize(jobs_.size());
        encodeGate_ = std::make_unique<std::barrier<>>(static_cast<std::ptrdiff_t>(n));
        t0_ = NowSeconds();
        try
        {
            for (unsigned i = 0; i < n; ++i)
                workers_.emplace_back([this] {
                    Work();
                    encodeGate_->arrive_and_wait();
                    WorkEncode();
                    const double now = NowSeconds();
                    std::lock_guard<std::mutex> lock(doneMutex_);
                    done_ = std::max(done_, now);
                });
        }
        catch (...)
        {
            for (size_t i = workers_.size(); i < n; ++i) encodeGate_->arrive_and_drop();
            throw;
        }
    }

    // Waits for every job; throws the first error. Returns TEXSET_MAPS images per set (texset_shared.h order) and the sky.
    void Finish(std::vector<TextureData>& texSets, TextureData& sky)
    {
        const double waitStart = NowSeconds();
        for (auto& t : workers_) t.join();
        workers_.clear();
        for (size_t i = 0; i < jobs_.size(); ++i)
            if (!errors_[i].empty()) Fail(errors_[i]);
        size_t fromCache = 0, flat = 0;
        uint64_t bytes = 0;
        for (size_t i = 0; i < jobs_.size(); ++i)
        {
            fromCache += cached_[i] == 1;
            flat += cached_[i] == 2;
            for (const auto& m : results_[i].mips) bytes += m.size();
        }
        sky = std::move(results_.back());
        results_.pop_back();
        texSets = std::move(results_);
        // The workers run alongside BuildScene: "ready" is when the last image was in memory, "waited" how long the
        // upload thread then still waited for them.
        Log("loaded %zu images on %u worker threads, ready after %.0f ms (upload thread waited %.0f ms): %zu from the texture "
            "cache, %zu decoded, %zu flat heights; %.1f MB of mips", jobs_.size() - flat, threads_, (done_ - t0_) * 1000.0,
            std::max(0.0, done_ - waitStart) * 1000.0, fromCache, jobs_.size() - flat - fromCache, flat,
            static_cast<double>(bytes) / 1048576.0);
    }

    ~AssetLoader()
    {
        for (auto& t : workers_) if (t.joinable()) t.join();
    }

private:
    struct Job { fs::path path; TexEncoding enc; bool hdr; bool optional = false; };

    static TextureData FlatHeight()
    {   // R16_UNORM 32768 = 0.50001: the scan's mean plane
        TextureData t;
        t.format = DXGI_FORMAT_R16_UNORM;
        t.width = t.height = 1;
        t.bytesPerPixel = 2;
        t.mips = {{0x00, 0x80}};
        return t;
    }

    void Work()
    {
        for (;;)
        {
            const size_t i = next_.fetch_add(1);
            if (i >= jobs_.size()) return;
            const Job& job = jobs_[i];
            try
            {
                const double t = NowSeconds();
                std::error_code ec;
                if (job.optional && !fs::exists(job.path, ec))
                {
                    results_[i] = FlatHeight();
                    cached_[i] = 2;
                    continue;
                }
                constexpr DXGI_FORMAT scanFormats[TEXSET_MAPS] = {
                    DXGI_FORMAT_BC7_UNORM_SRGB,
#if defined(TEXSET_STEREOGRAPHIC_NORMALS)
                    DXGI_FORMAT_BC5_UNORM,
#else
                    DXGI_FORMAT_UNKNOWN,
#endif
                    DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_BC4_UNORM
                };
                const DXGI_FORMAT output = job.hdr ? DXGI_FORMAT_UNKNOWN : scanFormats[i % TEXSET_MAPS];
                const TexCacheKey key = MakeTexCacheKey(cacheDir_, job.path,
                    job.hdr ? 3u : static_cast<uint32_t>(job.enc), output);
                const char* how = "cache";
                if (ReadTexCache(key, results_[i]))
                    cached_[i] = 1;
                else
                {
                    results_[i] = job.hdr ? LoadRadianceHdr(job.path.wstring()) : LoadPngTexture(job.path.wstring(), job.enc);
                    if (output != DXGI_FORMAT_UNKNOWN)
                    {
                        if ((results_[i].width % 4) != 0 || (results_[i].height % 4) != 0)
                            Fail("BC scan dimensions must be multiples of four: " + Narrow(job.path.wstring()));
                        auto pending = std::make_unique<Pending>();
                        pending->source = std::move(results_[i]);
                        pending->key = key;
                        pending->start = t;
                        results_[i] = PrepareScanTexture(pending->source, output);
                        {
                            std::lock_guard lock(tasksMutex_);
                            for (size_t mip = 0; mip < results_[i].mips.size(); ++mip)
                            {
                                const uint32_t rows = results_[i].MipRows(mip);
                                constexpr uint32_t rowsPerTask = 12;
                                for (uint32_t row = 0; row < rows; row += rowsPerTask)
                                {
                                    tasks_.push_back({i,mip,row,std::min(rows,row+rowsPerTask)});
                                    ++pending->remaining;
                                }
                            }
                        }
                        pending_[i] = std::move(pending);
                        continue;
                    }
                    how = WriteTexCache(key, results_[i]) ? "built cache" : "built (cache write failed)";
                }
                Log("  %s: %ux%u, %zu mips, %s, %.0f ms", Narrow(job.path.filename().wstring()).c_str(), results_[i].width,
                    results_[i].height, results_[i].mips.size(), how, (NowSeconds() - t) * 1000.0);
            }
            catch (const std::exception& e)
            {
                errors_[i] = e.what();
            }
        }
    }

    struct Pending
    {
        TextureData source;
        TexCacheKey key;
        std::atomic<size_t> remaining{0};
        std::atomic<uint64_t> squaredError{0};
        double start = 0.0;
    };

    struct EncodeTask
    {
        size_t image, mip;
        uint32_t first, last;
    };

    void WorkEncode()
    {
        for (;;)
        {
            const size_t i = nextEncode_.fetch_add(1, std::memory_order_relaxed);
            if (i >= tasks_.size()) return;
            const auto& task = tasks_[i];
            auto* const pending = pending_[task.image].get();
            if (!pending) continue; // task construction failed; Finish reports the decode error
            auto& result = results_[task.image];
            const uint64_t error = EncodeScanRows(pending->source,result,task.mip,task.first,task.last);
            if (error) pending->squaredError.fetch_add(error,std::memory_order_relaxed);
            if (pending->remaining.fetch_sub(1,std::memory_order_acq_rel) != 1) continue;
            // Every block is visible to this worker before publishing the cache.
            try
            {
                if (result.format == DXGI_FORMAT_BC7_UNORM || result.format == DXGI_FORMAT_BC7_UNORM_SRGB)
                {
                    const double psnr = ApplyScanColorFloor(pending->source,result,
                        pending->squaredError.load(std::memory_order_relaxed));
                    if (result.BlockBytes() == 0)
                        Log("  %s: kept uncompressed (%.2f dB)",
                            Narrow(jobs_[task.image].path.filename().wstring()).c_str(),psnr);
                }
                pending->source = {};
                const bool cached = WriteTexCache(pending->key,result);
                Log("  %s: %ux%u, %zu mips, %s, %.0f ms",
                    Narrow(jobs_[task.image].path.filename().wstring()).c_str(),
                    result.width,result.height,result.mips.size(),cached ? "encoded, cached" : "encoded (cache write failed)",
                    (NowSeconds()-pending->start)*1000.0);
            }
            catch (const std::exception& e)
            {
                errors_[task.image] = e.what();
            }
        }
    }

    std::unique_ptr<std::barrier<>> encodeGate_;
    std::atomic<size_t> nextEncode_{0};
    std::mutex tasksMutex_;
    std::vector<std::unique_ptr<Pending>> pending_;
    std::vector<EncodeTask> tasks_;
    fs::path cacheDir_;
    std::vector<Job> jobs_;
    std::vector<TextureData> results_;
    std::vector<std::string> errors_;
    std::vector<uint8_t> cached_;   // 1: read from the cache, 2: flat height (no file)
    std::vector<std::thread> workers_;
    std::atomic<size_t> next_{0};
    unsigned threads_ = 0;
    double t0_ = 0;
    std::mutex doneMutex_;
    double done_ = 0;   // when the last worker finished (NowSeconds)
};

void LogRenderTimings(const RenderTimings& timings)
{
    Log("Render pass averages in ms (%llu sampled frames, CPU command recording)",
        static_cast<unsigned long long>(timings.frames));
    if (!timings.frames) return;

    PassTimings total;
    for (size_t i = 0; i < kTimedRenderPasses.size(); ++i)
    {
        const PassTimings& pass = timings.passes[i];
        if (timings.gpuAvailable)
            Log("  %-12s CPU %.3f  GPU %.3f", kTimedRenderPasses[i], pass.cpuMs, pass.gpuMs);
        else
            Log("  %-12s CPU %.3f  GPU unavailable", kTimedRenderPasses[i], pass.cpuMs);
        total.cpuMs += pass.cpuMs;
        total.gpuMs += pass.gpuMs;
    }
    if (timings.gpuAvailable)
        Log("  %-12s CPU %.3f  GPU %.3f", "passes total", total.cpuMs, total.gpuMs);
    else
        Log("  %-12s CPU %.3f  GPU unavailable", "passes total", total.cpuMs);
}

// GPU time of one still view at full clocks. A handful of frames after an idle wait measures the GPU's ramp-up more
// than the renderer (the same build read 2.37 to 5.72 ms on street_entry, 2026-12-21). So: back-to-back frames until
// the clocks have settled, then `seconds` in kBlocks blocks. The median block is the result; the spread says how much
// of a difference between two builds is noise.
template <class Frame>
void MeasureSteady(Renderer& renderer, double seconds, Frame&& frame)
{
    constexpr double kSettleSeconds = 1.0;
    constexpr size_t kBlocks = 5;
    auto run = [&](double duration) {
        renderer.ResetTimings();
        const double end = NowSeconds() + duration;
        do renderer.RenderFrame(frame(), false); while (NowSeconds() < end);
        renderer.WaitIdle();
        return renderer.AverageTimings();
    };
    auto gpuTotal = [](const RenderTimings& t) {
        double sum = 0.0;
        for (const PassTimings& p : t.passes) sum += p.gpuMs;
        return sum;
    };
    run(kSettleSeconds);
    std::vector<RenderTimings> blocks;
    for (size_t b = 0; b < kBlocks; ++b) blocks.push_back(run(seconds / static_cast<double>(kBlocks)));
    std::sort(blocks.begin(), blocks.end(), [&](const auto& x, const auto& y) { return gpuTotal(x) < gpuTotal(y); });
    LogRenderTimings(blocks[kBlocks / 2]);
    Log("steady timing: median of %zu blocks, spread %.3f ms", kBlocks, gpuTotal(blocks.back()) - gpuTotal(blocks.front()));
}

int Run(const fs::path& exeDir)
{
    const Args args = ParseArgs(SplitCommandLine(GetCommandLineW()));
    const std::vector<Args> captures = args.shotMode ? ReadCaptures(args) : std::vector<Args>{};
    g_interactive = !args.shotMode;
    const double tStart = NowSeconds();

    const fs::path root = FindProjectRoot(exeDir);
    Config cfg;
    std::string cfgError;
    const fs::path cfgPath = root / "data" / "scene.cfg";
    if (!cfg.Load(Narrow(cfgPath.wstring()), &cfgError)) Fail("config: " + cfgError);
    Log("project root: %s", Narrow(root.wstring()).c_str());

    EngineSettings settings = ReadEngineSettings(cfg);
    if (!args.switches.empty()) ApplySwitchArg(settings, args.switches);
    if (!args.ppr.empty())
    {
        ApplyPprArg(settings, args.ppr);
        Log("--ppr %s: [ppr] enabled = %d, plane = %s", args.ppr.c_str(), settings.pprEnabled ? 1 : 0, settings.pprPlane.c_str());
    }
    if (!args.d3dDebug.empty()) ApplyD3dDebugArg(settings, args.d3dDebug);
    if (!args.debugView.empty()) settings.debugView = DebugViewFromName(args.debugView);
    settings.debugLight = args.debugLight;
    if (settings.debugView != DEBUG_OFF || settings.debugLight >= 0)
        Log("debug view: %s, light %d", DebugViewName(settings.debugView), settings.debugLight);
    const std::vector<MaterialGPU> materials = ParseMaterials(cfg, settings.texSetPrefixes.size());

    AssetLoader loader;
    loader.Start(root, exeDir / "texcache", settings);

    const uint32_t width = args.width ? args.width : settings.width;
    const uint32_t height = args.height ? args.height : settings.height;
    Window window;
    window.Create(L"Stalwart", width, height, !args.shotMode);

    RendererDesc rd;
    rd.shaderDir = (exeDir / "shaders").wstring();
    rd.width = args.shotMode ? width : window.ClientWidth();
    rd.height = args.shotMode ? height : window.ClientHeight();
    rd.shadowMapSize = settings.shadowMapSize;
    rd.shadowDepthBias = settings.shadowDepthBias;
    rd.shadowSlopeBias = settings.shadowSlopeBias;
    rd.lampShadowSize = settings.lampShadowSize;
    rd.lampShadowDepthBias = settings.lampShadowDepthBias;
    rd.lampShadowSlopeBias = settings.lampShadowSlopeBias;
    rd.vsync = !args.shotMode && !args.noVsync;
    rd.ppr = settings.pprEnabled;
    rd.d3dDebug = settings.d3dDebug;
    rd.warp = args.warp;
    rd.drawEverything = args.drawAll;
    rd.msaa = args.msaa ? static_cast<uint32_t>(std::max(0, args.msaa)) : (args.warp ? 1u : settings.msaa);
    if (args.warp && !args.msaa && settings.msaa > 1)
        Log("msaa: 1 on the software adapter ([render] msaa = %u; --msaa overrides)", settings.msaa);
    Renderer renderer;
    try
    {
        renderer.Init(window.Handle(), rd);

        // The textures go up while the scene is built: this thread waits for the loader's workers, then uploads (about
        // 1 GB with 14 sets), and the main thread does not touch the renderer until it joins (only PprReady, Width and
        // Height are read). Startup then costs max(BuildScene, load + upload) instead of their sum.
        std::exception_ptr textureError;
        std::jthread textureUpload([&] {
            try
            {
                std::vector<TextureData> texSets;
                TextureData sky;
                loader.Finish(texSets, sky);
                renderer.UploadTextures(std::move(texSets), std::move(sky));
            }
            catch (const std::exception& e)
            {
                Log("ERROR during texture upload: %s", e.what());
                textureError = std::current_exception();
            }
            catch (...)
            {
                Log("ERROR during texture upload: unknown exception");
                textureError = std::current_exception();
            }
        });

        double t = NowSeconds();
        if (!args.dropCircuit.empty() && !args.shotMode) Fail("--drop-circuit requires a fixed-time capture");
        const uint32_t droppedCircuit = args.dropCircuit.empty() ? 0u : LightCircuitFromName(args.dropCircuit);
        if (droppedCircuit == LIGHT_CHANNEL_HERO) settings.heroSwitch = 0.0f;
        SceneGeometry scene = BuildScene(cfg, droppedCircuit);
        Log("BuildScene: %zu vertices, %zu triangles, %zu lights, %zu markers in %.0f ms", scene.mesh.vertices.size(),
            scene.mesh.indices.size() / 3, scene.lights.size(), scene.markers.size(), (NowSeconds() - t) * 1000.0);
        for (uint32_t idx : scene.mesh.indices)
            if (idx >= scene.mesh.vertices.size()) Fail("BuildScene returned an index out of range");
        // Mirrored puddles: the one active plane ([ppr] plane, a SceneGeometry::PuddlePlane id).
        const SceneGeometry::PuddlePlane* pprPlane = settings.pprEnabled ? FindPuddlePlane(scene, settings.pprPlane) : nullptr;
        if (settings.pprEnabled)
        {
            if (pprPlane)
                Log("ppr: plane %s at (%.3f, %.4f, %.3f), radius %.3f m%s", pprPlane->id.c_str(), pprPlane->center.x,
                    pprPlane->center.y, pprPlane->center.z, pprPlane->radius, renderer.PprReady() ? "" : " (renderer not ready: off)");
            else
            {
                std::string ids;
                for (const auto& p : scene.puddles) ids += (ids.empty() ? "" : ", ") + p.id;
                Log("ppr: off: [ppr] plane = '%s' is not a puddle of this scene (%s)", settings.pprPlane.c_str(), ids.c_str());
            }
        }
        auto withPpr = [&](FrameConstants fc) {
            fc.ppr = BuildPprFrame(pprPlane, renderer.PprReady(), settings.debugView, fc.viewProj, fc.cameraPos,
                                   renderer.Width(), renderer.Height());
            return fc;
        };

        Director director;
        director.Load(cfg, scene);
        Log("Director: %d shots", director.ShotCount());

        const double textureWait = NowSeconds();
        textureUpload.join();
        if (textureError) std::rethrow_exception(textureError);
        Log("textures ready: the main thread waited %.0f ms for them after the scene", (NowSeconds() - textureWait) * 1000.0);
        renderer.UploadScene(scene, materials);

        XMFLOAT4X4 sunViewProj;
        XMStoreFloat4x4(&sunViewProj, FitSunViewProj(XMLoadFloat3(&settings.sunDir), scene.boundsMin, scene.boundsMax, settings.shadowMapSize));
        const LightCounts lightCounts = CountLights(scene.lights);
        Log("startup complete in %.0f ms", (NowSeconds() - tStart) * 1000.0);

        uint64_t frameIndex = 0;
        if (args.shotMode)
        {
            // Every capture gets a fresh Director, so nothing of one picture reaches the next.
            auto capture = [&](const Args& job, Director& director) {
                if (job.shot < 0 || job.shot >= director.ShotCount())
                    Fail("--shot " + std::to_string(job.shot) + " is out of range (0.." + std::to_string(director.ShotCount() - 1) + ")");
                director.Seek(job.shot, job.time);
                ViewOverride view;
                if (!job.view.empty()) view = ReadView(cfg, job.view, scene);
                else if (!job.camera.empty()) view = ParseCameraArg(job.camera);
                if (job.hero >= 0.0f) view.heroWindowOn = job.hero;  // camera stays the Director's unless a view is active
                const int warmupFrames = job.warmup > 1 ? 1 : 0;
                double cpuSum = 0;
                renderer.ResetTimings();
                const double captureStart = args.warp ? NowSeconds() : 0.0;
                for (int i = 0; i < job.warmup; ++i)
                {
                    const bool measure = i >= warmupFrames;
                    const double f0 = measure ? NowSeconds() : 0;
                    director.Update(0.0, InputState{});
                    FrameConstants fc = withPpr(BuildFrameConstants(settings, director, sunViewProj, lightCounts, renderer.Width(),
                                                                    renderer.Height(), frameIndex++, view));
                    renderer.RenderFrame(fc, i == job.warmup - 1, measure);
                    if (measure) cpuSum += NowSeconds() - f0;
                }
                std::vector<uint8_t> pixels;
                uint32_t w = 0, h = 0;
                size_t pitch = 0;
                if (job.jitterAverage > 0)
                {   // The warm-up frame above is dropped; every averaged frame has the same scene time and its own offset.
                    renderer.ReadCapture(pixels, w, h, pitch);
                    AaReference reference(w, h);
                    for (int i = 0; i < job.jitterAverage; ++i)
                    {
                        FrameConstants fc = BuildFrameConstants(settings, director, sunViewProj, lightCounts, renderer.Width(),
                                                                renderer.Height(), frameIndex++, view);
                        const float2 offset = AaJitter(static_cast<uint32_t>(i));
                        JitterViewProj(fc, offset);
                        renderer.RenderFrame(withPpr(fc), true, false);
                        renderer.ReadCapture(pixels, w, h, pitch);
                        reference.Add(pixels.data(), pitch);
                    }
                    reference.Resolve(pixels, pitch);
                    SavePngRgb(job.out, w, h, pixels.data(), pitch);
                    Log("reference: mean of %d jittered frames, %ux%u -> %s", job.jitterAverage, w, h, Narrow(job.out).c_str());
                    return;
                }
                if (args.warp)
                    Log("WARP CPU frame submission %.3f ms/frame", cpuSum * 1000.0 / (job.warmup - warmupFrames));
                renderer.ReadCapture(pixels, w, h, pitch);
                if (args.warp)
                    Log("WARP GPU complete and read back in %.3f ms for %d frame(s)",
                        (NowSeconds() - captureStart) * 1000.0, job.warmup);
                SavePngRgb(job.out, w, h, pixels.data(), pitch);
                Log("shot %d t=%.2f %ux%u -> %s (%s)", job.shot, job.time, w, h, Narrow(job.out).c_str(), director.Status().c_str());
                if (job.steady > 0.0)
                {
                    MeasureSteady(renderer, job.steady, [&] {
                        return withPpr(BuildFrameConstants(settings, director, sunViewProj, lightCounts, renderer.Width(),
                                                           renderer.Height(), frameIndex++, view));
                    });
                    return;
                }
                LogRenderTimings(renderer.AverageTimings());
                Log("CPU frame submission %.3f ms/frame (includes Director update, slot waits and Present)",
                    cpuSum * 1000.0 / (job.warmup - warmupFrames));
            };
            for (const Args& job : captures)
            {
                const double t0 = NowSeconds();
                Director own;
                own.Load(cfg, scene);
                capture(job, own);
                if (captures.size() > 1)
                    Log("capture %s done in %.0f ms", Narrow(job.out).c_str(), (NowSeconds() - t0) * 1000.0);
            }
            return 0;
        }

        Gamepad pad;
        double prev = NowSeconds(), titleTimer = 0;
        int titleFrames = 0;
        while (window.PumpMessages())
        {
            if (window.TakeResized()) renderer.Resize(window.ClientWidth(), window.ClientHeight());
            if (window.Minimized()) { Sleep(16); prev = NowSeconds(); continue; }
            const double now = NowSeconds();
            const double dt = std::min(now - prev, 0.25);
            prev = now;

            InputState input = window.TakeInput();
            pad.Poll(now);
            pad.Apply(input);
            director.Update(dt, input);
            FrameConstants fc = withPpr(BuildFrameConstants(settings, director, sunViewProj, lightCounts, renderer.Width(),
                                                            renderer.Height(), frameIndex++));
            renderer.RenderFrame(fc, false);

            titleTimer += dt;
            ++titleFrames;
            if (titleTimer >= 0.5)
            {
                wchar_t extra[112];
                swprintf_s(extra, L"  |  %.1f fps  |  GPU %.2f ms%s", titleFrames / titleTimer,
                           renderer.LastGpuMilliseconds(), pad.Connected() ? L"  |  pad" : L"");
                window.SetTitle(Widen(director.Status()) + extra);
                titleTimer = 0;
                titleFrames = 0;
            }
        }
        renderer.WaitIdle();
        Log("exit after %llu frames", static_cast<unsigned long long>(frameIndex));
        LogRenderTimings(renderer.AverageTimings());
        return 0;
    }
    catch (const EngineError&)
    {
        throw; // Fail logged the error before unwinding.
    }
    catch (const std::exception& e)
    {
        Log("ERROR during renderer startup, frame or capture: %s", e.what());
        throw;
    }
    catch (...)
    {
        Log("ERROR during renderer startup, frame or capture: unknown exception");
        throw;
    }
}

} // namespace
} // namespace sw

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
    fs::path exeDir;
    try
    {
        exeDir = sw::ExeDir();
    }
    catch (...)
    {
        return 3;
    }
    sw::LogOpen((exeDir / "stalwart.log").wstring());
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int code = 1;
    try
    {
        // The platform runtime (Gaming Runtime on the GDK targets) outlives everything Run creates, input included.
        const sw::PlatformRuntime platform;
        sw::Log("platform: %s", sw::PlatformRuntime::Describe());
        code = sw::Run(exeDir);
    }
    catch (const std::exception& e)
    {
        sw::ErrorOut(e.what());
        code = 1;
    }
    catch (...)
    {
        sw::ErrorOut("unknown exception");
        code = 1;
    }
    sw::LogClose();
    return code;
}

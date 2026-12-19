// image_io.cpp - WIC PNG decode/encode, a Radiance RGBE reader, and CPU mip generation.
#include "image_io.h"
#include <DirectXPackedVector.h>
#include <wincodec.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>

namespace sw {

namespace {

// Initialises COM (MTA) for the calling thread for the lifetime of the object.
struct ComScope
{
    bool owns = false;
    ComScope()
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        owns = SUCCEEDED(hr);  // RPC_E_CHANGED_MODE: already initialised as STA, which is fine for WIC
    }
    ~ComScope() { if (owns) CoUninitialize(); }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

ComPtr<IWICImagingFactory> CreateWic()
{
    ComPtr<IWICImagingFactory> wic;
    SW_CHECK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    return wic;
}

float SrgbToLinear(float c)
{
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float c)
{
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

const std::array<float, 65536>& SrgbDecodeLut16()
{
    static const std::array<float, 65536> lut = [] {
        std::array<float, 65536> t{};
        for (size_t i = 0; i < t.size(); ++i) t[i] = SrgbToLinear(static_cast<float>(i) / 65535.0f);
        return t;
    }();
    return lut;
}

uint8_t ToUnorm8(float v)
{
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// One 2x2 box-filter step on float RGBA. Odd sizes clamp the second tap.
std::vector<float> Downsample(const std::vector<float>& src, uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh)
{
    std::vector<float> dst(static_cast<size_t>(dw) * dh * 4);
    for (uint32_t y = 0; y < dh; ++y)
    {
        uint32_t y0 = std::min(2 * y, sh - 1), y1 = std::min(2 * y + 1, sh - 1);
        for (uint32_t x = 0; x < dw; ++x)
        {
            uint32_t x0 = std::min(2 * x, sw - 1), x1 = std::min(2 * x + 1, sw - 1);
            const float* a = &src[(static_cast<size_t>(y0) * sw + x0) * 4];
            const float* b = &src[(static_cast<size_t>(y0) * sw + x1) * 4];
            const float* c = &src[(static_cast<size_t>(y1) * sw + x0) * 4];
            const float* d = &src[(static_cast<size_t>(y1) * sw + x1) * 4];
            float* o = &dst[(static_cast<size_t>(y) * dw + x) * 4];
            for (int k = 0; k < 4; ++k) o[k] = 0.25f * (a[k] + b[k] + c[k] + d[k]);
        }
    }
    return dst;
}

uint32_t MipCount(uint32_t w, uint32_t h)
{
    uint32_t n = 1;
    while (w > 1 || h > 1) { w = std::max(1u, w / 2); h = std::max(1u, h / 2); ++n; }
    return n;
}

} // namespace

// ---------------------------------------------------------------------------- PNG

TextureData LoadPngTexture(const std::wstring& path, TexEncoding encoding)
{
    ComScope com;
    ComPtr<IWICImagingFactory> wic = CreateWic();

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) Fail("cannot open image " + Narrow(path) + ": " + HrText(hr));
    ComPtr<IWICBitmapFrameDecode> frame;
    SW_CHECK(decoder->GetFrame(0, &frame));
    UINT w = 0, h = 0;
    SW_CHECK(frame->GetSize(&w, &h));
    if (w == 0 || h == 0 || w > kMaxImageExtent || h > kMaxImageExtent) Fail("bad image size in " + Narrow(path));

    WICPixelFormatGUID srcFormat{};
    SW_CHECK(frame->GetPixelFormat(&srcFormat));
    ComPtr<IWICComponentInfo> info;
    SW_CHECK(wic->CreateComponentInfo(srcFormat, &info));
    ComPtr<IWICPixelFormatInfo> pfInfo;
    SW_CHECK(info.As(&pfInfo));
    UINT bpp = 0, channels = 0;
    SW_CHECK(pfInfo->GetBitsPerPixel(&bpp));
    SW_CHECK(pfInfo->GetChannelCount(&channels));
    const bool wide = channels > 0 && bpp / channels > 8;

    // Integer 8 -> 8 and 16 -> 16 bit conversions only reorder/add channels, so no gamma
    // change is involved; we do the 16 -> 8 quantisation ourselves.
    const WICPixelFormatGUID target = wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppRGBA;
    ComPtr<IWICBitmapSource> source = frame;
    if (srcFormat != target)
    {
        ComPtr<IWICFormatConverter> conv;
        SW_CHECK(wic->CreateFormatConverter(&conv));
        SW_CHECK(conv->Initialize(frame.Get(), target, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
        source = conv;
    }

    // Block compression needs mip 0 in whole 4x4 blocks, and every map of a scan set must keep the same size so its
    // maps stay aligned. A scan whose size is not a multiple of four (Poly Haven's cotton_jersey is 2048x2050) loses
    // its last 1-3 rows and columns here, for every map alike: 0.1 % of the tile, a quarter of a millimetre there.
    w = ScanLoadExtent(w);
    h = ScanLoadExtent(h);
    const WICRect crop{0, 0, static_cast<INT>(w), static_cast<INT>(h)};
    const size_t pixels = static_cast<size_t>(w) * h;
    std::vector<uint16_t> src16(pixels * 4);
    // Gray PNGs are copied as stored: WIC's 16-bit gray -> 64bppRGBA converter changes the values (it is not a plain
    // channel copy; checked against a zlib decode of concrete_panels_disp_2k.png). Height keeps only channel 0.
    const bool gray16 = srcFormat == GUID_WICPixelFormat16bppGray, gray8 = srcFormat == GUID_WICPixelFormat8bppGray;
    if (gray16 || gray8)
    {
        std::vector<uint8_t> raw(pixels * (gray16 ? 2 : 1));
        SW_CHECK(frame->CopyPixels(&crop, w * (gray16 ? 2 : 1), static_cast<UINT>(raw.size()), raw.data()));
        for (size_t i = 0; i < pixels; ++i)
        {
            uint16_t v = 0;
            if (gray16) std::memcpy(&v, &raw[i * 2], 2);
            else v = static_cast<uint16_t>(raw[i] * 257u);
            src16[i * 4 + 0] = src16[i * 4 + 1] = src16[i * 4 + 2] = v;
            src16[i * 4 + 3] = 65535;
        }
    }
    else if (wide)
    {
        SW_CHECK(source->CopyPixels(&crop, w * 8, static_cast<UINT>(pixels * 8), reinterpret_cast<BYTE*>(src16.data())));
    }
    else
    {
        std::vector<uint8_t> src8(pixels * 4);
        SW_CHECK(source->CopyPixels(&crop, w * 4, static_cast<UINT>(pixels * 4), src8.data()));
        for (size_t i = 0; i < src8.size(); ++i) src16[i] = static_cast<uint16_t>(src8[i] * 257u);
    }

    TextureData tex;
    tex.width = w;
    tex.height = h;
    const uint32_t levels = MipCount(w, h);
    tex.mips.resize(levels);
    if (encoding == TexEncoding::Height)
    {   // The first channel at 16 bits: gray PNGs replicate it into RGB, and gray + alpha keeps it in R.
        tex.bytesPerPixel = 2;
        tex.format = DXGI_FORMAT_R16_UNORM;
        std::vector<float> cur(pixels);
        tex.mips[0].resize(pixels * 2);
        auto* out0 = reinterpret_cast<uint16_t*>(tex.mips[0].data());
        for (size_t i = 0; i < pixels; ++i)
        {
            out0[i] = src16[i * 4];
            cur[i] = static_cast<float>(src16[i * 4]);
        }
        uint32_t cw = w, ch = h;
        for (uint32_t level = 1; level < levels; ++level)
        {
            const uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
            std::vector<float> next(static_cast<size_t>(nw) * nh);
            for (uint32_t y = 0; y < nh; ++y)
            {
                const uint32_t y0 = std::min(2 * y, ch - 1), y1 = std::min(2 * y + 1, ch - 1);
                for (uint32_t x = 0; x < nw; ++x)
                {
                    const uint32_t x0 = std::min(2 * x, cw - 1), x1 = std::min(2 * x + 1, cw - 1);
                    next[static_cast<size_t>(y) * nw + x] = 0.25f * (cur[static_cast<size_t>(y0) * cw + x0] + cur[static_cast<size_t>(y0) * cw + x1] +
                                                                     cur[static_cast<size_t>(y1) * cw + x0] + cur[static_cast<size_t>(y1) * cw + x1]);
                }
            }
            cur.swap(next);
            cw = nw;
            ch = nh;
            tex.mips[level].resize(cur.size() * 2);
            auto* out = reinterpret_cast<uint16_t*>(tex.mips[level].data());
            for (size_t i = 0; i < cur.size(); ++i) out[i] = static_cast<uint16_t>(std::clamp(cur[i], 0.0f, 65535.0f) + 0.5f);
        }
        return tex;
    }
    tex.bytesPerPixel = 4;
    tex.format = encoding == TexEncoding::Srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;

    // Mip 0: quantise the stored values directly (no linear round trip).
    tex.mips[0].resize(pixels * 4);
    for (size_t i = 0; i < pixels * 4; ++i) tex.mips[0][i] = static_cast<uint8_t>((src16[i] * 255u + 32767u) / 65535u);
    if (levels == 1) return tex;

    // Mip 1 straight from the 16-bit source in filter space (linear light for albedo).
    const auto& lut = SrgbDecodeLut16();
    const bool srgb = encoding == TexEncoding::Srgb;
    auto decode = [&](size_t i, int k) -> float {
        uint16_t v = src16[i * 4 + k];
        return (srgb && k < 3) ? lut[v] : static_cast<float>(v) / 65535.0f;
    };
    uint32_t pw = w, ph = h;
    uint32_t cw = std::max(1u, w / 2), ch = std::max(1u, h / 2);
    std::vector<float> cur(static_cast<size_t>(cw) * ch * 4);
    for (uint32_t y = 0; y < ch; ++y)
    {
        uint32_t y0 = std::min(2 * y, ph - 1), y1 = std::min(2 * y + 1, ph - 1);
        for (uint32_t x = 0; x < cw; ++x)
        {
            uint32_t x0 = std::min(2 * x, pw - 1), x1 = std::min(2 * x + 1, pw - 1);
            size_t a = static_cast<size_t>(y0) * pw + x0, b = static_cast<size_t>(y0) * pw + x1;
            size_t c = static_cast<size_t>(y1) * pw + x0, d = static_cast<size_t>(y1) * pw + x1;
            float* o = &cur[(static_cast<size_t>(y) * cw + x) * 4];
            for (int k = 0; k < 4; ++k) o[k] = 0.25f * (decode(a, k) + decode(b, k) + decode(c, k) + decode(d, k));
        }
    }
    src16.clear();
    src16.shrink_to_fit();

    for (uint32_t level = 1; level < levels; ++level)
    {
        auto& out = tex.mips[level];
        out.resize(static_cast<size_t>(cw) * ch * 4);
        for (size_t i = 0; i < static_cast<size_t>(cw) * ch; ++i)
            for (int k = 0; k < 4; ++k)
                out[i * 4 + k] = ToUnorm8((srgb && k < 3) ? LinearToSrgb(cur[i * 4 + k]) : cur[i * 4 + k]);
        if (level + 1 < levels)
        {
            uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
            cur = Downsample(cur, cw, ch, nw, nh);
            cw = nw;
            ch = nh;
        }
    }
    return tex;
}

// ---------------------------------------------------------------------------- Radiance HDR

TextureData LoadRadianceHdr(const std::wstring& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) Fail("cannot open " + Narrow(path));
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const std::string name = Narrow(path);
    size_t pos = 0;
    auto readLine = [&](std::string& line) -> bool {
        line.clear();
        while (pos < file.size() && file[pos] != '\n') line.push_back(static_cast<char>(file[pos++]));
        if (pos >= file.size()) return false;
        ++pos;  // '\n'
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };

    std::string line;
    if (!readLine(line) || line.rfind("#?", 0) != 0) Fail(name + ": not a Radiance file");
    bool xyze = false;
    for (;;)
    {
        if (!readLine(line)) Fail(name + ": truncated header");
        if (line.empty()) break;
        if (line.rfind("FORMAT=", 0) == 0)
        {
            if (line == "FORMAT=32-bit_rle_xyze") xyze = true;
            else if (line != "FORMAT=32-bit_rle_rgbe") Fail(name + ": unsupported " + line);
        }
    }
    if (xyze) Log("warning: %s is XYZE; loading it as RGB", name.c_str());

    // Resolution string. Supports -Y H +X W (top-down) and +Y H +X W (bottom-up).
    if (!readLine(line)) Fail(name + ": missing resolution");
    char ySign = 0, xSign = 0, yAxis = 0, xAxis = 0;
    int h = 0, w = 0;
    if (sscanf_s(line.c_str(), "%c%c %d %c%c %d", &ySign, 1, &yAxis, 1, &h, &xSign, 1, &xAxis, 1, &w) != 6 ||
        yAxis != 'Y' || xAxis != 'X' || xSign != '+' || w <= 0 || h <= 0 || w > 32768 || h > 32768)
        Fail(name + ": unsupported resolution line '" + line + "'");
    const bool flipY = ySign == '+';

    const size_t pixels = static_cast<size_t>(w) * h;
    std::vector<uint8_t> rgbe(pixels * 4);
    std::vector<uint8_t> scan(static_cast<size_t>(w) * 4);
    auto need = [&](size_t n) { if (pos + n > file.size()) Fail(name + ": truncated pixel data"); };

    for (int y = 0; y < h; ++y)
    {
        uint8_t* out = &rgbe[static_cast<size_t>(flipY ? h - 1 - y : y) * w * 4];
        need(4);
        const uint8_t* p = &file[pos];
        const bool newRle = w >= 8 && w < 32768 && p[0] == 2 && p[1] == 2 && (p[2] & 0x80) == 0;
        if (newRle)
        {
            if (((p[2] << 8) | p[3]) != w) Fail(name + ": scanline width mismatch");
            pos += 4;
            for (int c = 0; c < 4; ++c)
            {
                int x = 0;
                while (x < w)
                {
                    need(1);
                    uint8_t count = file[pos++];
                    if (count > 128)
                    {
                        int run = count - 128;
                        need(1);
                        uint8_t v = file[pos++];
                        if (x + run > w) Fail(name + ": bad RLE run");
                        for (int i = 0; i < run; ++i) scan[static_cast<size_t>(x++) * 4 + c] = v;
                    }
                    else
                    {
                        if (count == 0 || x + count > w) Fail(name + ": bad RLE dump");
                        need(count);
                        for (int i = 0; i < count; ++i) scan[static_cast<size_t>(x++) * 4 + c] = file[pos++];
                    }
                }
            }
            memcpy(out, scan.data(), scan.size());
        }
        else
        {
            // Flat pixels or old-style RLE (1,1,1,n repeats the previous pixel n << shift times).
            int x = 0, shift = 0;
            while (x < w)
            {
                need(4);
                const uint8_t* q = &file[pos];
                pos += 4;
                if (q[0] == 1 && q[1] == 1 && q[2] == 1)
                {
                    if (x == 0) Fail(name + ": old-style run at scanline start");
                    size_t run = static_cast<size_t>(q[3]) << shift;
                    if (x + run > static_cast<size_t>(w)) Fail(name + ": bad old-style run");
                    for (size_t i = 0; i < run; ++i, ++x) memcpy(out + x * 4, out + (x - 1) * 4, 4);
                    shift += 8;
                }
                else
                {
                    memcpy(out + x * 4, q, 4);
                    ++x;
                    shift = 0;
                }
            }
        }
    }

    // RGBE -> float RGBA, then a full box-filtered mip chain, stored as half floats.
    std::vector<float> cur(pixels * 4);
    for (size_t i = 0; i < pixels; ++i)
    {
        const uint8_t* e = &rgbe[i * 4];
        float* o = &cur[i * 4];
        if (e[3] == 0) { o[0] = o[1] = o[2] = 0.0f; }
        else
        {
            float s = std::ldexp(1.0f, static_cast<int>(e[3]) - (128 + 8));
            o[0] = (e[0] + 0.5f) * s;
            o[1] = (e[1] + 0.5f) * s;
            o[2] = (e[2] + 0.5f) * s;
        }
        o[3] = 1.0f;
    }

    TextureData tex;
    tex.width = static_cast<uint32_t>(w);
    tex.height = static_cast<uint32_t>(h);
    tex.bytesPerPixel = 8;
    tex.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    const uint32_t levels = MipCount(tex.width, tex.height);
    tex.mips.resize(levels);
    uint32_t cw = tex.width, ch = tex.height;
    for (uint32_t level = 0; level < levels; ++level)
    {
        auto& out = tex.mips[level];
        out.resize(static_cast<size_t>(cw) * ch * 8);
        auto* halfs = reinterpret_cast<DirectX::PackedVector::HALF*>(out.data());
        for (size_t i = 0; i < static_cast<size_t>(cw) * ch * 4; ++i)
            halfs[i] = DirectX::PackedVector::XMConvertFloatToHalf(std::min(cur[i], 65000.0f));
        if (level + 1 < levels)
        {
            uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
            cur = Downsample(cur, cw, ch, nw, nh);
            cw = nw;
            ch = nh;
        }
    }
    return tex;
}

// ---------------------------------------------------------------------------- PNG writer

void SavePngRgb(const std::wstring& path, uint32_t width, uint32_t height, const uint8_t* rgba, size_t rowPitch)
{
    ComScope com;
    ComPtr<IWICImagingFactory> wic = CreateWic();

    std::vector<uint8_t> bgr(static_cast<size_t>(width) * height * 3);
    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* s = rgba + y * rowPitch;
        uint8_t* d = &bgr[static_cast<size_t>(y) * width * 3];
        for (uint32_t x = 0; x < width; ++x)
        {
            d[x * 3 + 0] = s[x * 4 + 2];
            d[x * 3 + 1] = s[x * 4 + 1];
            d[x * 3 + 2] = s[x * 4 + 0];
        }
    }

    ComPtr<IWICStream> stream;
    SW_CHECK(wic->CreateStream(&stream));
    HRESULT hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (FAILED(hr)) Fail("cannot write " + Narrow(path) + ": " + HrText(hr));
    ComPtr<IWICBitmapEncoder> encoder;
    SW_CHECK(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    SW_CHECK(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    SW_CHECK(encoder->CreateNewFrame(&frame, &props));
    SW_CHECK(frame->Initialize(props.Get()));
    SW_CHECK(frame->SetSize(width, height));
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    SW_CHECK(frame->SetPixelFormat(&fmt));
    if (fmt != GUID_WICPixelFormat24bppBGR) Fail("PNG encoder refused 24bpp BGR");
    SW_CHECK(frame->WritePixels(height, width * 3, static_cast<UINT>(bgr.size()), bgr.data()));
    SW_CHECK(frame->Commit());
    SW_CHECK(encoder->Commit());
}

} // namespace sw

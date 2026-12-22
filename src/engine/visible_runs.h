// visible_runs.h - which stretches of the triangle list a camera can see (engine track).
// The scene is static and its triangles must be drawn in list order: where two surfaces lie in one plane, the order
// decides which one shows. So nothing is sorted. The list is cut into short consecutive runs, each with a bounding
// sphere and a cone around its normals, and every frame draws the runs that touch the frustum and do not all face
// away. A skipped run cannot own a pixel, so the picture stays the same byte for byte.
//   - Generators emit an object at a time, so consecutive triangles are neighbours and a run is a small thing.
//   - A run closes early when the next triangle would stretch it far beyond what it covers so far (the generator moved
//     on to another object), so one far triangle never keeps a large sphere alive.
//   - Runs with little between them are drawn as one: a draw costs more than a few hundred clipped triangles.
// CPU only and header-only, so tools/runstest.cpp checks it against brute force without a GPU.
#pragma once
#include "shared/shader_shared.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sw {

struct TriRun
{
    float3 center;
    float radius;
    float3 axis;        // mean normal of the front sides
    float cutoff;       // sine of the widest angle between axis and a normal; 2 = the run faces every way
    uint32_t first;     // in triangles
    uint32_t count;
};

struct DrawRange { uint32_t first, count; };   // in triangles

constexpr uint32_t kRunTriangles = 128;    // longest run
constexpr uint32_t kRunMinTriangles = 24;  // a run may close early only after this many
constexpr uint32_t kRunJoinGap = 384;      // hidden triangles worth drawing to save a draw call

namespace runs_detail {
inline float3 Sub(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float Dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float3 Cross(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(float3 a) { return std::sqrt(Dot(a, a)); }
} // namespace runs_detail

// Front faces are clockwise in a left-handed world, so the front normal of a, b, c is (b - a) x (c - a).
template <class Vtx>
inline TriRun MakeRun(const std::vector<Vtx>& verts, const std::vector<uint32_t>& idx, uint32_t first, uint32_t count)
{
    using namespace runs_detail;
    TriRun r = {};
    r.first = first;
    r.count = count;
    float3 lo = verts[idx[3 * first]].pos, hi = lo;
    for (uint32_t i = 3 * first; i < 3 * (first + count); ++i)
    {
        const float3 p = verts[idx[i]].pos;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    r.center = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    for (uint32_t i = 3 * first; i < 3 * (first + count); ++i)
        r.radius = std::max(r.radius, Length(Sub(verts[idx[i]].pos, r.center)));
    r.radius = r.radius * 1.0001f + 1e-4f;

    std::array<float3, kRunTriangles> normals;
    uint32_t n = 0;
    float3 sum = {0, 0, 0};
    for (uint32_t t = first; t < first + count; ++t)
    {
        const float3 a = verts[idx[3 * t]].pos;
        const float3 c = Cross(Sub(verts[idx[3 * t + 1]].pos, a), Sub(verts[idx[3 * t + 2]].pos, a));
        const float len = Length(c);
        if (len < 1e-12f) continue;   // no area: draws nothing
        normals[n] = {c.x / len, c.y / len, c.z / len};
        sum = {sum.x + normals[n].x, sum.y + normals[n].y, sum.z + normals[n].z};
        ++n;
    }
    r.cutoff = 2.0f;
    const float len = Length(sum);
    if (n == 0 || len < 1e-3f) return r;
    r.axis = {sum.x / len, sum.y / len, sum.z / len};
    float narrow = 1.0f;
    for (uint32_t i = 0; i < n; ++i) narrow = std::min(narrow, Dot(normals[i], r.axis));
    if (narrow > 0.1f) r.cutoff = std::sqrt(std::max(0.0f, 1.0f - narrow * narrow));
    return r;
}

template <class Vtx>
inline std::vector<TriRun> BuildRuns(const std::vector<Vtx>& verts, const std::vector<uint32_t>& idx)
{
    std::vector<TriRun> runs;
    const uint32_t total = static_cast<uint32_t>(idx.size() / 3);
    runs.reserve(total / 96 + 1);
    uint32_t first = 0;
    float3 lo = {}, hi = {};
    auto grow = [&](uint32_t t, float3 a, float3 b, float3& outLo, float3& outHi) {
        for (int k = 0; k < 3; ++k)
        {
            const float3 p = verts[idx[3 * t + k]].pos;
            a = {std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)};
            b = {std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)};
        }
        outLo = a;
        outHi = b;
    };
    auto diagonal = [](float3 a, float3 b) { return runs_detail::Length(runs_detail::Sub(b, a)); };
    for (uint32_t t = 0; t < total; ++t)
    {
        const float3 p = verts[idx[3 * t]].pos;
        if (t == first) { grow(t, p, p, lo, hi); continue; }
        float3 nlo, nhi;
        grow(t, lo, hi, nlo, nhi);
        const uint32_t have = t - first;
        const bool jump = have >= kRunMinTriangles && diagonal(nlo, nhi) > 1.6f * diagonal(lo, hi) + 0.05f;
        if (have == kRunTriangles || jump)
        {
            runs.push_back(MakeRun(verts, idx, first, have));
            first = t;
            grow(t, p, p, lo, hi);
            continue;
        }
        lo = nlo;
        hi = nhi;
    }
    if (total > first) runs.push_back(MakeRun(verts, idx, first, total - first));
    return runs;
}

struct RunView
{
    std::array<float4, 6> planes;   // inside: dot(xyz, p) + w >= 0, xyz of length 1
    float3 eye;
};

inline RunView MakeRunView(const float4x4& m, float3 eye)   // clip = row vector (p, 1) * m, 0 <= z <= w
{
    RunView v = {};
    v.eye = eye;
    auto column = [&](int c) { return float4{m.m[0][c], m.m[1][c], m.m[2][c], m.m[3][c]}; };
    const float4 x = column(0), y = column(1), z = column(2), w = column(3);
    const std::array<float4, 6> raw = {float4{w.x + x.x, w.y + x.y, w.z + x.z, w.w + x.w}, float4{w.x - x.x, w.y - x.y, w.z - x.z, w.w - x.w},
                                       float4{w.x + y.x, w.y + y.y, w.z + y.z, w.w + y.w}, float4{w.x - y.x, w.y - y.y, w.z - y.z, w.w - y.w},
                                       z, float4{w.x - z.x, w.y - z.y, w.z - z.z, w.w - z.w}};
    for (size_t i = 0; i < raw.size(); ++i)
    {
        const float len = std::sqrt(raw[i].x * raw[i].x + raw[i].y * raw[i].y + raw[i].z * raw[i].z);
        const float s = len > 1e-20f ? 1.0f / len : 0.0f;
        v.planes[i] = {raw[i].x * s, raw[i].y * s, raw[i].z * s, len > 1e-20f ? raw[i].w * s : 1.0f};
    }
    return v;
}

inline bool RunVisible(const TriRun& r, const RunView& v)
{
    using namespace runs_detail;
    const float3 d = Sub(r.center, v.eye);
    const float dist = Length(d);
    // Slack for float positions and the rasteriser's 1/256 pixel grid: grazing and border runs are always drawn.
    const float slack = 0.002f + 0.0005f * dist;
    for (const float4& p : v.planes)
        if (p.x * r.center.x + p.y * r.center.y + p.z * r.center.z + p.w < -(r.radius + slack)) return false;
    // Every triangle faces away when the view ray to any point of the sphere stays inside the cone's complement
    // (the test of meshoptimizer's cluster cones, sphere form).
    return !(r.cutoff <= 1.0f && Dot(d, r.axis) >= r.cutoff * dist + r.radius + 4.0f * slack);
}

// The visible stretches in list order. join: hidden triangles between two visible runs that are drawn anyway.
inline void VisibleRanges(const std::vector<TriRun>& runs, const RunView& v, std::vector<DrawRange>& out, uint32_t join = kRunJoinGap)
{
    out.clear();
    for (const TriRun& r : runs)
    {
        if (!RunVisible(r, v)) continue;
        if (!out.empty() && r.first - (out.back().first + out.back().count) <= join)
            out.back().count = r.first + r.count - out.back().first;
        else
            out.push_back({r.first, r.count});
    }
}

} // namespace sw

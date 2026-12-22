// runstest.cpp - the renderer never skips a triangle that could be seen (src/engine/visible_runs.h). Engine track.
//   1. cover     the runs cut the real scene's triangle list into consecutive stretches, nothing missing or twice
//   2. safe      in every [view.*] camera, each triangle of each skipped run is off screen or faces away (brute force,
//                double precision, winding taken from the projected triangle and not from the cone's own normals)
//   3. ranges    the draws are in list order, do not overlap, and hold every visible run
//   4. worth it  the share of triangles still drawn and the number of draws, printed per view and bounded overall
//   5. depth     the compact position list leads every index to the same position bits, each position stored once
// Planted mistakes (a cone facing the other way, a frustum seen from elsewhere) must be caught by check 2.
#include "config.h"
#include "engine/depth_mesh.h"
#include "engine/visible_runs.h"
#include "interfaces.h"

#include <DirectXMath.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

using namespace sw;
using namespace DirectX;

namespace {

int g_fail = 0;

void Check(bool ok, const std::string& what)
{
    if (ok) return;
    ++g_fail;
    std::printf("  FAIL %s\n", what.c_str());
}

struct Cam { std::string name; float3 eye; float4x4 vp; };

Cam MakeCam(const std::string& name, float3 eye, float3 look, float fov)
{
    Cam c{name, eye, {}};
    const XMVECTOR e = XMLoadFloat3(&eye), t = XMLoadFloat3(&look);
    const XMMATRIX view = XMMatrixLookAtLH(e, t, XMVectorSet(0, 1, 0, 0));
    XMStoreFloat4x4(&c.vp, XMMatrixMultiply(view, XMMatrixPerspectiveFovLH(XMConvertToRadians(fov), 16.0f / 9.0f, 0.05f, 2000.0f)));
    return c;
}

// Can this triangle own a pixel? Exact up to a hair (1e-9): off one clip plane, or counter-clockwise on screen.
bool CanShow(const float3* p, const Cam& c)
{
    double clip[3][4];
    for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 4; ++j)
            clip[k][j] = double(p[k].x) * c.vp.m[0][j] + double(p[k].y) * c.vp.m[1][j] + double(p[k].z) * c.vp.m[2][j] + c.vp.m[3][j];
    for (int plane = 0; plane < 6; ++plane)
    {
        bool out = true;
        for (const auto& q : clip)
        {
            const double d[6] = {q[3] + q[0], q[3] - q[0], q[3] + q[1], q[3] - q[1], q[2], q[3] - q[2]};
            out = out && d[plane] < 0;
        }
        if (out) return false;
    }
    // The sign of the 3x3 determinant of (x, y, w) is the winding on screen, for vertices behind the eye too.
    const auto& a = clip[0]; const auto& b = clip[1]; const auto& d = clip[2];
    const double det = a[0] * (b[1] * d[3] - d[1] * b[3]) - a[1] * (b[0] * d[3] - d[0] * b[3]) + a[3] * (b[0] * d[1] - d[0] * b[1]);
    return det < -1e-9;   // clockwise with y up
}

size_t WronglySkipped(const SceneGeometry& g, const std::vector<TriRun>& runs, const RunView& v, const Cam& c)
{
    size_t bad = 0;
    for (const TriRun& r : runs)
    {
        if (RunVisible(r, v)) continue;
        for (uint32_t t = r.first; t < r.first + r.count; ++t)
        {
            const float3 p[3] = {g.mesh.vertices[g.mesh.indices[3 * t]].pos, g.mesh.vertices[g.mesh.indices[3 * t + 1]].pos,
                                 g.mesh.vertices[g.mesh.indices[3 * t + 2]].pos};
            bad += CanShow(p, c) ? 1 : 0;
        }
    }
    return bad;
}

} // namespace

int main()
{
    Config cfg;
    std::filesystem::path root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::string err;
    if (!cfg.Load((root / "data" / "scene.cfg").string(), &err)) { std::printf("runstest: %s\n", err.c_str()); return 2; }
    const SceneGeometry g = BuildScene(cfg);
    const uint32_t total = static_cast<uint32_t>(g.mesh.indices.size() / 3);
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    auto t0 = Clock::now();
    const std::vector<TriRun> runs = BuildRuns(g.mesh.vertices, g.mesh.indices);
    std::printf("%u triangles in %zu runs (%.0f ms, %.1f MB)\n", total, runs.size(), ms(t0), runs.size() * sizeof(TriRun) / 1048576.0);

    uint32_t next = 0;
    bool whole = true;
    for (const TriRun& r : runs) { whole = whole && r.first == next && r.count > 0 && r.count <= kRunTriangles; next = r.first + r.count; }
    Check(whole && next == total, "the runs cover the triangle list once, in order");

    t0 = Clock::now();
    const DepthMesh depth = BuildDepthMesh(g.mesh.vertices, g.mesh.indices);
    std::printf("depth mesh: %zu positions for %zu vertices (%.0f ms)\n", depth.positions.size(), g.mesh.vertices.size(), ms(t0));
    auto wrong = [&](const DepthMesh& m) {
        size_t n = m.indices.size() == g.mesh.indices.size() ? 0 : 1;
        for (size_t i = 0; i < std::min(m.indices.size(), g.mesh.indices.size()); ++i)
            n += std::memcmp(&m.positions[m.indices[i]], &g.mesh.vertices[g.mesh.indices[i]].pos, sizeof(float3)) ? 1 : 0;
        return n;
    };
    Check(wrong(depth) == 0, "every depth index leads to the same position bits");
    DepthMesh moved = depth;
    moved.positions[moved.indices[0]].x = std::nextafter(moved.positions[moved.indices[0]].x, 1e9f);
    Check(wrong(moved) > 0, "mutation: a position off by one bit is caught");

    double drawn = 0;
    size_t views = 0, mostDraws = 0;
    size_t caughtCone = 0, caughtFrustum = 0;
    std::vector<TriRun> flipped = runs;
    for (TriRun& r : flipped) r.axis = {-r.axis.x, -r.axis.y, -r.axis.z};
    for (const std::string& sec : cfg.SectionsWithPrefix("view."))
    {
        // Rooms give their cameras relative to a named frame; an outdoor numeric eye is enough here, plus the hero flat's window.
        if (cfg.List(sec, "eye").size() != 3) continue;
        const Cam c = MakeCam(sec.substr(5), cfg.Vec3(sec, "eye"), cfg.Vec3(sec, "look"), cfg.Num(sec, "fov", 50));
        const RunView v = MakeRunView(c.vp, c.eye);
        std::vector<DrawRange> ranges;
        t0 = Clock::now();
        VisibleRanges(runs, v, ranges);
        const double took = ms(t0);
        uint64_t sum = 0;
        uint32_t end = 0;
        bool ordered = true;
        for (const DrawRange& d : ranges) { ordered = ordered && d.first >= end && d.count > 0; end = d.first + d.count; sum += d.count; }
        Check(ordered && end <= total, c.name + ": draws are in list order and do not overlap");
        size_t at = 0;
        uint64_t visible = 0;
        bool held = true;
        for (const TriRun& r : runs)
        {
            if (!RunVisible(r, v)) continue;
            visible += r.count;
            while (at < ranges.size() && ranges[at].first + ranges[at].count <= r.first) ++at;
            held = held && at < ranges.size() && ranges[at].first <= r.first && r.first + r.count <= ranges[at].first + ranges[at].count;
        }
        Check(held, c.name + ": every visible run is drawn");
        const size_t bad = WronglySkipped(g, runs, v, c);
        Check(bad == 0, c.name + ": " + std::to_string(bad) + " skipped triangles could be seen");
        std::printf("  %-28s visible %5.1f %%  drawn %5.1f %%  in %4zu draws, %.2f ms\n", c.name.c_str(), 100.0 * visible / total,
                    100.0 * sum / total, ranges.size(), took);
        drawn += double(sum) / total;
        mostDraws = std::max(mostDraws, ranges.size());
        if (++views <= 3)
        {
            caughtCone += WronglySkipped(g, flipped, v, c);
            const Cam off = MakeCam("", c.eye, {2 * c.eye.x - cfg.Vec3(sec, "look").x, c.eye.y, 2 * c.eye.z - cfg.Vec3(sec, "look").z}, 50);
            caughtFrustum += WronglySkipped(g, runs, MakeRunView(off.vp, c.eye), c);
        }
    }
    Check(views >= 8, "at least 8 outdoor views were tested");
    Check(caughtCone > 0, "mutation: cones facing the other way are caught");
    Check(caughtFrustum > 0, "mutation: a frustum looking the other way is caught");
    Check(drawn / std::max<size_t>(views, 1) < 0.75, "on average a quarter of the scene or more is skipped");
    Check(mostDraws < 4000, "no view needs 4000 draws");
    std::printf("runstest: %zu views, mean drawn %.1f %%, most draws %zu, %d failures\n", views, 100.0 * drawn / std::max<size_t>(views, 1), mostDraws, g_fail);
    return g_fail ? 1 : 0;
}

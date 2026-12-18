// pprframetest.cpp - the CPU half of mirrored puddles (src/engine/ppr_frame.h), checked against an independent scalar
// reference. Engine track; run through tools/run_tests.py, no GPU needed.
//   1. --ppr      ParsePprArg: off, an id, an empty value.
//   2. lookup     FindPuddlePlane: the active id, a missing id, an empty id never matches.
//   3. skips      BuildPprFrame is all zero without a plane or a ready renderer, in the material-isolation debug views
//                 (DEBUG_DIRECT..DEBUG_ALBEDO), with the camera at or below the water, and with the disc behind the
//                 camera; ppr_confidence and no_bloom keep it on.
//   4. bounds     2,000 seeded cameras around entrance_2_approach (10.8, -0.010, -6.6, r 1.2): every point of the disc
//                 (rim every 2 degrees and 3 inner rings) that a scalar pinhole camera puts on screen lies inside
//                 resolveBounds; a disc wholly on screen gets a rectangle at most 3x the area of the reference's own
//                 bounding box (plus the margin); grid = PprGridDim, scale 2, enabled 1; planeDisc is the record.
#include "engine/ppr_frame.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace sw;
using namespace DirectX;

namespace {

int g_checks = 0, g_fail = 0;

void Check(bool ok, const char* what, const std::string& detail = "")
{
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("  FAIL %s%s%s\n", what, detail.empty() ? "" : ": ", detail.c_str());
}

// The engine's camera (frame_setup.cpp BuildFrameConstants): LH look-at, LH perspective, near 0.1, far 1500.
XMFLOAT4X4 ViewProj(XMFLOAT3 eye, XMFLOAT3 at, float fovDeg, uint32_t w, uint32_t h)
{
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, XMMatrixMultiply(XMMatrixLookAtLH(XMLoadFloat3(&eye), XMLoadFloat3(&at), XMVectorSet(0, 1, 0, 0)),
                                         XMMatrixPerspectiveFovLH(XMConvertToRadians(fovDeg),
                                                                  static_cast<float>(w) / static_cast<float>(h), 0.1f, 1500.0f)));
    return m;
}

// Independent reference: a pinhole camera from first principles (no DirectXMath). Returns false behind the eye.
struct Pinhole
{
    double ex, ey, ez;            // eye
    double fx, fy, fz;            // forward
    double rx, ry, rz;            // right
    double ux, uy, uz;            // up
    double f;                     // 1 / tan(fov / 2)
    double aspect;
    bool Project(double px, double py, double pz, uint32_t w, uint32_t h, double& sx, double& sy) const
    {
        const double dx = px - ex, dy = py - ey, dz = pz - ez;
        const double zc = dx * fx + dy * fy + dz * fz;
        if (!(zc > 0.1)) return false;
        const double xc = dx * rx + dy * ry + dz * rz, yc = dx * ux + dy * uy + dz * uz;
        sx = (xc * f / aspect / zc * 0.5 + 0.5) * w;
        sy = (0.5 - 0.5 * yc * f / zc) * h;
        return true;
    }
};

Pinhole MakePinhole(XMFLOAT3 eye, XMFLOAT3 at, float fovDeg, uint32_t w, uint32_t h)
{
    Pinhole p{};
    p.ex = eye.x; p.ey = eye.y; p.ez = eye.z;
    double fx = at.x - eye.x, fy = at.y - eye.y, fz = at.z - eye.z;
    const double fl = std::sqrt(fx * fx + fy * fy + fz * fz);
    fx /= fl; fy /= fl; fz /= fl;
    // LH: right = up x forward, normalised; up' = forward x right.
    double rx = fz, ry = 0.0, rz = -fx;
    const double rl = std::sqrt(rx * rx + rz * rz);
    rx /= rl; rz /= rl;
    p.fx = fx; p.fy = fy; p.fz = fz;
    p.rx = rx; p.ry = ry; p.rz = rz;
    p.ux = fy * rz - fz * ry; p.uy = fz * rx - fx * rz; p.uz = fx * ry - fy * rx;
    p.f = 1.0 / std::tan(fovDeg * 3.14159265358979 / 360.0);
    p.aspect = static_cast<double>(w) / h;
    return p;
}

uint32_t g_rng = 12345u;
float Rand01()
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return static_cast<float>(g_rng >> 8) / 16777216.0f;
}

bool Zero(const PprFrame& f)
{
    return f.pprGrid.x == 0 && f.pprGrid.y == 0 && f.pprGrid.z == 0 && f.pprGrid.w == 0 && f.resolveBounds.z == 0 &&
           f.planeDisc.w == 0.0f;
}

} // namespace

int main()
{
    // ---- 1. --ppr
    std::printf("[1] --ppr\n");
    {
        bool on = false;
        std::string plane = "old";
        Check(ParsePprArg("entrance_2_approach", on, plane) && on && plane == "entrance_2_approach", "--ppr <id> enables that plane");
        Check(ParsePprArg("off", on, plane) && !on && plane == "entrance_2_approach", "--ppr off disables, keeps the plane");
        on = true;
        Check(!ParsePprArg("", on, plane) && on, "--ppr with an empty value is refused and changes nothing");
    }

    // ---- 2. lookup
    std::printf("[2] PuddlePlane lookup\n");
    SceneGeometry scene;
    scene.puddles = {{"puddle_2", {44.0f, -0.04f, -9.7f}, 1.2f}, {"entrance_2_approach", {10.8f, -0.0100f, -6.6f}, 1.2f},
                     {"", {0, 0, 0}, 1.0f}};
    const SceneGeometry::PuddlePlane* hero = FindPuddlePlane(scene, "entrance_2_approach");
    Check(hero == &scene.puddles[1], "entrance_2_approach found");
    Check(FindPuddlePlane(scene, "nope") == nullptr, "a missing id gives null");
    Check(FindPuddlePlane(scene, "") == nullptr, "an empty id never matches (not even a nameless record)");

    // ---- 3. skips
    std::printf("[3] skip rules\n");
    const uint32_t W = 1600, H = 900;
    const XMFLOAT3 eye{14.2f, 1.7f, -13.2f}, at{9.6f, 0.4f, -4.3f};
    const XMFLOAT4X4 vp = ViewProj(eye, at, 60.0f, W, H);
    const float3 cam{eye.x, eye.y, eye.z};
    const PprFrame on = BuildPprFrame(hero, true, DEBUG_OFF, vp, cam, W, H);
    Check(on.pprGrid.w == 1u && on.pprGrid.x == PprGridDim(W, PPR_SCALE) && on.pprGrid.y == PprGridDim(H, PPR_SCALE) &&
              on.pprGrid.z == PPR_SCALE, "grid: PprGridDim, scale 2, enabled");
    Check(on.planeDisc.x == hero->center.x && on.planeDisc.y == hero->center.y && on.planeDisc.z == hero->center.z &&
              on.planeDisc.w == hero->radius, "planeDisc is the PuddlePlane record");
    Check(Zero(BuildPprFrame(nullptr, true, DEBUG_OFF, vp, cam, W, H)), "no plane: off");
    Check(Zero(BuildPprFrame(hero, false, DEBUG_OFF, vp, cam, W, H)), "renderer not ready: off");
    bool isoOff = true;
    for (uint32_t v = DEBUG_DIRECT; v <= DEBUG_ALBEDO; ++v) isoOff &= Zero(BuildPprFrame(hero, true, v, vp, cam, W, H));
    Check(isoOff, "material-isolation debug views: off");
    Check(BuildPprFrame(hero, true, DEBUG_PPR_CONFIDENCE, vp, cam, W, H).pprGrid.w == 1u &&
              BuildPprFrame(hero, true, DEBUG_NO_BLOOM, vp, cam, W, H).pprGrid.w == 1u, "ppr_confidence and no_bloom: on");
    {
        const XMFLOAT3 low{14.2f, hero->center.y, -13.2f};
        Check(Zero(BuildPprFrame(hero, true, DEBUG_OFF, ViewProj(low, at, 60.0f, W, H), {low.x, low.y, low.z}, W, H)),
              "camera at the water level: off");
        const XMFLOAT3 eye2{8.0f, 1.7f, 2.0f};
        Check(Zero(BuildPprFrame(hero, true, DEBUG_OFF, ViewProj(eye2, {8.0f, 1.5f, 10.0f}, 60.0f, W, H),
                                 {eye2.x, eye2.y, eye2.z}, W, H)), "disc behind the camera: off");
    }

    // ---- 4. bounds against the scalar reference
    std::printf("[4] receiver rectangle vs a scalar pinhole\n");
    size_t outside = 0, loose = 0, cams = 0, onScreen = 0, full = 0;
    std::string eOut, eLoose;
    for (int n = 0; n < 2000; ++n)
    {
        const uint32_t w = n % 3 == 0 ? 3840u : (n % 3 == 1 ? 1600u : 1279u), h = n % 3 == 0 ? 2160u : (n % 3 == 1 ? 900u : 721u);
        const float ang = 6.2831853f * Rand01(), dist = 0.5f + 25.0f * Rand01();
        const XMFLOAT3 e{hero->center.x + std::cos(ang) * dist, hero->center.y + 0.15f + 12.0f * Rand01() * Rand01(),
                         hero->center.z + std::sin(ang) * dist};
        const XMFLOAT3 t{hero->center.x + (Rand01() - 0.5f) * 8.0f, hero->center.y + (Rand01() - 0.3f) * 3.0f,
                         hero->center.z + (Rand01() - 0.5f) * 8.0f};
        const float fov = 40.0f + 40.0f * Rand01();
        const PprFrame f = BuildPprFrame(hero, true, DEBUG_OFF, ViewProj(e, t, fov, w, h), {e.x, e.y, e.z}, w, h);
        const Pinhole ph = MakePinhole(e, t, fov, w, h);
        ++cams;
        double bx0 = 1e30, by0 = 1e30, bx1 = -1e30, by1 = -1e30;
        bool allFront = true, anyOn = false;
        for (int ring = 0; ring < 4; ++ring)
            for (int k = 0; k < 180; ++k)
            {
                const double r = hero->radius * (ring == 0 ? 1.0 : 0.25 * ring), a = 6.283185307 * k / 180.0;
                double sx, sy;
                if (!ph.Project(hero->center.x + r * std::cos(a), hero->center.y, hero->center.z + r * std::sin(a), w, h, sx, sy))
                {
                    allFront = false;
                    continue;
                }
                bx0 = std::min(bx0, sx); bx1 = std::max(bx1, sx); by0 = std::min(by0, sy); by1 = std::max(by1, sy);
                if (sx < 0.0 || sy < 0.0 || sx >= w || sy >= h) continue;
                anyOn = true;
                // Inside the rectangle, with 0.01 px of slack for float vs double.
                const bool in = f.pprGrid.w == 1u && sx >= f.resolveBounds.x - 0.01 && sy >= f.resolveBounds.y - 0.01 &&
                                sx <= f.resolveBounds.z + 0.01 && sy <= f.resolveBounds.w + 0.01;
                if (!in && !outside++)
                    eOut = "camera " + std::to_string(n) + " point (" + std::to_string(sx) + ", " + std::to_string(sy) + ")";
            }
        onScreen += anyOn;
        if (f.pprGrid.w == 1u && f.resolveBounds.x == 0 && f.resolveBounds.y == 0 && f.resolveBounds.z == w && f.resolveBounds.w == h)
            ++full;
        if (allFront && anyOn && bx0 >= 0 && by0 >= 0 && bx1 < w && by1 < h)
        {   // wholly on screen: the rectangle must be tight (3x the reference box, plus 2 px of margin on each side)
            const double ref = (bx1 - bx0 + 4.0) * (by1 - by0 + 4.0);
            const double got = static_cast<double>(f.resolveBounds.z - f.resolveBounds.x) * (f.resolveBounds.w - f.resolveBounds.y);
            if (!(got <= 3.0 * ref) && !loose++) eLoose = "camera " + std::to_string(n) + " " + std::to_string(got) + " px2 vs " + std::to_string(ref);
        }
    }
    std::printf("    %zu cameras, %zu see the disc, %zu full-frame rectangles\n", cams, onScreen, full);
    Check(outside == 0, "every visible disc point lies inside resolveBounds", eOut);
    Check(loose == 0, "a disc wholly on screen gets a tight rectangle", eLoose);
    Check(onScreen > 500, "the sweep sees the disc often enough to mean something");

    std::printf("\npprframetest: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}

// ppr_frame.h - mirrored puddles, the CPU half of a frame (docs/design/puddles-ppr.md): the --ppr argument, the active
// PuddlePlane and FrameConstants.ppr (disc, conservative receiver rectangle, map grid). Header-only and pure, so the
// engine (frame_setup.cpp, main.cpp) and tools/pprframetest.cpp compile the same code. Engine track.
#pragma once
#include "interfaces.h"
#include "shared/ppr_shared.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace sw {

// --ppr VALUE: "off" disables mirrored puddles; any other non-empty value enables them on the PuddlePlane with that
// id. False (nothing changed) for an empty value.
inline bool ParsePprArg(const std::string& value, bool& enabled, std::string& plane)
{
    if (value.empty()) return false;
    if (value == "off")
    {
        enabled = false;
        return true;
    }
    enabled = true;
    plane = value;
    return true;
}

// The SceneGeometry::PuddlePlane named id, or null.
inline const SceneGeometry::PuddlePlane* FindPuddlePlane(const SceneGeometry& scene, const std::string& id)
{
    for (const SceneGeometry::PuddlePlane& p : scene.puddles)
        if (!id.empty() && p.id == id) return &p;
    return nullptr;
}

// FrameConstants.ppr for one frame: the disc, its conservative receiver rectangle on screen and the map grid. All zero
// (the passes are skipped and the water keeps its ripple) without a plane, while the renderer is not ready, in the
// material-isolation debug views, with the camera at or below the water, or when the disc is not on screen.
inline PprFrame BuildPprFrame(const SceneGeometry::PuddlePlane* plane, bool rendererReady, uint32_t debugView,
                              const DirectX::XMFLOAT4X4& viewProj, const float3& cameraPos, uint32_t width, uint32_t height)
{
    PprFrame f = {};
    if (!plane || !rendererReady || !(plane->radius > 0.0f) || width == 0 || height == 0) return f;
    // The material-isolation views show surface terms without the reflection (design, pass 5).
    if (debugView >= DEBUG_DIRECT && debugView <= DEBUG_ALBEDO) return f;
    // At or below the water the mirror shows nothing (PprSegmentHitsDisc needs the camera above the plane).
    if (!(cameraPos.y > plane->center.y + 0.01f)) return f;

    // Conservative receiver rectangle: the square around the disc, projected (it contains the disc, and the projection
    // of a convex shape in front of the camera lies inside its corners' hull). All corners behind the camera: off
    // screen. Some behind: the projection is unbounded, so the rectangle is the whole frame (the resolve still tests
    // every pixel against the tag and the disc).
    using namespace DirectX;
    const XMMATRIX vp = XMLoadFloat4x4(&viewProj);
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    int behind = 0;
    for (int k = 0; k < 4; ++k)
    {
        const float cx = plane->center.x + ((k & 1) ? plane->radius : -plane->radius);
        const float cz = plane->center.z + ((k & 2) ? plane->radius : -plane->radius);
        XMFLOAT4 c;
        XMStoreFloat4(&c, XMVector4Transform(XMVectorSet(cx, plane->center.y, cz, 1.0f), vp));
        if (!(c.w > 1e-3f)) { ++behind; continue; }
        const float px = (c.x / c.w * 0.5f + 0.5f) * static_cast<float>(width);
        const float py = (0.5f - 0.5f * c.y / c.w) * static_cast<float>(height);
        x0 = std::min(x0, px); x1 = std::max(x1, px);
        y0 = std::min(y0, py); y1 = std::max(y1, py);
    }
    const float W = static_cast<float>(width), H = static_cast<float>(height);
    if (behind == 4) return f;
    if (behind > 0) { x0 = 0; y0 = 0; x1 = W; y1 = H; }
    // One pixel of margin, then clamp; an empty rectangle means the disc is off screen.
    x0 = std::clamp(std::floor(x0) - 1.0f, 0.0f, W); y0 = std::clamp(std::floor(y0) - 1.0f, 0.0f, H);
    x1 = std::clamp(std::ceil(x1) + 1.0f, 0.0f, W);  y1 = std::clamp(std::ceil(y1) + 1.0f, 0.0f, H);
    if (!(x1 > x0) || !(y1 > y0)) return f;

    f.planeDisc = {plane->center.x, plane->center.y, plane->center.z, plane->radius};
    f.resolveBounds = {static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(x1), static_cast<uint32_t>(y1)};
    f.pprGrid = {PprGridDim(width, PPR_SCALE), PprGridDim(height, PPR_SCALE), PPR_SCALE, 1u};
    return f;
}

} // namespace sw

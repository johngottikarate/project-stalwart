// mesh_builder.h - emits flat-shaded, subdivided geometry into a sw::Mesh.
// Geometry is generated in a local frame (e.g. a block's frame) and moved to the world by `xf`.
// Winding: every triangle satisfies dot(cross(b - a, c - a), normal) > 0 (outward), checked per triangle.
#pragma once
#include "geometry/geo_util.h"
#include "interfaces.h"
#include <vector>

namespace sw::geo {

// local -> world: rotation about +Y by an angle, then translation.
struct Xform
{
    float c = 1, s = 0;
    V3 t;
    static Xform RotY(float degrees, V3 translation)
    {
        Xform x;
        float a = degrees * (kPi / 180.0f);
        x.c = std::cos(a);
        x.s = std::sin(a);
        if (std::fabs(x.c) < 1e-6f) x.c = 0;
        if (std::fabs(x.s) < 1e-6f) x.s = 0;
        x.t = translation;
        return x;
    }
    V3 Dir(V3 d) const { return {c * d.x + s * d.z, d.y, -s * d.x + c * d.z}; }
    V3 Point(V3 p) const { return Dir(p) + t; }
    V3 InvDir(V3 d) const { return {c * d.x - s * d.z, d.y, s * d.x + c * d.z}; }
    V3 InvPoint(V3 p) const { return InvDir(p - t); }
};

// Panel-space mapping for facade attributes. All vectors are in the builder's local frame.
struct PanelMap
{
    V3 origin;              // panel bottom-left on the facade plane
    V3 right, up, normal;   // normal points outward
    float w = 0, h = 0;     // panel size (m)
    float wx0 = 0, wy0 = 0, wx1 = 0, wy1 = 0; // window opening in panel metres (zeros if none)
};

struct Hole { V3 a, b; };        // opposite corners (local frame), lying in the face plane
struct UVRect { float u0, v0, u1, v1; };

enum FaceBit : uint32_t { F_NX = 1, F_PX = 2, F_NY = 4, F_PY = 8, F_NZ = 16, F_PZ = 32 };
uint32_t FaceBitOf(V3 axisNormal); // for an axis-aligned unit normal

class MeshBuilder
{
public:
    explicit MeshBuilder(Mesh& m) : mesh_(m) {}

    // ---- emission state ----
    Xform xf;
    uint32_t material = MAT_CONCRETE;
    uint32_t flags = 0;
    float seed = 0;
    const PanelMap* panel = nullptr; // fills panelPos/panelSize/windowRect/extra.y when set
    bool facade = false;             // adds VF_FACADE (only together with panel)
    V3 uvOrigin;                     // uv = (dot(p - uvOrigin, T), dot(p - uvOrigin, B)) + uvOffset
    float uOff = 0, vOff = 0;
    float maxCell = 0.75f;           // largest edge of a subdivided cell (m)
    bool countBounds = true;

    // Axis-aligned rectangle (local frame) between corners a and b, normal n = +-X/Y/Z, with optional holes.
    void Rect(V3 a, V3 b, V3 n, const std::vector<Hole>& holes = {});
    // Axis-aligned box between corners; skip = FaceBit mask of faces not to emit.
    void Box(V3 a, V3 b, uint32_t skip = 0);
    // Oriented box: centre, orthonormal axes, half extents. Not subdivided.
    void OBox(V3 c, V3 ax, V3 ay, V3 az, V3 half, uint32_t skipMask = 0);
    // Generic planar grid: P(u,v) = origin + T*u + B*v; holes are UV rects (exactly on grid lines).
    void Face(V3 origin, V3 T, V3 B, V3 n, float u0, float u1, float v0, float v1,
              const std::vector<UVRect>& holes, float cell);
    // Planar quad p0..p3 (any order around), single cell; normal from the points, flipped toward hint.
    void Quad(V3 p0, V3 p1, V3 p2, V3 p3, V3 normalHint);
    // Tapered tube along a polyline, flat shaded, `sides` facets. Joint rings are perpendicular to
    // the averaged direction, so the surface is closed. vStart continues the bark uv along a branch.
    void Tube(const std::vector<V3>& pts, const std::vector<float>& radii, int sides,
              bool capStart, bool capEnd, float vStart = 0.0f);
    // Straight tube from a to b, split into pieces no longer than maxCell.
    void Pole(V3 a, V3 b, float ra, float rb, int sides, bool capStart, bool capEnd);

    // Low-level emission (local frame) for custom surfaces such as the ground grid.
    uint32_t Emit(V3 p, V3 n, V3 T, V3 B);
    uint32_t EmitUV(V3 p, V3 n, V3 T, V3 B, float u, float v);
    // Pushes a triangle, swapping b/c if needed so its winding matches n (local frame positions).
    void Tri(uint32_t ia, uint32_t ib, uint32_t ic, V3 pa, V3 pb, V3 pc, V3 n);

    V3 boundsMin{1e30f, 1e30f, 1e30f}, boundsMax{-1e30f, -1e30f, -1e30f};
    Mesh& mesh() { return mesh_; }

private:
    Mesh& mesh_;
};

// Tangent frame convention for axis-aligned faces:
//   horizontal faces: T = +X, B = +Z; vertical faces: T = cross(+Y, -n) (right as seen from outside), B = +Y.
void AxesFor(V3 n, V3& T, V3& B);

} // namespace sw::geo

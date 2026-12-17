// interior_kit.h - emission helpers for the modelled interiors (interior track, private header).
//
// Kit wraps the scene's MeshBuilder: every primitive is emitted in the block's local frame with
// VF_INDOOR | VF_NO_SNOW, the current Look (material, per-object albedo through VF_ALBEDO_OVERRIDE,
// pattern id in Vertex.seed) and uv in metres along the surface. Objects are bracketed by
// Begin()/End(), which records the tight local AABB of what was emitted as a SceneGeometry::LayoutBox.
#pragma once
#include "geometry/interior_plan.h"
#include "geometry/mesh_builder.h"
#include <string>
#include <vector>

namespace sw::geo::interior {

// Linear albedo, roughness (0 = the material's own), pattern id (see Pattern in interior_plan.h).
struct Look
{
    uint32_t material = MAT_PLASTER;
    V3 albedo{0.6f, 0.6f, 0.6f};
    float rough = 0.0f;
    int pattern = 0;
};

// One point of a lathe profile: radius from the axis and height along it.
struct RY { float r, y; };

class Kit
{
public:
    Kit(MeshBuilder& b, SceneGeometry& scene, const FlatPlan& plan);
    ~Kit();
    Kit(const Kit&) = delete;
    Kit& operator=(const Kit&) = delete;

    MeshBuilder& builder() { return b_; }
    const FlatPlan& plan() const { return plan_; }

    // ---- state
    void Use(const Look& l);
    void Cell(float maxCell) { b_.maxCell = maxCell; }
    float CellSize() const { return b_.maxCell; }
    void UvAt(V3 origin) { b_.uvOrigin = origin; }

    // ---- primitives (block-local coordinates)
    void Box(V3 a, V3 b, uint32_t skip = 0);
    void Rect(V3 a, V3 b, V3 n, const std::vector<Hole>& holes = {});
    void OBox(V3 c, V3 ax, V3 ay, V3 az, V3 half, uint32_t skip = 0);
    // Box rotated about +Y by `yawDeg` around its own centre (furniture pulled out at an angle).
    void YawBox(V3 centre, V3 half, float yawDeg, uint32_t skip = 0);
    void Quad(V3 p0, V3 p1, V3 p2, V3 p3, V3 normalHint);
    // Surface of revolution about `axis` through `base` (profile bottom-to-top on the outside, then any
    // inner wall top-to-bottom, so normals face out of the solid). `ref` is the 0-angle direction.
    void Lathe(V3 base, V3 axis, V3 ref, const std::vector<RY>& profile, int sides);
    void Lathe(V3 base, const std::vector<RY>& profile, int sides) { Lathe(base, {0, 1, 0}, {1, 0, 0}, profile, sides); }
    // Closed tube along a polyline (pipes, cords, hoses, handles).
    void Tube(const std::vector<V3>& pts, float radius, int sides, bool caps = true);
    // Smooth parametric sheet, both sides (curtains, leaves): P(u, v) over a nu x nv grid, offset
    // +-halfThick along the surface normal. `sideNormalHint` orients the "front" side.
    template<class F>
    void Sheet(int nu, int nv, float halfThick, F&& P, V3 sideNormalHint, bool oneSided = false);

    // ---- objects and layout
    void Begin(const std::string& name, const std::string& kind);
    void End();
    // A box that must stay empty (walking route, door / drawer swing, chair pull-out).
    void Clearance(const std::string& name, V3 mn, V3 mx);
    void LayoutRaw(const std::string& name, const std::string& kind, V3 mn, V3 mx);

    // Vertex range helpers for per-room data.
    size_t VertexCount() const { return b_.mesh().vertices.size(); }

private:
    void Paint(size_t from);
    uint32_t E(V3 p, V3 n, V3 T, V3 B, float u, float v) { return b_.EmitUV(p, n, T, B, u, v); }

    MeshBuilder& b_;
    SceneGeometry& scene_;
    const FlatPlan& plan_;
    Look look_;
    // saved builder state
    Xform savedXf_;
    float savedCell_;
    // current object
    std::string objName_, objKind_;
    size_t objStart_ = 0;
    bool inObject_ = false;
};

// ---- template implementation ----------------------------------------------------------------------
template<class F>
void Kit::Sheet(int nu, int nv, float halfThick, F&& P, V3 hint, bool oneSided)
{
    const size_t start = VertexCount();
    const int sides = oneSided ? 1 : 2;
    std::vector<V3> pos(static_cast<size_t>((nu + 1) * (nv + 1))), nrm(pos.size());
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i)
            pos[static_cast<size_t>(j * (nu + 1) + i)] = P(static_cast<float>(i) / static_cast<float>(nu),
                                                           static_cast<float>(j) / static_cast<float>(nv));
    auto at = [&](int i, int j) { return pos[static_cast<size_t>(std::clamp(j, 0, nv) * (nu + 1) + std::clamp(i, 0, nu))]; };
    for (int j = 0; j <= nv; ++j)
        for (int i = 0; i <= nu; ++i)
        {
            V3 du = at(i + 1, j) - at(i - 1, j), dv = at(i, j + 1) - at(i, j - 1);
            V3 n = Normalize(Cross(du, dv));
            if (Dot(n, hint) < 0) n = -n;
            nrm[static_cast<size_t>(j * (nu + 1) + i)] = n;
        }
    // arc-length uv along the first row / column
    std::vector<float> us(static_cast<size_t>(nu + 1), 0.0f), vs(static_cast<size_t>(nv + 1), 0.0f);
    for (int i = 1; i <= nu; ++i) us[static_cast<size_t>(i)] = us[static_cast<size_t>(i - 1)] + Length(at(i, 0) - at(i - 1, 0));
    for (int j = 1; j <= nv; ++j) vs[static_cast<size_t>(j)] = vs[static_cast<size_t>(j - 1)] + Length(at(0, j) - at(0, j - 1));
    for (int s = 0; s < sides; ++s)
    {
        const float sg = s == 0 ? 1.0f : -1.0f;
        std::vector<uint32_t> id(pos.size());
        for (size_t k = 0; k < pos.size(); ++k)
        {
            V3 n = nrm[k] * sg;
            V3 p = pos[k] + nrm[k] * (halfThick * sg);
            int i = static_cast<int>(k % static_cast<size_t>(nu + 1)), j = static_cast<int>(k / static_cast<size_t>(nu + 1));
            V3 T = at(i + 1, j) - at(i - 1, j);
            T = Normalize(T - n * Dot(T, n));
            V3 B = Cross(n, T);
            id[k] = E(p, n, T, B, us[static_cast<size_t>(i)], vs[static_cast<size_t>(j)]);
        }
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i)
            {
                size_t a = static_cast<size_t>(j * (nu + 1) + i), bq = a + 1, c = a + static_cast<size_t>(nu + 1) + 1,
                       d = a + static_cast<size_t>(nu + 1);
                V3 pa = pos[a] + nrm[a] * (halfThick * sg), pb = pos[bq] + nrm[bq] * (halfThick * sg);
                V3 pc = pos[c] + nrm[c] * (halfThick * sg), pd = pos[d] + nrm[d] * (halfThick * sg);
                V3 fn = (nrm[a] + nrm[bq] + nrm[c]) * sg;
                V3 fn2 = (nrm[a] + nrm[c] + nrm[d]) * sg;
                // In a tight fold the smooth vertex normals can disagree with the facet's own orientation; such a
                // facet gets its own vertices with the flat normal, so no triangle is wound against a vertex normal.
                auto tri = [&](size_t i0, size_t i1, size_t i2, V3 p0, V3 p1, V3 p2, V3 hintN) {
                    V3 cr = Cross(p1 - p0, p2 - p0);
                    if (Dot(cr, hintN) < 0) cr = -cr;
                    const float len = Length(cr);
                    const float kMinCos = 0.05f;
                    const bool ok = len < 1e-12f || (Dot(cr, nrm[i0] * sg) > kMinCos * len && Dot(cr, nrm[i1] * sg) > kMinCos * len &&
                                                     Dot(cr, nrm[i2] * sg) > kMinCos * len);
                    if (ok)
                    {
                        b_.Tri(id[i0], id[i1], id[i2], p0, p1, p2, hintN);
                        return;
                    }
                    const V3 n = cr * (1.0f / len);
                    V3 T = p1 - p0;
                    T = Normalize(T - n * Dot(T, n));
                    const V3 B = Cross(n, T);
                    const size_t ks[3] = {i0, i1, i2};
                    const V3 ps[3] = {p0, p1, p2};
                    uint32_t nid[3];
                    for (int q = 0; q < 3; ++q)
                    {
                        const size_t kq = ks[q];
                        const int iq = static_cast<int>(kq % static_cast<size_t>(nu + 1)), jq = static_cast<int>(kq / static_cast<size_t>(nu + 1));
                        nid[q] = E(ps[q], n, T, B, us[static_cast<size_t>(iq)], vs[static_cast<size_t>(jq)]);
                    }
                    b_.Tri(nid[0], nid[1], nid[2], p0, p1, p2, n);
                };
                tri(a, bq, c, pa, pb, pc, fn);
                tri(a, c, d, pa, pc, pd, fn2);
            }
    }
    Paint(start);
}

} // namespace sw::geo::interior

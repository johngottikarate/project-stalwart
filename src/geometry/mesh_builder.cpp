#include "geometry/mesh_builder.h"
#include <cstring>

namespace sw::geo {

uint32_t FaceBitOf(V3 n)
{
    if (std::fabs(n.x) > 0.5f) return n.x < 0 ? F_NX : F_PX;
    if (std::fabs(n.y) > 0.5f) return n.y < 0 ? F_NY : F_PY;
    return n.z < 0 ? F_NZ : F_PZ;
}

void AxesFor(V3 n, V3& T, V3& B)
{
    if (std::fabs(n.y) > 0.5f)
    {
        T = {1, 0, 0};
        B = {0, 0, 1};
    }
    else
    {
        T = Normalize(Cross({0, 1, 0}, -n));
        B = {0, 1, 0};
    }
}

static float3 F3(V3 v) { return {v.x, v.y, v.z}; }

uint32_t MeshBuilder::Emit(V3 p, V3 n, V3 T, V3 B)
{
    V3 d = p - uvOrigin;
    return EmitUV(p, n, T, B, Dot(d, T) + uOff, Dot(d, B) + vOff);
}

uint32_t MeshBuilder::EmitUV(V3 p, V3 n, V3 T, V3 B, float u, float v)
{
    Vertex vx;
    std::memset(&vx, 0, sizeof(vx));
    V3 wp = xf.Point(p);
    vx.pos = F3(wp);
    vx.ao = 1.0f;
    vx.normal = F3(Normalize(xf.Dir(n)));
    vx.material = material;
    vx.tangent = F3(Normalize(xf.Dir(T)));
    vx.seed = seed;
    vx.bitangent = F3(Normalize(xf.Dir(B)));
    vx.flags = flags | ((facade && panel) ? VF_FACADE : 0u);
    vx.uv = {u, v};
    vx.extra.x = wp.y;
    if (panel)
    {
        V3 rel = p - panel->origin;
        vx.panelPos = {Dot(rel, panel->right), Dot(rel, panel->up)};
        vx.panelSize = {panel->w, panel->h};
        vx.windowRect = {panel->wx0, panel->wy0, panel->wx1, panel->wy1};
        vx.extra.y = std::max(0.0f, -Dot(rel, panel->normal));
    }
    if (countBounds)
    {
        boundsMin = Min(boundsMin, wp);
        boundsMax = Max(boundsMax, wp);
    }
    mesh_.vertices.push_back(vx);
    return static_cast<uint32_t>(mesh_.vertices.size() - 1);
}

void MeshBuilder::Tri(uint32_t ia, uint32_t ib, uint32_t ic, V3 pa, V3 pb, V3 pc, V3 n)
{
    if (Dot(Cross(pb - pa, pc - pa), n) < 0) std::swap(ib, ic);
    mesh_.indices.push_back(ia);
    mesh_.indices.push_back(ib);
    mesh_.indices.push_back(ic);
}

// Grid lines from a to b that include every required line and have gaps <= cell.
static void MakeLines(float a, float b, std::vector<float> req, float cell, std::vector<float>& out)
{
    out.clear();
    if (b < a) std::swap(a, b);
    for (float& r : req) r = Clamp(r, a, b);
    req.push_back(a);
    req.push_back(b);
    std::sort(req.begin(), req.end());
    std::vector<float> u;
    for (float r : req)
        if (u.empty() || r - u.back() > 1e-4f) u.push_back(r);
    if (u.size() < 2) return;
    for (size_t i = 0; i + 1 < u.size(); ++i)
    {
        float g = u[i + 1] - u[i];
        int n = std::max(1, static_cast<int>(std::ceil(g / cell - 1e-3f)));
        for (int k = 0; k < n; ++k) out.push_back(u[i] + g * static_cast<float>(k) / static_cast<float>(n));
    }
    out.push_back(u.back());
}

void MeshBuilder::Face(V3 origin, V3 T, V3 B, V3 n, float u0, float u1, float v0, float v1,
                       const std::vector<UVRect>& holes, float cell)
{
    if (u1 < u0) std::swap(u0, u1);
    if (v1 < v0) std::swap(v0, v1);
    if (u1 - u0 < 1e-5f || v1 - v0 < 1e-5f) return;
    std::vector<float> ru, rv, lu, lv;
    for (const UVRect& h : holes)
    {
        ru.push_back(h.u0); ru.push_back(h.u1);
        rv.push_back(h.v0); rv.push_back(h.v1);
    }
    MakeLines(u0, u1, ru, cell, lu);
    MakeLines(v0, v1, rv, cell, lv);
    const size_t nu = lu.size(), nv = lv.size();
    if (nu < 2 || nv < 2) return;
    std::vector<uint32_t> idx(nu * nv, UINT32_MAX);
    auto P = [&](size_t i, size_t j) { return origin + T * lu[i] + B * lv[j]; };
    auto V = [&](size_t i, size_t j) {
        uint32_t& r = idx[j * nu + i];
        if (r == UINT32_MAX) r = Emit(P(i, j), n, T, B);
        return r;
    };
    for (size_t j = 0; j + 1 < nv; ++j)
        for (size_t i = 0; i + 1 < nu; ++i)
        {
            float cu = 0.5f * (lu[i] + lu[i + 1]), cv = 0.5f * (lv[j] + lv[j + 1]);
            bool inHole = false;
            for (const UVRect& h : holes)
                if (cu > std::min(h.u0, h.u1) && cu < std::max(h.u0, h.u1) && cv > std::min(h.v0, h.v1) && cv < std::max(h.v0, h.v1))
                {
                    inHole = true;
                    break;
                }
            if (inHole) continue;
            uint32_t a = V(i, j), b = V(i + 1, j), c = V(i + 1, j + 1), d = V(i, j + 1);
            V3 pa = P(i, j), pb = P(i + 1, j), pc = P(i + 1, j + 1), pd = P(i, j + 1);
            Tri(a, b, c, pa, pb, pc, n);
            Tri(a, c, d, pa, pc, pd, n);
        }
}

void MeshBuilder::Rect(V3 a, V3 b, V3 n, const std::vector<Hole>& holes)
{
    V3 T, B;
    AxesFor(n, T, B);
    float dn = Dot(a, n);
    V3 origin = n * dn;
    float ua = Dot(a, T), ub = Dot(b, T), va = Dot(a, B), vb = Dot(b, B);
    std::vector<UVRect> hs;
    hs.reserve(holes.size());
    for (const Hole& h : holes)
    {
        float hu0 = Dot(h.a, T), hu1 = Dot(h.b, T), hv0 = Dot(h.a, B), hv1 = Dot(h.b, B);
        hs.push_back({std::min(hu0, hu1), std::min(hv0, hv1), std::max(hu0, hu1), std::max(hv0, hv1)});
    }
    Face(origin, T, B, n, std::min(ua, ub), std::max(ua, ub), std::min(va, vb), std::max(va, vb), hs, maxCell);
}

void MeshBuilder::Box(V3 a, V3 b, uint32_t skip)
{
    V3 mn = Min(a, b), mx = Max(a, b);
    if (!(skip & F_NX)) Rect({mn.x, mn.y, mn.z}, {mn.x, mx.y, mx.z}, {-1, 0, 0});
    if (!(skip & F_PX)) Rect({mx.x, mn.y, mn.z}, {mx.x, mx.y, mx.z}, {1, 0, 0});
    if (!(skip & F_NY)) Rect({mn.x, mn.y, mn.z}, {mx.x, mn.y, mx.z}, {0, -1, 0});
    if (!(skip & F_PY)) Rect({mn.x, mx.y, mn.z}, {mx.x, mx.y, mx.z}, {0, 1, 0});
    if (!(skip & F_NZ)) Rect({mn.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {0, 0, -1});
    if (!(skip & F_PZ)) Rect({mn.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {0, 0, 1});
}

void MeshBuilder::Quad(V3 p0, V3 p1, V3 p2, V3 p3, V3 normalHint)
{
    V3 n = Normalize(Cross(p2 - p0, p3 - p1));
    if (Dot(n, normalHint) < 0) n = -n;
    V3 T = p1 - p0;
    T = Normalize(T - n * Dot(T, n));
    V3 B = Cross(n, T);
    // Keep B pointing "up-ish" so textures are not upside down on walls.
    if (std::fabs(n.y) < 0.7f && B.y < 0) { B = -B; T = -T; }
    uint32_t a = Emit(p0, n, T, B), b = Emit(p1, n, T, B), c = Emit(p2, n, T, B), d = Emit(p3, n, T, B);
    Tri(a, b, c, p0, p1, p2, n);
    Tri(a, c, d, p0, p2, p3, n);
}

void MeshBuilder::OBox(V3 c, V3 ax, V3 ay, V3 az, V3 half, uint32_t skipMask)
{
    V3 axes[3] = {ax, ay, az};
    float h[3] = {half.x, half.y, half.z};
    for (int i = 0; i < 3; ++i)
        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            uint32_t bit = 1u << (i * 2 + (sgn > 0 ? 1 : 0));
            if (skipMask & bit) continue;
            V3 n = axes[i] * static_cast<float>(sgn);
            V3 fc = c + n * h[i];
            V3 a1 = axes[(i + 1) % 3] * h[(i + 1) % 3];
            V3 a2 = axes[(i + 2) % 3] * h[(i + 2) % 3];
            Quad(fc - a1 - a2, fc + a1 - a2, fc + a1 + a2, fc - a1 + a2, n);
        }
}

void MeshBuilder::Tube(const std::vector<V3>& pts, const std::vector<float>& radii, int sides,
                       bool capStart, bool capEnd, float vStart)
{
    const size_t n = pts.size();
    if (n < 2 || sides < 3) return;
    // Directions at joints (averaged) and a parallel-transported reference vector.
    std::vector<V3> dirs(n), refs(n);
    for (size_t i = 0; i < n; ++i)
    {
        V3 d0 = i > 0 ? Normalize(pts[i] - pts[i - 1]) : Normalize(pts[1] - pts[0]);
        V3 d1 = i + 1 < n ? Normalize(pts[i + 1] - pts[i]) : d0;
        dirs[i] = Normalize(d0 + d1);
    }
    refs[0] = AnyPerp(dirs[0]);
    for (size_t i = 1; i < n; ++i)
    {
        V3 r = refs[i - 1] - dirs[i] * Dot(refs[i - 1], dirs[i]);
        refs[i] = Length(r) > 1e-4f ? Normalize(r) : AnyPerp(dirs[i]);
    }
    std::vector<V3> ring(n * static_cast<size_t>(sides + 1));
    for (size_t i = 0; i < n; ++i)
    {
        V3 b2 = Cross(dirs[i], refs[i]);
        for (int k = 0; k <= sides; ++k)
        {
            float a = 2.0f * kPi * static_cast<float>(k % sides) / static_cast<float>(sides);
            ring[i * (sides + 1) + k] = pts[i] + (refs[i] * std::cos(a) + b2 * std::sin(a)) * radii[i];
        }
    }
    float vAcc = vStart;
    for (size_t i = 0; i + 1 < n; ++i)
    {
        float segLen = Length(pts[i + 1] - pts[i]);
        V3 axisMid = (pts[i] + pts[i + 1]) * 0.5f;
        V3 axis = Normalize(pts[i + 1] - pts[i]);
        for (int k = 0; k < sides; ++k)
        {
            V3 q0 = ring[i * (sides + 1) + k], q1 = ring[i * (sides + 1) + k + 1];
            V3 q2 = ring[(i + 1) * (sides + 1) + k + 1], q3 = ring[(i + 1) * (sides + 1) + k];
            V3 nn = Normalize(Cross(q2 - q0, q3 - q1));
            V3 mid = (q0 + q1 + q2 + q3) * 0.25f;
            if (Dot(nn, mid - axisMid) < 0) nn = -nn;
            V3 T = q1 - q0;
            T = Normalize(T - nn * Dot(T, nn));
            V3 B = Cross(nn, T);
            if (Dot(B, axis) < 0) B = -B;
            float arc0 = 2.0f * kPi * radii[i] * static_cast<float>(k) / static_cast<float>(sides);
            float arc1 = 2.0f * kPi * radii[i] * static_cast<float>(k + 1) / static_cast<float>(sides);
            uint32_t a = EmitUV(q0, nn, T, B, arc0 + uOff, vAcc + vOff);
            uint32_t b = EmitUV(q1, nn, T, B, arc1 + uOff, vAcc + vOff);
            uint32_t c = EmitUV(q2, nn, T, B, arc1 + uOff, vAcc + segLen + vOff);
            uint32_t d = EmitUV(q3, nn, T, B, arc0 + uOff, vAcc + segLen + vOff);
            Tri(a, b, c, q0, q1, q2, nn);
            Tri(a, c, d, q0, q2, q3, nn);
        }
        vAcc += segLen;
    }
    auto cap = [&](size_t i, V3 nrm) {
        V3 T = refs[i];
        V3 B = Cross(nrm, T);
        uint32_t ci = EmitUV(pts[i], nrm, T, B, uOff, vOff);
        std::vector<uint32_t> rid(static_cast<size_t>(sides));
        for (int k = 0; k < sides; ++k)
        {
            V3 q = ring[i * (sides + 1) + k];
            rid[static_cast<size_t>(k)] = EmitUV(q, nrm, T, B, Dot(q - pts[i], T) + uOff, Dot(q - pts[i], B) + vOff);
        }
        for (int k = 0; k < sides; ++k)
        {
            int k1 = (k + 1) % sides;
            Tri(ci, rid[static_cast<size_t>(k)], rid[static_cast<size_t>(k1)], pts[i], ring[i * (sides + 1) + k],
                ring[i * (sides + 1) + k1], nrm);
        }
    };
    if (capStart) cap(0, -dirs[0]);
    if (capEnd) cap(n - 1, dirs[n - 1]);
}

void MeshBuilder::Pole(V3 a, V3 b, float ra, float rb, int sides, bool capStart, bool capEnd)
{
    float len = Length(b - a);
    int segs = std::max(1, static_cast<int>(std::ceil(len / maxCell)));
    std::vector<V3> pts;
    std::vector<float> rs;
    for (int i = 0; i <= segs; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        pts.push_back(Lerp(a, b, t));
        rs.push_back(LerpF(ra, rb, t));
    }
    Tube(pts, rs, sides, capStart, capEnd);
}

} // namespace sw::geo

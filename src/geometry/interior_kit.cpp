// interior_kit.cpp - emission helpers for the modelled interiors (see interior_kit.h).
#include "geometry/interior_kit.h"
#include <algorithm>
#include <cmath>

namespace sw::geo::interior {

namespace {
constexpr uint32_t kIndoorFlags = VF_INDOOR | VF_NO_SNOW;
constexpr float kMinLatheRadius = 1e-4f; // below this a profile point sits on the axis (fan, not quad)
float3 F3(V3 v) { return {v.x, v.y, v.z}; }
} // namespace

Kit::Kit(MeshBuilder& b, SceneGeometry& scene, const FlatPlan& plan) : b_(b), scene_(scene), plan_(plan)
{
    savedXf_ = b_.xf;
    savedCell_ = b_.maxCell;
    b_.xf = plan.xf;
    b_.panel = nullptr;
    b_.facade = false;
    b_.flags = kIndoorFlags;
    b_.uvOrigin = {};
    b_.uOff = b_.vOff = 0;
}

Kit::~Kit()
{
    // Leave the builder as BuildScene expects it (scene_build.cpp resets xf/panel/facade/flags too).
    b_.xf = savedXf_;
    b_.maxCell = savedCell_;
    b_.flags = 0;
    b_.seed = 0;
    b_.material = MAT_CONCRETE;
    b_.uvOrigin = {};
    b_.uOff = b_.vOff = 0;
}

void Kit::Use(const Look& l)
{
    look_ = l;
    b_.material = l.material;
    b_.seed = PatternSeed(l.pattern);
    b_.flags = kIndoorFlags;
}

void Kit::Paint(size_t from)
{
    std::vector<Vertex>& vs = b_.mesh().vertices;
    for (size_t i = from; i < vs.size(); ++i)
    {
        Vertex& v = vs[i];
        v.flags |= kIndoorFlags | VF_ALBEDO_OVERRIDE;
        v.windowRect = {look_.albedo.x, look_.albedo.y, look_.albedo.z, look_.rough};
        v.extra.y = 0.0f;
    }
}

void Kit::Box(V3 a, V3 b, uint32_t skip)
{
    size_t s = VertexCount();
    b_.Box(a, b, skip);
    Paint(s);
}

void Kit::Rect(V3 a, V3 b, V3 n, const std::vector<Hole>& holes)
{
    size_t s = VertexCount();
    b_.Rect(a, b, n, holes);
    Paint(s);
}

void Kit::OBox(V3 c, V3 ax, V3 ay, V3 az, V3 half, uint32_t skip)
{
    size_t s = VertexCount();
    b_.OBox(c, ax, ay, az, half, skip);
    Paint(s);
}

void Kit::YawBox(V3 c, V3 half, float yawDeg, uint32_t skip)
{
    const float a = yawDeg * (kPi / 180.0f);
    V3 ax{std::cos(a), 0, -std::sin(a)}, az{std::sin(a), 0, std::cos(a)};
    OBox(c, ax, {0, 1, 0}, az, half, skip);
}

void Kit::Quad(V3 p0, V3 p1, V3 p2, V3 p3, V3 hint)
{
    size_t s = VertexCount();
    b_.Quad(p0, p1, p2, p3, hint);
    Paint(s);
}

void Kit::Tube(const std::vector<V3>& pts, float radius, int sides, bool caps)
{
    size_t s = VertexCount();
    b_.Tube(pts, std::vector<float>(pts.size(), radius), sides, caps, caps);
    Paint(s);
}

void Kit::Tube(const std::vector<V3>& pts, const std::vector<float>& radii, int sides, bool caps)
{
    size_t s = VertexCount();
    b_.Tube(pts, radii, sides, caps, caps);
    Paint(s);
}

void Kit::Pillow(V3 centre, V3 depth, V3 up, V3 width, V3 half)
{
    constexpr int rings = 10, segments = 48;
    constexpr float quarterTurn = 0.5f * kPi;
    const size_t first = VertexCount();
    std::vector<uint32_t> seam;
    seam.reserve(2 * segments);

    // The last two rings form a narrow welt. Each panel shares the same edge positions.
    auto point = [&](float a, float t, float face) {
        const float s = std::sin(a), c = std::cos(a);
        const float square = 1.0f / std::sqrt(std::sqrt(s*s*s*s + c*c*c*c));
        const float swell = 1.0f + 0.012f * std::exp(-13500.0f * (t - 1.0f) * (t - 1.0f));
        const float outline = square * std::sin(t * quarterTurn) * swell;
        const float fill = std::max(0.0f, std::cos(t * quarterTurn));
        const float compression = 1.0f - 0.09f * outline * c * c;
        return centre + width * (half.z * c * outline) + up * (half.y * s * outline)
               + depth * (face * half.x * fill * compression);
    };
    for (float face : {-1.0f, 1.0f})
    {
        const uint32_t pole = E(centre + depth * (face * half.x), depth * face, width, Cross(depth * face, width), 0.0f, 0.0f);
        uint32_t previous[segments]{};
        for (int ri = 1; ri <= rings; ++ri)
        {
            uint32_t current[segments]{};
            const float t = static_cast<float>(ri) / rings;
            for (int i = 0; i < segments; ++i)
            {
                const float a = 2.0f * kPi * static_cast<float>(i) / segments;
                const V3 p = point(a, t, face);
                const V3 da = point(a + 0.001f, t, face) - point(a - 0.001f, t, face);
                const V3 dt = point(a, std::min(1.0f, t + 0.001f), face) - point(a, t - 0.001f, face);
                V3 n = Normalize(Cross(da, dt));
                if (Dot(n, depth * face) < 0.0f) n = -n;
                V3 tangent = width - n * Dot(n, width);
                if (Dot(tangent, tangent) < 0.001f) tangent = Cross(up, n);
                tangent = Normalize(tangent);
                current[i] = E(p, n, tangent, Cross(n, tangent), Dot(p - centre, width), Dot(p - centre, up));
                if (ri == rings) seam.push_back(current[i]);
            }
            auto tri = [&](uint32_t a, uint32_t b, uint32_t c) {
                // Ring angles increase from width toward up. For the front panel, that is -depth.
                if (Dot(Cross(width, up), depth * face) < 0.0f) std::swap(b, c);
                auto& indices = b_.mesh().indices;
                indices.insert(indices.end(), {a, b, c});
            };
            for (int i = 0; i < segments; ++i)
            {
                const int next = (i + 1) % segments;
                if (ri == 1) tri(pole, current[i], current[next]);
                else
                {
                    tri(previous[i], current[i], current[next]);
                    tri(previous[i], current[next], previous[next]);
                }
            }
            std::copy(std::begin(current), std::end(current), std::begin(previous));
        }
    }
    Paint(first);
    for (uint32_t index : seam)
    {
        auto& colour = b_.mesh().vertices[index].windowRect;
        colour.x *= 0.66f;
        colour.y *= 0.66f;
        colour.z *= 0.66f;
    }
}

void Kit::RoundBox(V3 c, V3 ax, V3 ay, V3 az, V3 half, float r, int seg)
{
    const size_t start = VertexCount();
    r = std::max(0.0f, std::min({r, half.x, half.y, half.z}));
    if (r < 1e-5f) r = 0.0f;
    seg = r > 0.0f ? std::max(1, seg) : 0;   // sharp box: no bands
    const V3 axes[3] = {ax, ay, az};
    const float h[3] = {half.x, half.y, half.z};
    // Grid lines along one axis: the flat part split to the cell size, each rounded band split so its arc
    // steps are equal in angle (the band spans 45 degrees of the edge arc; the other 45 lie on the next face).
    auto lines = [&](float hh) {
        std::vector<float> out;
        const float flat = hh - r;
        auto band = [&](int k) { return k == seg ? r : r * std::tan(0.25f * kPi * static_cast<float>(k) / static_cast<float>(seg)); };
        for (int k = seg; k >= 1; --k) out.push_back(k == seg ? -hh : -flat - band(k));
        const int n = std::max(1, static_cast<int>(std::ceil(2.0f * flat / std::max(1e-3f, b_.maxCell))));
        for (int i = 0; i <= n; ++i) out.push_back(-flat + 2.0f * flat * static_cast<float>(i) / static_cast<float>(n));
        for (int k = 1; k <= seg; ++k) out.push_back(k == seg ? hh : flat + band(k));
        if (flat <= 0.0f && n > 0) out.erase(out.begin() + seg + 1, out.begin() + seg + 1 + n); // flat part has zero length
        return out;
    };
    const std::vector<float> L[3] = {lines(h[0]), lines(h[1]), lines(h[2])};
    for (int fi = 0; fi < 3; ++fi)
        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            const int ja = (fi + 1) % 3, jb = (fi + 2) % 3;
            const V3 faceN = axes[fi] * static_cast<float>(sgn);
            const std::vector<float>&La = L[ja], &Lb = L[jb];
            std::vector<uint32_t> id(La.size() * Lb.size());
            std::vector<V3> pos(id.size());
            for (size_t b = 0; b < Lb.size(); ++b)
                for (size_t a = 0; a < La.size(); ++a)
                {
                    float q[3];
                    q[fi] = static_cast<float>(sgn) * h[fi];
                    q[ja] = La[a];
                    q[jb] = Lb[b];
                    float cl[3], d[3];
                    for (int t = 0; t < 3; ++t)
                    {
                        cl[t] = std::clamp(q[t], -(h[t] - r), h[t] - r);
                        d[t] = q[t] - cl[t];
                    }
                    const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    V3 nl = dl > 1e-9f ? V3{d[0] / dl, d[1] / dl, d[2] / dl} : V3{0, 0, 0};
                    if (dl <= 1e-9f) { float e[3] = {0, 0, 0}; e[fi] = static_cast<float>(sgn); nl = {e[0], e[1], e[2]}; }
                    const V3 pl{cl[0] + nl.x * r, cl[1] + nl.y * r, cl[2] + nl.z * r};
                    const V3 p = c + ax * pl.x + ay * pl.y + az * pl.z;
                    const V3 n = Normalize(ax * nl.x + ay * nl.y + az * nl.z);
                    V3 T = axes[ja] - n * Dot(axes[ja], n);
                    T = Normalize(T);
                    const V3 B = Cross(n, T);
                    const size_t k = b * La.size() + a;
                    pos[k] = p;
                    id[k] = E(p, n, T, B, La[a] + h[ja], Lb[b] + h[jb]);
                }
            for (size_t b = 0; b + 1 < Lb.size(); ++b)
                for (size_t a = 0; a + 1 < La.size(); ++a)
                {
                    const size_t i0 = b * La.size() + a, i1 = i0 + 1, i2 = i1 + La.size(), i3 = i0 + La.size();
                    b_.Tri(id[i0], id[i1], id[i2], pos[i0], pos[i1], pos[i2], faceN);
                    b_.Tri(id[i0], id[i2], id[i3], pos[i0], pos[i2], pos[i3], faceN);
                }
        }
    Paint(start);
}

void Kit::Lathe(V3 base, V3 axis, V3 ref, const std::vector<RY>& prof, int sides, bool smooth)
{
    if (prof.size() < 2 || sides < 3) return;
    const size_t start = VertexCount();
    axis = Normalize(axis);
    ref = Normalize(ref - axis * Dot(ref, axis));
    const V3 ref2 = Cross(axis, ref);
    auto P = [&](float r, float y, float ang) { return base + axis * y + (ref * std::cos(ang) + ref2 * std::sin(ang)) * r; };
    float vAcc = 0;
    for (size_t k = 0; k + 1 < prof.size(); ++k)
    {
        const RY p0 = prof[k], p1 = prof[k + 1];
        const float segLen = std::hypot(p1.r - p0.r, p1.y - p0.y);
        if (segLen < 1e-6f) continue;
        const bool fan0 = p0.r < kMinLatheRadius, fan1 = p1.r < kMinLatheRadius;
        if (fan0 && fan1) continue;
        auto slope = [&](size_t i) {
            return Normalize({prof[i + 1].y - prof[i].y, prof[i].r - prof[i + 1].r, 0.0f});
        };
        const V3 segment = slope(k);
        auto join = [&](size_t i) {
            const V3 adjacent = slope(i);
            return Dot(segment, adjacent) > 0.65f ? Normalize(segment + adjacent) : segment;
        };
        const V3 lower = smooth && k > 0 ? join(k - 1) : segment;
        const V3 upper = smooth && k + 2 < prof.size() ? join(k + 1) : segment;
        for (int j = 0; j < sides; ++j)
        {
            const float a0 = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(sides);
            const float a1 = 2.0f * kPi * static_cast<float>(j + 1) / static_cast<float>(sides);
            V3 qa = P(p0.r, p0.y, a0), qb = P(p0.r, p0.y, a1), qc = P(p1.r, p1.y, a1), qd = P(p1.r, p1.y, a0);
            // facet normal = d(angle) x d(profile): outward for a profile running up the outside
            // (angle runs from ref toward cross(axis, ref))
            V3 dS = (qc + qd) * 0.5f - (qa + qb) * 0.5f;
            V3 dA = (qb + qc) * 0.5f - (qa + qd) * 0.5f;
            V3 n = Normalize(Cross(dA, dS));
            V3 T = Normalize(dA - n * Dot(dA, n));
            auto vertex = [&](V3 p, float angle, V3 profileNormal, float u, float v, bool pole = false) {
                if (!smooth) return E(p, n, T, Cross(n, T), u, v);
                const V3 radial = ref * std::cos(angle) + ref2 * std::sin(angle);
                const V3 tangent = Cross(axis, radial);
                // At the revolution axis, use a single axial normal for the fan centre.
                const V3 normal = pole ? axis * std::copysign(1.0f, profileNormal.y)
                                       : radial * profileNormal.x + axis * profileNormal.y;
                return E(p, normal, tangent, Cross(normal, tangent), u, v);
            };
            const float am = 0.5f * (p0.r + p1.r);
            const float u0 = a0 * am, u1 = a1 * am;
            if (fan0)
            {
                uint32_t ia = vertex(qa, 0.5f * (a0 + a1), lower, 0.5f * (u0 + u1), vAcc, true),
                         ic = vertex(qc, a1, upper, u1, vAcc + segLen), id = vertex(qd, a0, upper, u0, vAcc + segLen);
                b_.Tri(ia, ic, id, qa, qc, qd, n);
            }
            else if (fan1)
            {
                uint32_t ia = vertex(qa, a0, lower, u0, vAcc), ib = vertex(qb, a1, lower, u1, vAcc),
                         ic = vertex(qc, 0.5f * (a0 + a1), upper, 0.5f * (u0 + u1), vAcc + segLen, true);
                b_.Tri(ia, ib, ic, qa, qb, qc, n);
            }
            else
            {
                uint32_t ia = vertex(qa, a0, lower, u0, vAcc), ib = vertex(qb, a1, lower, u1, vAcc),
                         ic = vertex(qc, a1, upper, u1, vAcc + segLen), id = vertex(qd, a0, upper, u0, vAcc + segLen);
                b_.Tri(ia, ib, ic, qa, qb, qc, n);
                b_.Tri(ia, ic, id, qa, qc, qd, n);
            }
        }
        vAcc += segLen;
    }
    Paint(start);
}

void Kit::Begin(const std::string& name, const std::string& kind)
{
    objName_ = name;
    objKind_ = kind;
    objStart_ = VertexCount();
    inObject_ = true;
}

void Kit::End()
{
    if (!inObject_) return;
    inObject_ = false;
    const std::vector<Vertex>& vs = b_.mesh().vertices;
    if (objStart_ >= vs.size()) return;
    V3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (size_t i = objStart_; i < vs.size(); ++i)
    {
        V3 p = plan_.xf.InvPoint({vs[i].pos.x, vs[i].pos.y, vs[i].pos.z});
        mn = Min(mn, p);
        mx = Max(mx, p);
    }
    LayoutRaw(objName_, objKind_, mn, mx);
}

void Kit::Clearance(const std::string& name, V3 mn, V3 mx) { LayoutRaw(name, "clearance", mn, mx); }

void Kit::LayoutRaw(const std::string& name, const std::string& kind, V3 mn, V3 mx)
{
    SceneGeometry::LayoutBox lb;
    lb.name = name;
    lb.kind = kind;
    lb.center = F3(plan_.xf.Point((mn + mx) * 0.5f));
    lb.halfExtent = F3((mx - mn) * 0.5f);
    lb.yawDegrees = plan_.facingDegrees;
    scene_.layoutBoxes.push_back(lb);
}

} // namespace sw::geo::interior

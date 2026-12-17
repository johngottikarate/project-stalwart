// interior_kit.cpp - emission helpers for the modelled interiors (see interior_kit.h).
#include "geometry/interior_kit.h"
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

void Kit::Lathe(V3 base, V3 axis, V3 ref, const std::vector<RY>& prof, int sides)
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
            V3 B = Cross(n, T);
            const float am = 0.5f * (p0.r + p1.r);
            const float u0 = a0 * am, u1 = a1 * am;
            if (fan0)
            {
                uint32_t ia = E(qa, n, T, B, 0.5f * (u0 + u1), vAcc), ic = E(qc, n, T, B, u1, vAcc + segLen),
                         id = E(qd, n, T, B, u0, vAcc + segLen);
                b_.Tri(ia, ic, id, qa, qc, qd, n);
            }
            else if (fan1)
            {
                uint32_t ia = E(qa, n, T, B, u0, vAcc), ib = E(qb, n, T, B, u1, vAcc),
                         ic = E(qc, n, T, B, 0.5f * (u0 + u1), vAcc + segLen);
                b_.Tri(ia, ib, ic, qa, qb, qc, n);
            }
            else
            {
                uint32_t ia = E(qa, n, T, B, u0, vAcc), ib = E(qb, n, T, B, u1, vAcc), ic = E(qc, n, T, B, u1, vAcc + segLen),
                         id = E(qd, n, T, B, u0, vAcc + segLen);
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

// dev_stubs.cpp - engine-side stand-ins for sw::BuildScene and sw::Director, used only while
// the geometry and director tracks are unfinished (cmake -DSW_DEV_STUBS=ON). The integrated
// build leaves SW_DEV_STUBS off and this whole file compiles to nothing.
#ifdef SW_DEV_STUBS

#include "common.h"
#include "shared/light_desc.h"
#include "interfaces.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

using namespace DirectX;

namespace sw {

namespace {

struct QuadInfo
{
    uint32_t material = MAT_CONCRETE;
    uint32_t flags = 0;
    float seed = 0.5f;
    float ao = 1.0f;
    bool panel = false;            // fill panelPos/panelSize from the quad corners
    float4 windowRect = {0, 0, 0, 0};
};

// Adds a quad: p0 is the bottom-left corner as seen from outside, r runs right, u runs up.
// Front faces are clockwise as seen from outside (D3D default).
void AddQuad(Mesh& m, XMFLOAT3 p0, XMFLOAT3 r, XMFLOAT3 u, const QuadInfo& q)
{
    XMVECTOR P = XMLoadFloat3(&p0), R = XMLoadFloat3(&r), U = XMLoadFloat3(&u);
    XMVECTOR T = XMVector3Normalize(R), B = XMVector3Normalize(U);
    XMVECTOR N = XMVector3Normalize(XMVector3Cross(U, R));
    const float w = XMVectorGetX(XMVector3Length(R)), h = XMVectorGetX(XMVector3Length(U));
    const uint32_t base = static_cast<uint32_t>(m.vertices.size());
    const float cu[4] = {0, 1, 1, 0}, cv[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i)
    {
        Vertex v = {};
        XMVECTOR p = XMVectorAdd(P, XMVectorAdd(XMVectorScale(R, cu[i]), XMVectorScale(U, cv[i])));
        XMStoreFloat3(&v.pos, p);
        XMStoreFloat3(&v.normal, N);
        XMStoreFloat3(&v.tangent, T);
        XMStoreFloat3(&v.bitangent, B);
        v.ao = q.ao * (cv[i] < 0.5f && std::fabs(XMVectorGetY(N)) < 0.5f ? 0.8f : 1.0f);
        v.material = q.material;
        v.seed = q.seed;
        v.flags = q.flags;
        v.uv = {XMVectorGetX(XMVector3Dot(p, T)), XMVectorGetX(XMVector3Dot(p, B))};
        if (q.panel)
        {
            v.panelPos = {cu[i] * w, cv[i] * h};
            v.panelSize = {w, h};
            v.windowRect = q.windowRect;
        }
        v.extra = {v.pos.y, 0.0f};
        m.vertices.push_back(v);
    }
    const uint32_t idx[6] = {0, 3, 2, 0, 2, 1};
    for (uint32_t i : idx) m.indices.push_back(base + i);
}

void AddBox(Mesh& m, XMFLOAT3 lo, XMFLOAT3 hi, uint32_t wallMat, uint32_t roofMat)
{
    const float dx = hi.x - lo.x, dy = hi.y - lo.y, dz = hi.z - lo.z;
    QuadInfo q;
    q.material = wallMat;
    AddQuad(m, {lo.x, lo.y, lo.z}, {dx, 0, 0}, {0, dy, 0}, q);    // -Z
    AddQuad(m, {hi.x, lo.y, hi.z}, {-dx, 0, 0}, {0, dy, 0}, q);   // +Z
    AddQuad(m, {lo.x, lo.y, hi.z}, {0, 0, -dz}, {0, dy, 0}, q);   // -X
    AddQuad(m, {hi.x, lo.y, lo.z}, {0, 0, dz}, {0, dy, 0}, q);    // +X
    q.material = roofMat;
    AddQuad(m, {lo.x, hi.y, lo.z}, {dx, 0, 0}, {0, 0, dz}, q);    // top
}

float Hash(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return static_cast<float>(x & 0xFFFFFF) / 16777216.0f;
}

// A panel-block facade on the -Z side: grid of panels, each with a window opening.
void AddFacadeBlock(Mesh& m, float x0, float z0, int bays, int floors, float depth, uint32_t seed)
{
    const float pw = 3.0f, fh = 2.8f, plinth = 1.2f;
    const float width = bays * pw, top = plinth + floors * fh;
    AddBox(m, {x0, 0, z0}, {x0 + width, plinth, z0 + depth}, MAT_CONCRETE, MAT_CONCRETE);
    // Back and side walls of the panel storeys, plus roof.
    QuadInfo q;
    q.material = MAT_PANEL;
    AddQuad(m, {x0 + width, plinth, z0 + depth}, {-width, 0, 0}, {0, top - plinth, 0}, q);
    AddQuad(m, {x0, plinth, z0 + depth}, {0, 0, -depth}, {0, top - plinth, 0}, q);
    AddQuad(m, {x0 + width, plinth, z0}, {0, 0, depth}, {0, top - plinth, 0}, q);
    q.material = MAT_ROOF;
    AddQuad(m, {x0, top, z0}, {width, 0, 0}, {0, 0, depth}, q);
    for (int f = 0; f < floors; ++f)
        for (int b = 0; b < bays; ++b)
        {
            QuadInfo p;
            p.material = MAT_PANEL;
            p.flags = VF_FACADE;
            p.panel = true;
            const uint32_t id = seed * 7919u + static_cast<uint32_t>(f * 131 + b);
            p.seed = Hash(id);
            p.windowRect = {0.75f, 0.85f, 2.25f, 2.35f};
            if (Hash(id ^ 0xABCDu) < 0.15f) p.flags |= VF_GLASS_LIT;
            AddQuad(m, {x0 + b * pw, plinth + f * fh, z0}, {pw, 0, 0}, {0, fh, 0}, p);
            // Glass pane, set slightly in front so the dev shader can show it.
            QuadInfo g;
            g.material = MAT_GLASS;
            g.flags = (p.flags & VF_GLASS_LIT) | VF_NO_SNOW;
            g.seed = p.seed;
            AddQuad(m, {x0 + b * pw + 0.75f, plinth + f * fh + 0.85f, z0 - 0.01f}, {1.5f, 0, 0}, {0, 1.5f, 0}, g);
        }
}

} // namespace

SceneGeometry BuildScene(const Config& cfg)
{
    return BuildScene(cfg, 0);
}

SceneGeometry BuildScene(const Config& cfg, uint32_t)
{
    SceneGeometry s;
    Mesh& m = s.mesh;
    const float2 yard = cfg.Vec2("scenery", "courtyard_size", {140, 160});
    QuadInfo ground;
    ground.material = MAT_ASPHALT;
    AddQuad(m, {-yard.x * 0.5f, 0, -yard.y * 0.5f}, {yard.x, 0, 0}, {0, 0, yard.y}, ground);

    AddFacadeBlock(m, -36.0f, 0.0f, 24, 9, 12.0f, 1977);
    AddFacadeBlock(m, -27.0f, 95.0f, 18, 12, 12.0f, 1983);

    // A rusty climbing frame and a lamp pole.
    AddBox(m, {-15, 0, -27}, {-14.9f, 2.2f, -26.9f}, MAT_RUST_METAL, MAT_RUST_METAL);
    AddBox(m, {-13, 0, -27}, {-12.9f, 2.2f, -26.9f}, MAT_RUST_METAL, MAT_RUST_METAL);
    AddBox(m, {-15, 2.1f, -27}, {-12.9f, 2.2f, -26.9f}, MAT_RUST_METAL, MAT_RUST_METAL);
    AddBox(m, {10, 0, -20}, {10.15f, 6, -19.85f}, MAT_RUST_METAL, MAT_RUST_METAL);
    AddBox(m, {9.85f, 6, -20.15f}, {10.3f, 6.2f, -19.7f}, MAT_LAMP, MAT_LAMP);
    // Dirt verge in front of the block.
    QuadInfo dirt;
    dirt.material = MAT_DIRT;
    AddQuad(m, {-36, 0.02f, -4}, {72, 0, 0}, {0, 0, 4}, dirt);

    PointLight lamp = {};
    lamp.pos = {10.07f, 5.9f, -19.9f};
    lamp.range = 18;
    lamp.color = {1.0f, 0.62f, 0.3f};
    lamp.intensity = 6;
    lamp.routing = LightRouting(LIGHT_CHANNEL_HERO, -1, false);
    s.lights.push_back(lamp);
    PointLight stair = lamp;
    stair.pos = {-28.5f, 2.5f, -0.6f};
    stair.color = {0.75f, 0.9f, 1.0f};
    stair.range = 8;
    stair.routing = LightRouting(LIGHT_CHANNEL_STAIRWELL, 0, false);
    s.lights.push_back(stair);

    XMFLOAT3 lo = {FLT_MAX, FLT_MAX, FLT_MAX}, hi = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const Vertex& v : m.vertices)
    {
        lo = {std::min(lo.x, v.pos.x), std::min(lo.y, v.pos.y), std::min(lo.z, v.pos.z)};
        hi = {std::max(hi.x, v.pos.x), std::max(hi.y, v.pos.y), std::max(hi.z, v.pos.z)};
    }
    s.boundsMin = lo;
    s.boundsMax = hi;
    s.markers.push_back({"hero_window", {-28.5f, 18.4f, 0.0f}, {0, 0, -1}});
    s.markers.push_back({"entrance_2", {-28.5f, 1.5f, 0.0f}, {0, 0, -1}});
    return s;
}

// Define SW_DEV_REAL_DIRECTOR to keep the stub scene but link the director track's Director.
#ifndef SW_DEV_REAL_DIRECTOR
struct Director::Impl
{
    double time = 0;
    double shotTime = 0;
    int shot = 0;
    bool paused = false;
    bool freeRoam = false;
    float age = 0.65f;
    bool hero = false;
    XMFLOAT3 freePos = {0, 2, -40};
    float yaw = 0, pitch = 0;
};

Director::Director() : impl(new Impl) {}
Director::~Director() { delete impl; }

void Director::Load(const Config& cfg, const SceneGeometry&)
{
    impl->age = cfg.Num("director", "age_start", 0.65f);
}

void Director::Update(double realDt, const InputState& in)
{
    Impl& d = *impl;
    if (in.togglePause) d.paused = !d.paused;
    if (in.toggleFreeRoam) d.freeRoam = !d.freeRoam;
    if (in.toggleHero) d.hero = !d.hero;
    if (in.nextShot) { d.shot = (d.shot + 1) % ShotCount(); d.shotTime = 0; }
    if (in.prevShot) { d.shot = (d.shot + ShotCount() - 1) % ShotCount(); d.shotTime = 0; }
    d.age = std::clamp(d.age + in.ageDelta * static_cast<float>(realDt) * 0.2f, 0.0f, 1.0f);
    if (!d.paused) { d.time += realDt; d.shotTime += realDt; }
    if (d.freeRoam)
    {
        const float dt = static_cast<float>(realDt);
        d.yaw += in.mouseDX * 0.003f + in.lookX * 2.0f * dt;
        d.pitch = std::clamp(d.pitch - in.mouseDY * 0.003f + in.lookY * 1.5f * dt, -1.5f, 1.5f);
        const float speed = static_cast<float>(realDt) * (in.fast ? 20.0f : 5.0f);
        XMFLOAT3 fwd = {std::sin(d.yaw) * std::cos(d.pitch), std::sin(d.pitch), std::cos(d.yaw) * std::cos(d.pitch)};
        XMFLOAT3 right = {std::cos(d.yaw), 0, -std::sin(d.yaw)};
        auto add = [&](const XMFLOAT3& v, float k) { d.freePos.x += v.x * k; d.freePos.y += v.y * k; d.freePos.z += v.z * k; };
        if (in.forward) add(fwd, speed);
        if (in.back) add(fwd, -speed);
        if (in.right) add(right, speed);
        if (in.left) add(right, -speed);
        if (in.up) d.freePos.y += speed;
        if (in.down) d.freePos.y -= speed;
        add(fwd, speed * in.moveY);
        add(right, speed * in.moveX);
        d.freePos.y += speed * in.rise;
    }
}

void Director::Seek(int shotIndex, double shotTime)
{
    impl->shot = std::clamp(shotIndex, 0, ShotCount() - 1);
    impl->shotTime = shotTime;
    impl->time = shotTime;
}

CameraState Director::Camera() const
{
    const Impl& d = *impl;
    CameraState c;
    if (d.freeRoam)
    {
        c.pos = d.freePos;
        c.target = {d.freePos.x + std::sin(d.yaw) * std::cos(d.pitch), d.freePos.y + std::sin(d.pitch),
                    d.freePos.z + std::cos(d.yaw) * std::cos(d.pitch)};
        c.fovYDegrees = 60;
        return c;
    }
    const float t = static_cast<float>(d.shotTime);
    if (d.shot == 0)
    {
        const float a = -0.75f + 0.03f * t;  // orbit in front of the -Z facade
        c.pos = {std::sin(a) * 60.0f, 8.0f, -std::cos(a) * 60.0f};
        c.target = {0, 13, 0};
        c.fovYDegrees = 50;
    }
    else if (d.shot == 1)
    {
        c.pos = {-25.0f, 2.0f + t, -14.0f};
        c.target = {-25.0f, 6.0f + t, 0.0f};
        c.fovYDegrees = 55;
    }
    else
    {
        c.pos = {20.0f, 2.0f, -60.0f};
        c.target = {-20.0f, 25.0f, 95.0f};
        c.fovYDegrees = 45;
    }
    return c;
}

float Director::SceneTime() const { return static_cast<float>(impl->time); }
float Director::Age() const { return impl->age; }
float4 Director::Flicker() const
{
    const float t = static_cast<float>(impl->time);
    return {std::sin(t * 37.0f) > -0.6f ? 1.0f : 0.15f, 1, 1, 1};
}
float Director::HeroWindowOn() const { return impl->hero ? 1.0f : 0.0f; }
float Director::FogDensityScale() const { return 1.0f; }
int Director::ShotCount() const { return 3; }

std::string Director::Status() const
{
    char buf[160];
    snprintf(buf, sizeof(buf), "Stalwart [dev stubs] shot %d t=%.1f age=%.2f%s%s", impl->shot, impl->shotTime, impl->age,
             impl->paused ? " PAUSED" : "", impl->freeRoam ? " FREE" : "");
    return buf;
}

#endif // SW_DEV_REAL_DIRECTOR

} // namespace sw

#endif // SW_DEV_STUBS

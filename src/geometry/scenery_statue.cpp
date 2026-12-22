// scenery_statue.cpp - the worker monument at the centre of the neighbourhood square (statue agent).
//
// A stepped concrete plinth clad in slabs (chipped corners, a blank eroded bronze plaque, a band of
// eroded raised letters with some missing, a dead wreath and a few dead carnations) carries a 4.2 m
// bronze worker with a sledgehammer resting on his right shoulder, his left fist clenched, the left
// foot stepping forward and the face lifted towards the main block.
//
// The figure is an implicit surface: tapered capsules (limbs, neck, handle), ellipsoids (torso, head,
// cap, boots, fists) and rounded boxes (hammer head, base plate) joined with a smooth minimum, with
// cloth folds added as small displacements. It is meshed with surface nets on a ~2.4 cm grid and
// shaded with gradient normals, so it reads as one cast, sculpted piece. Per vertex the builder bakes
// three values for ShadeStatue (shaders/statue.hlsli):
//   panelPos.x  polish 0..1 (the hand-worn hammer handle)
//   panelPos.y  rain exposure 0..1 (sky visibility above the surface)
//   extra.y     rain-streak amount 0..1 (runoff accumulated down the surface from the ledges)
//   uv.y        height above the plinth top (m), uv.x a horizontal coordinate (m)
#include "geometry/scenery_parts.h"
#include "shared/light_desc.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace sw::geo {
namespace {

// ------------------------------------------------------------------------------------------------
// Signed distance helpers
// ------------------------------------------------------------------------------------------------
float SMin(float a, float b, float k)
{
    if (k <= 0.0f) return std::min(a, b);
    float h = Clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return LerpF(b, a, h) - k * h * (1.0f - h);
}
// Smoothly removes the solid `cut` from `d`.
float SSub(float d, float cut, float k) { return -SMin(-d, cut, k); }

float SmoothStep(float a, float b, float x)
{
    float t = Clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// 0 outside [a, b], 1 in the middle.
float Window(float t, float a, float b)
{
    float x = Clamp((t - a) / (b - a), 0.0f, 1.0f);
    return 4.0f * x * (1.0f - x);
}

float Sphere(V3 q, float r) { return Length(q) - r; }

float Ellipsoid(V3 q, V3 r)
{
    float k0 = Length({q.x / r.x, q.y / r.y, q.z / r.z});
    float k1 = Length({q.x / (r.x * r.x), q.y / (r.y * r.y), q.z / (r.z * r.z)});
    if (k1 < 1e-9f) return -std::min(r.x, std::min(r.y, r.z));
    return k0 * (k0 - 1.0f) / k1;
}

float RoundBox(V3 q, V3 ax, V3 ay, V3 az, V3 half, float round)
{
    V3 d{std::fabs(Dot(q, ax)) - half.x + round, std::fabs(Dot(q, ay)) - half.y + round,
         std::fabs(Dot(q, az)) - half.z + round};
    V3 m{std::max(d.x, 0.0f), std::max(d.y, 0.0f), std::max(d.z, 0.0f)};
    return Length(m) + std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f) - round;
}

// Tapered capsule from a to b; t is returned for fold patterns.
float Cone(V3 p, V3 a, V3 b, float ra, float rb, float* tOut = nullptr, V3* qOut = nullptr)
{
    V3 ba = b - a;
    float t = Clamp(Dot(p - a, ba) / std::max(Dot(ba, ba), 1e-12f), 0.0f, 1.0f);
    V3 q = p - (a + ba * t);
    if (tOut) *tOut = t;
    if (qOut) *qOut = q;
    return Length(q) - LerpF(ra, rb, t);
}

// A sleeve or trouser leg: tapered capsule plus slanted cloth folds near one end and an optional cuff.
struct Limb
{
    V3 a, b;
    float ra = 0, rb = 0;
    V3 side{0, 0, 1};               // folds are deepest on this side (inside of a bent joint)
    float foldAmp = 0, foldFreq = 0, f0 = 0, f1 = 1;
    float cuff = 0, cuffT = 0;
};

float LimbD(V3 p, const Limb& L)
{
    float t = 0;
    V3 q;
    float d = Cone(p, L.a, L.b, L.ra, L.rb, &t, &q);
    if (L.foldAmp > 0.0f)
    {
        float len = Length(q);
        V3 qn = q * (1.0f / std::max(len, 1e-6f));
        float s = Dot(qn, L.side);
        float w = Window(t, L.f0, L.f1) * (0.45f + 0.55f * std::max(s, 0.0f));
        d -= L.foldAmp * w * std::sin((t * L.foldFreq + 0.3f * s) * 2.0f * kPi);
    }
    if (L.cuff > 0.0f) d -= L.cuff * Window(t, L.cuffT - 0.07f, L.cuffT + 0.07f);
    return d;
}

// Small 3D value noise for lumpy surfaces (wreath).
float Noise3(V3 p)
{
    float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    float tx = p.x - fx, ty = p.y - fy, tz = p.z - fz;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    tz = tz * tz * (3 - 2 * tz);
    auto h = [](float x, float y, float z) {
        return Hash01(static_cast<uint64_t>(static_cast<int64_t>(x) + 4096),
                      static_cast<uint64_t>(static_cast<int64_t>(y) + 4096),
                      static_cast<uint64_t>(static_cast<int64_t>(z) + 4096), 77);
    };
    float c00 = LerpF(h(fx, fy, fz), h(fx + 1, fy, fz), tx);
    float c10 = LerpF(h(fx, fy + 1, fz), h(fx + 1, fy + 1, fz), tx);
    float c01 = LerpF(h(fx, fy, fz + 1), h(fx + 1, fy, fz + 1), tx);
    float c11 = LerpF(h(fx, fy + 1, fz + 1), h(fx + 1, fy + 1, fz + 1), tx);
    return LerpF(LerpF(c00, c10, ty), LerpF(c01, c11, ty), tz);
}

// ------------------------------------------------------------------------------------------------
// The figure. "Human" units: a 1.8 m man, soles on y = 0, facing +Z, his right hand side on +X.
// ------------------------------------------------------------------------------------------------
enum Part { P_BODY = 0, P_HANDLE = 1, P_HEAD = 2, P_PLATE = 3 };

struct Figure
{
    Limb thighL, shinL, thighR, shinR, upperL, foreL, upperR, foreR;
    V3 kneeL, kneeR, elbowL, elbowR, ankleL, ankleR, toeL, toeR, fistL, fistR;
    V3 headO, hx, hy, hz;           // head frame (pitched up, turned slightly)
    V3 handleA, handleB, grip;      // handle from its free end to the head centre; grip = right fist
    V3 hamC, hamA, hamD, hamS;      // hammer head centre and axes (long, along the handle, across)

    void Setup()
    {
        // Legs: left foot forward, weight on the straight right (back) leg.
        V3 hipL{-0.095f, 0.93f, 0.01f}, hipR{0.095f, 0.93f, -0.01f};
        kneeL = {-0.125f, 0.53f, 0.13f};
        ankleL = {-0.135f, 0.12f, 0.19f};
        kneeR = {0.125f, 0.52f, -0.07f};
        ankleR = {0.145f, 0.12f, -0.16f};
        toeL = Normalize(V3{-0.2f, 0, 1});
        toeR = Normalize(V3{0.32f, 0, 1});
        thighL = {hipL, kneeL, 0.090f, 0.066f, {0, 0, -1}, 0.0055f, 3.0f, 0.62f, 1.0f, 0, 0};
        shinL = {kneeL, ankleL, 0.066f, 0.057f, {0, 0, 1}, 0.0065f, 3.5f, 0.70f, 1.0f, 0, 0};
        thighR = {hipR, kneeR, 0.090f, 0.066f, {0, 0, -1}, 0.0045f, 3.0f, 0.62f, 1.0f, 0, 0};
        shinR = {kneeR, ankleR, 0.066f, 0.057f, {1, 0, 0}, 0.0065f, 3.5f, 0.70f, 1.0f, 0, 0};

        // Arms: right arm carries the hammer on the shoulder, left hangs with a clenched fist.
        V3 shR{0.215f, 1.44f, -0.005f}, shL{-0.215f, 1.44f, -0.005f};
        elbowR = {0.265f, 1.20f, 0.085f};
        V3 wristR{0.155f, 1.265f, 0.275f};
        elbowL = {-0.27f, 1.185f, -0.04f};
        V3 wristL{-0.285f, 0.95f, 0.025f};
        V3 fdR = Normalize(wristR - elbowR), fdL = Normalize(wristL - elbowL);
        fistR = wristR + fdR * 0.055f;
        fistL = wristL + fdL * 0.055f;
        V3 udR = Normalize(elbowR - shR);
        V3 insideR = Normalize(fdR - udR * Dot(fdR, udR));
        upperR = {shR, elbowR, 0.062f, 0.050f, insideR, 0.0055f, 3.0f, 0.55f, 1.0f, 0, 0};
        foreR = {elbowR, wristR, 0.050f, 0.039f, insideR * -1.0f, 0.0045f, 2.5f, 0.0f, 0.45f, 0.006f, 0.86f};
        upperL = {shL, elbowL, 0.062f, 0.050f, {0, 0, 1}, 0.004f, 3.0f, 0.6f, 1.0f, 0, 0};
        foreL = {elbowL, wristL, 0.050f, 0.039f, {0, 0, 1}, 0.004f, 2.5f, 0.0f, 0.4f, 0.006f, 0.86f};

        // Head: lifted 14 degrees towards the block, turned 5 degrees to his left (away from the hammer).
        float pa = 14.0f * kPi / 180.0f, ya = -5.0f * kPi / 180.0f;
        headO = {0.0f, 1.585f, 0.0f};
        hx = {std::cos(ya), 0, -std::sin(ya)};
        hy = {-std::sin(pa) * std::sin(ya), std::cos(pa), -std::sin(pa) * std::cos(ya)};
        hz = {std::cos(pa) * std::sin(ya), std::sin(pa), std::cos(pa) * std::cos(ya)};

        // Sledgehammer: the handle runs through the right fist and rests on top of the right shoulder,
        // the head hangs behind the shoulder with its long axis in the vertical plane of the handle.
        grip = fistR;
        V3 rest{0.205f, 1.54f, -0.005f};
        hamD = Normalize(rest - grip);
        hamC = rest + hamD * 0.19f;
        handleA = grip - hamD * 0.23f;
        handleB = hamC;
        V3 up{0, 1, 0};
        hamA = Normalize(up - hamD * Dot(up, hamD));
        hamS = Normalize(Cross(hamA, hamD));
    }

    float Torso(V3 p) const
    {
        float d = Ellipsoid(p - V3{0, 0.97f, 0}, {0.162f, 0.12f, 0.108f});
        d = SMin(d, Ellipsoid(p - V3{0, 1.13f, 0.005f}, {0.152f, 0.14f, 0.104f}), 0.04f);
        d = SMin(d, Ellipsoid(p - V3{0, 1.32f, 0.02f}, {0.198f, 0.165f, 0.122f}), 0.04f);
        d = SMin(d, Ellipsoid(p - V3{0.075f, 1.345f, 0.072f}, {0.088f, 0.075f, 0.06f}), 0.03f);
        d = SMin(d, Ellipsoid(p - V3{-0.075f, 1.345f, 0.072f}, {0.088f, 0.075f, 0.06f}), 0.03f);
        d = SMin(d, Ellipsoid(p - V3{0, 1.40f, -0.035f}, {0.175f, 0.10f, 0.09f}), 0.04f);
        d = SMin(d, Ellipsoid(p - V3{0, 1.47f, -0.01f}, {0.14f, 0.05f, 0.08f}), 0.04f);
        d = SMin(d, Sphere(p - V3{0.21f, 1.45f, -0.005f}, 0.07f), 0.05f);
        d = SMin(d, Sphere(p - V3{-0.21f, 1.45f, -0.005f}, 0.07f), 0.05f);
        d = SMin(d, Ellipsoid(p - V3{0, 0.885f, 0}, {0.172f, 0.06f, 0.124f}), 0.03f); // jacket hem

        // Cloth folds: blousing above the belt, a diagonal pull across the chest from the hammer
        // shoulder, soft vertical folds down the back.
        float front = SmoothStep(-0.02f, 0.06f, p.z);
        float back = SmoothStep(0.0f, -0.06f, p.z);
        float fold = 0.0045f * Window(p.y, 1.045f, 1.17f) * std::sin((p.y - 1.045f) / 0.042f * 2.0f * kPi + p.x * 9.0f);
        fold += 0.0035f * Window(p.y, 1.10f, 1.42f) * front * std::sin(Dot(p, V3{0.55f, 1.0f, 0.0f}) / 0.075f * 2.0f * kPi);
        fold += 0.0030f * Window(p.y, 0.86f, 1.36f) * back * std::sin(p.x / 0.07f * 2.0f * kPi + p.y * 6.0f);
        d -= fold;

        d = SMin(d, Ellipsoid(p - V3{0, 1.035f, 0.003f}, {0.160f, 0.021f, 0.110f}), 0.004f);  // belt
        d = SMin(d, Ellipsoid(p - V3{0, 1.505f, -0.005f}, {0.098f, 0.03f, 0.083f}), 0.012f);  // collar
        d = SMin(d, Ellipsoid(p - V3{0.092f, 1.365f, 0.128f}, {0.046f, 0.011f, 0.014f}), 0.004f); // pocket flaps
        d = SMin(d, Ellipsoid(p - V3{-0.092f, 1.365f, 0.128f}, {0.046f, 0.011f, 0.014f}), 0.004f);
        return d;
    }

    float Head(V3 p) const
    {
        V3 r = p - headO;
        V3 q{Dot(r, hx), Dot(r, hy), Dot(r, hz)};
        float d = Ellipsoid(q - V3{0, 0.115f, -0.005f}, {0.087f, 0.105f, 0.10f});
        d = SMin(d, Ellipsoid(q - V3{0, 0.07f, 0.035f}, {0.072f, 0.085f, 0.075f}), 0.025f);
        d = SMin(d, Ellipsoid(q - V3{0, 0.03f, 0.045f}, {0.064f, 0.04f, 0.06f}), 0.02f);       // jaw
        d = SMin(d, Sphere(q - V3{0, 0.012f, 0.083f}, 0.026f), 0.015f);                         // chin
        d = SMin(d, Ellipsoid(q - V3{0.045f, 0.085f, 0.06f}, {0.03f, 0.025f, 0.03f}), 0.015f);  // cheekbones
        d = SMin(d, Ellipsoid(q - V3{-0.045f, 0.085f, 0.06f}, {0.03f, 0.025f, 0.03f}), 0.015f);
        d = SMin(d, Ellipsoid(q - V3{0, 0.118f, 0.083f}, {0.068f, 0.016f, 0.022f}), 0.012f);   // brow
        d = SMin(d, Cone(q, {0, 0.105f, 0.092f}, {0, 0.072f, 0.110f}, 0.011f, 0.016f), 0.008f); // nose
        d = SMin(d, Ellipsoid(q - V3{0.087f, 0.085f, -0.005f}, {0.014f, 0.03f, 0.02f}), 0.006f); // ears
        d = SMin(d, Ellipsoid(q - V3{-0.087f, 0.085f, -0.005f}, {0.014f, 0.03f, 0.02f}), 0.006f);
        d = SSub(d, Sphere(q - V3{0.031f, 0.097f, 0.095f}, 0.016f), 0.008f);                    // eye sockets
        d = SSub(d, Sphere(q - V3{-0.031f, 0.097f, 0.095f}, 0.016f), 0.008f);
        d = SSub(d, Ellipsoid(q - V3{0, 0.045f, 0.103f}, {0.026f, 0.0045f, 0.012f}), 0.004f);   // mouth
        // Flat worker's cap with a short brim.
        float cap = Ellipsoid(q - V3{0, 0.175f, 0}, {0.098f, 0.06f, 0.112f});
        cap = SMin(cap, Ellipsoid(q - V3{0, 0.205f, 0.025f}, {0.105f, 0.03f, 0.126f}), 0.02f);
        cap = SMin(cap, Ellipsoid(q - V3{0, 0.150f, 0.098f}, {0.078f, 0.0135f, 0.06f}), 0.006f);
        return SMin(d, cap, 0.004f);
    }

    float Boot(V3 p, V3 ankle, V3 toe) const
    {
        V3 side = Cross(V3{0, 1, 0}, toe);
        V3 c = V3{ankle.x, 0.045f, ankle.z} + toe * 0.06f;
        V3 q = p - c;
        float d = Ellipsoid({Dot(q, side), q.y, Dot(q, toe)}, {0.052f, 0.048f, 0.125f});
        V3 hc = V3{ankle.x, 0.05f, ankle.z} - toe * 0.025f;
        V3 qh = p - hc;
        d = SMin(d, Ellipsoid({Dot(qh, side), qh.y, Dot(qh, toe)}, {0.046f, 0.05f, 0.05f}), 0.02f);
        d = SMin(d, Cone(p, {ankle.x, 0.17f, ankle.z}, {ankle.x, 0.06f, ankle.z}, 0.052f, 0.05f), 0.02f);
        return std::max(d, -p.y); // flat sole
    }

    float Body(V3 p) const
    {
        float d = Torso(p);
        float legs = SMin(LimbD(p, thighL), LimbD(p, shinL), 0.02f);
        legs = SMin(legs, Sphere(p - kneeL, 0.064f), 0.02f);
        legs = SMin(legs, Boot(p, ankleL, toeL), 0.015f);
        float legR = SMin(LimbD(p, thighR), LimbD(p, shinR), 0.02f);
        legR = SMin(legR, Sphere(p - kneeR, 0.064f), 0.02f);
        legR = SMin(legR, Boot(p, ankleR, toeR), 0.015f);
        legs = SMin(legs, legR, 0.02f);
        d = SMin(d, legs, 0.035f);

        float armR = SMin(LimbD(p, upperR), LimbD(p, foreR), 0.02f);
        armR = SMin(armR, Sphere(p - elbowR, 0.05f), 0.015f);
        armR = SMin(armR, Ellipsoid(p - fistR, {0.044f, 0.05f, 0.05f}), 0.02f);
        float armL = SMin(LimbD(p, upperL), LimbD(p, foreL), 0.02f);
        armL = SMin(armL, Sphere(p - elbowL, 0.05f), 0.015f);
        armL = SMin(armL, Ellipsoid(p - fistL, {0.043f, 0.055f, 0.047f}), 0.02f);
        armL = SMin(armL, Ellipsoid(p - (fistL + V3{0.022f, 0.012f, 0.034f}), {0.016f, 0.022f, 0.016f}), 0.008f); // thumb
        d = SMin(d, SMin(armR, armL, 0.0f), 0.035f);

        float neck = Cone(p, {0, 1.45f, -0.015f}, headO + hy * 0.03f - hz * 0.01f, 0.063f, 0.052f);
        d = SMin(d, neck, 0.03f);
        d = SMin(d, Head(p), 0.02f);
        return d;
    }

    float Handle(V3 p) const { return Cone(p, handleA, handleB, 0.019f, 0.019f); }
    float HammerHead(V3 p) const { return RoundBox(p - hamC, hamA, hamD, hamS, {0.12f, 0.045f, 0.045f}, 0.012f); }
    float Plate(V3 p) const
    {
        return RoundBox(p - V3{0, -0.028f, 0.03f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.36f, 0.028f, 0.35f}, 0.012f);
    }

    float Eval(V3 p, int* part) const
    {
        float body = Body(p);
        float handle = Handle(p);
        float head = HammerHead(p);
        float plate = Plate(p);
        float d = SMin(body, handle, 0.006f);
        d = SMin(d, head, 0.004f);
        d = SMin(d, plate, 0.012f);
        if (part)
        {
            *part = P_BODY;
            float best = body;
            if (handle < best) { best = handle; *part = P_HANDLE; }
            if (head < best) { best = head; *part = P_HEAD; }
            if (plate < best) { *part = P_PLATE; }
        }
        return d;
    }
};

// ------------------------------------------------------------------------------------------------
// Surface nets: a sampled distance grid, one vertex per sign-changing cell (projected onto the
// surface), one quad per sign-changing grid edge, gradient normals.
// ------------------------------------------------------------------------------------------------
struct Grid
{
    V3 o;
    float h = 0;
    int nx = 0, ny = 0, nz = 0;
    std::vector<float> f;
    size_t Idx(int i, int j, int k) const { return (static_cast<size_t>(k) * ny + j) * nx + i; }
    float At(int i, int j, int k) const { return f[Idx(i, j, k)]; }
    // Trilinear sample; outside the grid counts as empty space.
    float Sample(V3 p) const
    {
        float gx = (p.x - o.x) / h, gy = (p.y - o.y) / h, gz = (p.z - o.z) / h;
        if (gx < 0 || gy < 0 || gz < 0 || gx >= nx - 1 || gy >= ny - 1 || gz >= nz - 1) return 1.0f;
        int i = static_cast<int>(gx), j = static_cast<int>(gy), k = static_cast<int>(gz);
        float tx = gx - i, ty = gy - j, tz = gz - k;
        float c00 = LerpF(At(i, j, k), At(i + 1, j, k), tx);
        float c10 = LerpF(At(i, j + 1, k), At(i + 1, j + 1, k), tx);
        float c01 = LerpF(At(i, j, k + 1), At(i + 1, j, k + 1), tx);
        float c11 = LerpF(At(i, j + 1, k + 1), At(i + 1, j + 1, k + 1), tx);
        return LerpF(LerpF(c00, c10, ty), LerpF(c01, c11, ty), tz);
    }
};

struct NetMesh
{
    std::vector<V3> p, n;
    std::vector<int> part;
    std::vector<uint32_t> tri; // already wound so cross(b - a, c - a) points outward
};

void EmitNetTriangles(Mesh& mesh, const NetMesh& net, uint32_t base)
{
    auto xyz = [](const float3& v) { return V3{v.x, v.y, v.z}; };
    for (size_t i = 0; i < net.tri.size(); i += 3)
    {
        uint32_t ids[] = {base + net.tri[i], base + net.tri[i + 1], base + net.tri[i + 2]};
        const Vertex& a = mesh.vertices[ids[0]];
        const Vertex& b = mesh.vertices[ids[1]];
        const Vertex& c = mesh.vertices[ids[2]];
        const V3 p = xyz(a.pos);
        const V3 cross = Cross(xyz(b.pos) - p, xyz(c.pos) - p);
        const float twiceArea = Length(cross);
        if (twiceArea <= 2e-8f) continue; // Slivers can collapse where the implicit surfaces meet.
        const V3 faceNormal = cross * (1.0f / twiceArea);

        // The shader reads one material per triangle. Keep the majority at a foliage/flower boundary.
        const Vertex& majority = b.material == c.material ? b : a;
        const uint32_t material = majority.material;
        const float seed = majority.seed;
        for (uint32_t id : ids)
        {
            Vertex corner = mesh.vertices[id];
            const bool replaceNormal = Dot(xyz(corner.normal), faceNormal) <= 0.0f;
            if (corner.material != material || replaceNormal)
            {
                corner.material = material;
                corner.seed = seed;
                if (replaceNormal)
                {
                    // A gradient at a sharp join can point past the plane of this face.
                    V3 tangent = xyz(corner.tangent);
                    tangent = tangent - faceNormal * Dot(tangent, faceNormal);
                    tangent = Dot(tangent, tangent) > 1e-4f ? Normalize(tangent) : AnyPerp(faceNormal);
                    V3 bitangent = Cross(faceNormal, tangent);
                    if (Dot(bitangent, xyz(corner.bitangent)) < 0.0f) bitangent = -bitangent;
                    corner.normal = {faceNormal.x, faceNormal.y, faceNormal.z};
                    corner.tangent = {tangent.x, tangent.y, tangent.z};
                    corner.bitangent = {bitangent.x, bitangent.y, bitangent.z};
                }
                id = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(corner);
            }
            mesh.indices.push_back(id);
        }
    }
}

// Runs fn(i) for every i in [0, n) on the hardware threads, `chunk` at a time. The distance field is a pure function and
// each i writes only its own slots, so the mesh is the same to the byte for any thread count.
template <class Fn>
void ParallelFor(size_t n, size_t chunk, const Fn& fn)
{
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t a = next.fetch_add(chunk); a < n; a = next.fetch_add(chunk))
            for (size_t i = a, e = std::min(n, a + chunk); i < e; ++i) fn(i);
    };
    const size_t threads = std::min<size_t>(std::clamp(std::thread::hardware_concurrency(), 1u, 16u), (n + chunk - 1) / chunk);
    std::vector<std::thread> pool;
    for (size_t t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
}

template <class F>
V3 Gradient(const F& sdf, V3 p, float e)
{
    V3 g{sdf(p + V3{e, 0, 0}, nullptr) - sdf(p - V3{e, 0, 0}, nullptr),
         sdf(p + V3{0, e, 0}, nullptr) - sdf(p - V3{0, e, 0}, nullptr),
         sdf(p + V3{0, 0, e}, nullptr) - sdf(p - V3{0, 0, e}, nullptr)};
    return g * (0.5f / e);
}

template <class F>
NetMesh SurfaceNet(const F& sdf, V3 lo, V3 hi, float h, Grid& g)
{
    g.o = lo;
    g.h = h;
    g.nx = static_cast<int>(std::ceil((hi.x - lo.x) / h)) + 1;
    g.ny = static_cast<int>(std::ceil((hi.y - lo.y) / h)) + 1;
    g.nz = static_cast<int>(std::ceil((hi.z - lo.z) / h)) + 1;
    g.f.assign(static_cast<size_t>(g.nx) * g.ny * g.nz, 1.0f);

    // Fill, skipping blocks whose centre is far from the surface.
    const int B = 6;
    const float blockR = h * B * 0.8661f + h * 2.0f;
    const int rowsY = (g.ny + B - 1) / B, rowsZ = (g.nz + B - 1) / B;
    ParallelFor(static_cast<size_t>(rowsY) * rowsZ, 1, [&](size_t row) {
        const int bj = static_cast<int>(row % rowsY) * B, bk = static_cast<int>(row / rowsY) * B;
        for (int bi = 0; bi < g.nx; bi += B)
        {
            int ei = std::min(bi + B, g.nx), ej = std::min(bj + B, g.ny), ek = std::min(bk + B, g.nz);
            V3 c = lo + V3{(bi + ei - 1) * 0.5f, (bj + ej - 1) * 0.5f, (bk + ek - 1) * 0.5f} * h;
            float dc = sdf(c, nullptr);
            bool far = std::fabs(dc) > blockR * 1.25f;
            for (int k = bk; k < ek; ++k)
                for (int j = bj; j < ej; ++j)
                    for (int i = bi; i < ei; ++i)
                        g.f[g.Idx(i, j, k)] = far ? dc : sdf(lo + V3{float(i), float(j), float(k)} * h, nullptr);
        }
    });

    // The cells the surface crosses, in grid order; their vertices are then solved independently.
    std::vector<V3> cells;   // each one's first guess
    NetMesh m;
    std::vector<int> cellV(static_cast<size_t>(g.nx) * g.ny * g.nz, -1);
    static const int kEdge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int k = 0; k + 1 < g.nz; ++k)
        for (int j = 0; j + 1 < g.ny; ++j)
            for (int i = 0; i + 1 < g.nx; ++i)
            {
                float v[8];
                int mask = 0;
                for (int c = 0; c < 8; ++c)
                {
                    v[c] = g.At(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1));
                    if (v[c] < 0) mask |= 1 << c;
                }
                if (mask == 0 || mask == 255) continue;
                V3 acc;
                int cnt = 0;
                for (const auto& e : kEdge)
                {
                    float a = v[e[0]], b = v[e[1]];
                    if ((a < 0) == (b < 0)) continue;
                    float t = a / (a - b);
                    V3 pa{float(e[0] & 1), float((e[0] >> 1) & 1), float((e[0] >> 2) & 1)};
                    V3 pb{float(e[1] & 1), float((e[1] >> 1) & 1), float((e[1] >> 2) & 1)};
                    acc += Lerp(pa, pb, t);
                    ++cnt;
                }
                V3 p = lo + (V3{float(i), float(j), float(k)} + acc * (1.0f / cnt)) * h;
                cellV[g.Idx(i, j, k)] = static_cast<int>(cells.size());
                cells.push_back(p);
            }
    m.p.resize(cells.size());
    m.n.resize(cells.size());
    m.part.resize(cells.size());
    ParallelFor(cells.size(), 128, [&](size_t c) {
        // Two Newton steps onto the surface, never leaving the cell's neighbourhood.
        const V3 start = cells[c];
        V3 p = start;
        for (int it = 0; it < 2; ++it)
        {
            V3 gr = Gradient(sdf, p, h * 0.25f);
            float g2 = Dot(gr, gr);
            if (g2 < 1e-8f) break;
            p = p - gr * (sdf(p, nullptr) / g2);
        }
        if (Length(p - start) > h) p = start;
        sdf(p, &m.part[c]);
        m.p[c] = p;
        m.n[c] = Normalize(Gradient(sdf, p, h * 0.35f));
    });

    auto cell = [&](int i, int j, int k) -> int {
        if (i < 0 || j < 0 || k < 0 || i + 1 >= g.nx || j + 1 >= g.ny || k + 1 >= g.nz) return -1;
        return cellV[g.Idx(i, j, k)];
    };
    auto quad = [&](int a, int b, int c, int d, V3 outward) {
        if (a < 0 || b < 0 || c < 0 || d < 0) return;
        // Split along the shorter diagonal.
        V3 pa = m.p[a], pb = m.p[b], pc = m.p[c], pd = m.p[d];
        int t[2][3];
        if (Dot(pa - pc, pa - pc) <= Dot(pb - pd, pb - pd))
        {
            int t0[3] = {a, b, c}, t1[3] = {a, c, d};
            std::memcpy(t[0], t0, sizeof(t0));
            std::memcpy(t[1], t1, sizeof(t1));
        }
        else
        {
            int t0[3] = {a, b, d}, t1[3] = {b, c, d};
            std::memcpy(t[0], t0, sizeof(t0));
            std::memcpy(t[1], t1, sizeof(t1));
        }
        for (auto& tr : t)
        {
            V3 x = m.p[tr[0]], y = m.p[tr[1]], z = m.p[tr[2]];
            V3 nn = m.n[tr[0]] + m.n[tr[1]] + m.n[tr[2]];
            if (Dot(nn, nn) < 1e-6f) nn = outward;
            if (Dot(Cross(y - x, z - x), nn) < 0) std::swap(tr[1], tr[2]);
            m.tri.push_back(static_cast<uint32_t>(tr[0]));
            m.tri.push_back(static_cast<uint32_t>(tr[1]));
            m.tri.push_back(static_cast<uint32_t>(tr[2]));
        }
    };
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i)
            {
                float f0 = g.At(i, j, k);
                if (i + 1 < g.nx)
                {
                    float f1 = g.At(i + 1, j, k);
                    if ((f0 < 0) != (f1 < 0))
                        quad(cell(i, j - 1, k - 1), cell(i, j, k - 1), cell(i, j, k), cell(i, j - 1, k), V3{f0 < 0 ? 1.0f : -1.0f, 0, 0});
                }
                if (j + 1 < g.ny)
                {
                    float f1 = g.At(i, j + 1, k);
                    if ((f0 < 0) != (f1 < 0))
                        quad(cell(i - 1, j, k - 1), cell(i, j, k - 1), cell(i, j, k), cell(i - 1, j, k), V3{0, f0 < 0 ? 1.0f : -1.0f, 0});
                }
                if (k + 1 < g.nz)
                {
                    float f1 = g.At(i, j, k + 1);
                    if ((f0 < 0) != (f1 < 0))
                        quad(cell(i - 1, j - 1, k), cell(i, j - 1, k), cell(i, j, k), cell(i - 1, j, k), V3{0, 0, f0 < 0 ? 1.0f : -1.0f});
                }
            }
    return m;
}

// Sky visibility from above: fraction of 7 upward rays (marched through the grid) that escape.
std::vector<float> Exposure(const NetMesh& m, const Grid& g)
{
    V3 dirs[7];
    dirs[0] = {0, 1, 0};
    for (int i = 0; i < 6; ++i)
    {
        float a = i * (2.0f * kPi / 6.0f);
        dirs[i + 1] = Normalize(V3{std::cos(a) * 0.75f, 1.0f, std::sin(a) * 0.75f});
    }
    std::vector<float> e(m.p.size());
    ParallelFor(m.p.size(), 256, [&](size_t v) {
        float open = 0, total = 0;
        for (int r = 0; r < 7; ++r)
        {
            float w = r == 0 ? 2.0f : 1.0f;
            total += w;
            if (Dot(dirs[r], m.n[v]) < -0.2f) continue; // ray goes into the surface
            V3 p = m.p[v] + m.n[v] * (g.h * 1.5f);
            bool hit = false;
            for (int s = 0; s < 60 && !hit; ++s)
            {
                p += dirs[r] * (g.h * 1.4f);
                hit = g.Sample(p) < 0.0f;
            }
            if (!hit) open += w;
        }
        e[v] = open / total;
    });
    return e;
}

// Rain runoff: rain lands on exposed upward faces and flows downhill along the mesh; drips off
// overhangs. Returns a 0..1 streak amount per vertex (log of the accumulated flow, softened).
std::vector<float> Runoff(const NetMesh& m, const std::vector<float>& exposure)
{
    const size_t n = m.p.size();
    std::vector<std::vector<uint32_t>> adj(n);
    for (size_t t = 0; t + 2 < m.tri.size(); t += 3)
        for (int a = 0; a < 3; ++a)
        {
            uint32_t u = m.tri[t + a], w = m.tri[t + (a + 1) % 3];
            adj[u].push_back(w);
            adj[w].push_back(u);
        }
    for (auto& l : adj)
    {
        std::sort(l.begin(), l.end());
        l.erase(std::unique(l.begin(), l.end()), l.end());
    }
    std::vector<uint32_t> order(n);
    for (size_t i = 0; i < n; ++i) order[i] = static_cast<uint32_t>(i);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return m.p[a].y > m.p[b].y; });
    std::vector<float> flow(n, 0.0f), total(n, 0.0f);
    for (size_t i = 0; i < n; ++i) flow[i] = exposure[i] * std::max(m.n[i].y, 0.0f);
    for (uint32_t i : order)
    {
        total[i] = flow[i];
        float sum = 0;
        float w[64];
        size_t cnt = std::min<size_t>(adj[i].size(), 64);
        for (size_t k = 0; k < cnt; ++k)
        {
            uint32_t j = adj[i][k];
            float dy = m.p[i].y - m.p[j].y;
            float wj = dy > 0 ? dy / std::max(Length(m.p[i] - m.p[j]), 1e-6f) : 0.0f;
            w[k] = wj * wj;
            sum += w[k];
        }
        if (sum <= 0) continue;
        float pass = m.n[i].y < -0.35f ? 0.25f : 0.97f; // most water drips off undersides
        for (size_t k = 0; k < cnt; ++k)
            flow[adj[i][k]] += flow[i] * pass * w[k] / sum;
    }
    std::vector<float> s(n);
    for (size_t i = 0; i < n; ++i) s[i] = Clamp(std::log2(1.0f + total[i]) / 5.5f, 0.0f, 1.0f);
    for (int it = 0; it < 3; ++it)
    {
        std::vector<float> t2(n);
        for (size_t i = 0; i < n; ++i)
        {
            float a = 0;
            for (uint32_t j : adj[i]) a += s[j];
            t2[i] = adj[i].empty() ? s[i] : 0.5f * s[i] + 0.5f * a / static_cast<float>(adj[i].size());
        }
        s.swap(t2);
    }
    return s;
}

// ------------------------------------------------------------------------------------------------
// Plinth pieces (local frame, metres, plinth centred on the origin, front = +Z)
// ------------------------------------------------------------------------------------------------
// Perimeter of a rectangle with chamfered (chipped) vertical corners, counter-clockwise from above.
std::vector<V3> Octagon(float hx, float hz, const float ch[4], float y)
{
    return {{hx, y, hz - ch[0]}, {hx - ch[0], y, hz}, {-hx + ch[1], y, hz}, {-hx, y, hz - ch[1]},
            {-hx, y, -hz + ch[2]}, {-hx + ch[2], y, -hz}, {hx - ch[3], y, -hz}, {hx, y, -hz + ch[3]}};
}

// Fills a convex horizontal polygon with concentric rings so AO and lighting have vertices inside.
void FillPolygon(MeshBuilder& b, const std::vector<V3>& poly, float y, bool down)
{
    std::vector<V3> per;
    for (size_t i = 0; i < poly.size(); ++i)
    {
        V3 a = poly[i], c = poly[(i + 1) % poly.size()];
        int segs = std::max(1, static_cast<int>(std::ceil(Length(c - a) / 0.6f)));
        for (int s = 0; s < segs; ++s) per.push_back(Lerp(a, c, float(s) / float(segs)));
    }
    float rmax = 0;
    for (const V3& p : per) rmax = std::max(rmax, std::sqrt(p.x * p.x + p.z * p.z));
    int rings = std::max(1, static_cast<int>(std::ceil(rmax / 0.6f)));
    V3 n{0, down ? -1.0f : 1.0f, 0}, T{1, 0, 0}, B{0, 0, 1};
    V3 cen{0, y, 0};
    uint32_t ic = b.Emit(cen, n, T, B);
    std::vector<uint32_t> prev, cur;
    std::vector<V3> prevP, curP;
    for (int r = 1; r <= rings; ++r)
    {
        float s = float(r) / float(rings);
        cur.clear();
        curP.clear();
        for (const V3& p : per)
        {
            V3 q{p.x * s, y, p.z * s};
            curP.push_back(q);
            cur.push_back(b.Emit(q, n, T, B));
        }
        size_t m = per.size();
        for (size_t i = 0; i < m; ++i)
        {
            size_t i1 = (i + 1) % m;
            if (r == 1)
                b.Tri(ic, cur[i], cur[i1], cen, curP[i], curP[i1], n);
            else
            {
                b.Tri(prev[i], cur[i], cur[i1], prevP[i], curP[i], curP[i1], n);
                b.Tri(prev[i], cur[i1], prev[i1], prevP[i], curP[i1], prevP[i1], n);
            }
        }
        prev = cur;
        prevP = curP;
    }
}

// One tier: chamfered walls from y0 to y1, a top, and optionally a bottom (for overhangs).
void Tier(MeshBuilder& b, float y0, float y1, float hx, float hz, const float ch[4], bool bottom)
{
    std::vector<V3> poly = Octagon(hx, hz, ch, y0);
    for (size_t i = 0; i < poly.size(); ++i)
    {
        V3 a = poly[i], c = poly[(i + 1) % poly.size()];
        V3 e = c - a;
        float len = Length(e);
        if (len < 1e-4f) continue;
        V3 mid = (a + c) * 0.5f;
        V3 n = Normalize(Cross(V3{0, 1, 0}, e));
        if (Dot(n, V3{mid.x, 0, mid.z}) < 0) n = -n;
        V3 T = Normalize(Cross(V3{0, 1, 0}, -n)); // right as seen from outside
        V3 org = Dot(e, T) > 0 ? a : c;
        b.Face(org, T, V3{0, 1, 0}, n, 0.0f, len, 0.0f, y1 - y0, {}, 0.6f);
    }
    FillPolygon(b, Octagon(hx, hz, ch, y1), y1, false);
    if (bottom) FillPolygon(b, Octagon(hx, hz, ch, y0), y0, true);
}

// Oriented box helper for small details in the plinth frame.
void Slab(MeshBuilder& b, V3 c, V3 half, float yawRad = 0.0f, uint32_t skip = 0)
{
    V3 ax{std::cos(yawRad), 0, -std::sin(yawRad)}, az{std::sin(yawRad), 0, std::cos(yawRad)};
    b.OBox(c, ax, {0, 1, 0}, az, half, skip);
}

// GPU HashF(seed * 17 + 0.3) from life.hlsli, so the flower seed is known to give a faded red.
float GpuClothHash(float seed)
{
    float s = seed * 17.0f + 0.3f;
    uint32_t u;
    std::memcpy(&u, &s, 4);
    uint32_t x = u * 747796405u + 2891336453u;
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
}
float RedClothSeed(uint64_t salt)
{
    for (uint64_t i = 0; i < 4096; ++i)
    {
        float s = Hash01(salt, i);
        if (GpuClothHash(s) > 0.9f && GpuClothHash(std::nextafter(s, 1.0f)) > 0.85f) return s;
    }
    return 0.5f;
}

struct Saved
{
    Xform xf;
    uint32_t material, flags;
    float seed, uOff, vOff, maxCell;
    V3 uvOrigin;
    const PanelMap* panel;
    bool facade;
};

} // namespace

// ------------------------------------------------------------------------------------------------
void BuildStatue(const Config& cfg, const ScenerySite& site, MeshBuilder& b, SceneGeometry& scene)
{
    Saved sv{b.xf, b.material, b.flags, b.seed, b.uOff, b.vOff, b.maxCell, b.uvOrigin, b.panel, b.facade};
    const uint64_t seed = static_cast<uint64_t>(cfg.Int("statue", "seed", 1957));
    Rng rng(seed);
    const float S = cfg.Num("statue", "figure_scale", 2.25f);            // figure metres per "human" metre
    const float headPitch = cfg.Num("statue", "plinth_height", 2.92f);   // plinth top (m)
    const float plinthTop = headPitch;

    // Face the main block's courtyard facade.
    V3 c = site.squareCentre;
    V3 target{0, 0, 0};
    if (!site.footprints.empty())
    {
        const Area& a = site.footprints[0].area;
        target = {0.5f * (a.x0 + a.x1), 0, 0.5f * (a.z0 + a.z1)};
    }
    V3 fwd = target - V3{c.x, 0, c.z};
    fwd.y = 0;
    fwd = Length(fwd) > 1e-3f ? Normalize(fwd) : V3{0, 0, 1};
    float yawDeg = std::atan2(fwd.x, fwd.z) * 180.0f / kPi;
    b.xf = Xform::RotY(yawDeg, V3{c.x, site.groundY, c.z});
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    b.uOff = b.vOff = 0;
    b.uvOrigin = {};
    b.maxCell = 0.6f;

    // ---------------------------------------------------------------- plinth
    b.material = MAT_CONCRETE;
    b.seed = Hash01(seed, 1);
    auto chips = [&](float lo, float hi, float out[4]) {
        for (int i = 0; i < 4; ++i) out[i] = rng.Range(lo, hi);
    };
    // Step 1 (ground step, 4.6 m square) with one corner broken away at the top.
    {
        float ch[4];
        chips(0.03f, 0.07f, ch);
        Tier(b, 0.0f, 0.21f, 2.30f, 2.30f, ch, false);
        float ch2[4] = {ch[0], ch[1], ch[2], ch[3]};
        ch2[rng.IRange(0, 3)] = rng.Range(0.16f, 0.22f);
        Tier(b, 0.21f, 0.30f, 2.30f, 2.30f, ch2, false);
    }
    // Step 2 with a chip on the front.
    {
        float ch[4];
        chips(0.025f, 0.06f, ch);
        Tier(b, 0.30f, 0.53f, 1.85f, 1.85f, ch, false);
        float ch2[4] = {ch[0], ch[1], ch[2], ch[3]};
        ch2[rng.Chance(0.5f) ? 0 : 1] = rng.Range(0.12f, 0.17f);
        Tier(b, 0.53f, 0.62f, 1.85f, 1.85f, ch2, false);
    }
    // Base course, the slab-clad die, a fillet, the projecting cornice and the top slab.
    {
        float ch[4];
        chips(0.02f, 0.045f, ch);
        Tier(b, 0.62f, 0.80f, 1.18f, 1.08f, ch, false);
        chips(0.015f, 0.03f, ch);
        Tier(b, 0.80f, 2.50f, 1.05f, 0.95f, ch, false);
        chips(0.015f, 0.03f, ch);
        Tier(b, 2.50f, 2.55f, 1.10f, 1.00f, ch, true);
        chips(0.02f, 0.06f, ch);
        Tier(b, 2.55f, 2.78f, 1.22f, 1.12f, ch, true);
        chips(0.02f, 0.05f, ch);
        Tier(b, 2.78f, plinthTop, 1.12f, 1.02f, ch, false);
    }
    // Joints between the cladding slabs of the die: two slabs per face, two courses high.
    b.material = MAT_SEALANT;
    {
        const float jw = 0.012f, jp = 0.004f;
        for (int f = 0; f < 4; ++f)
        {
            float yaw = f * 0.5f * kPi;
            bool xFace = (f & 1) != 0;
            float half = xFace ? 0.95f : 1.05f, depth = xFace ? 1.05f : 0.95f;
            V3 n{std::sin(yaw), 0, std::cos(yaw)};
            V3 cen = n * (depth + jp * 0.5f);
            Slab(b, cen + V3{0, 1.46f, 0}, {half - 0.03f, jw * 0.5f, jp * 0.5f}, yaw, F_NZ);
            Slab(b, cen + V3{0, 1.65f, 0}, {jw * 0.5f, 0.83f, jp * 0.5f}, yaw, F_NZ);
        }
    }
    // Plaque on the front: blank and eroded, with a raised border. Above it a band of raised
    // bronze letters, illegible from erosion, some fallen off and some broken.
    const size_t statueV0 = b.mesh().vertices.size();
    b.material = MAT_STATUE;
    b.seed = Hash01(seed, 2);
    {
        const float zf = 0.95f;
        Slab(b, {0, 1.70f, zf + 0.018f}, {0.62f, 0.36f, 0.018f}, 0.0f, F_NZ);
        const float bw = 0.035f, bz = zf + 0.036f + 0.006f;
        Slab(b, {0, 1.70f + 0.36f - bw, bz}, {0.62f, bw, 0.006f}, 0.0f, F_NZ);
        Slab(b, {0, 1.70f - 0.36f + bw, bz}, {0.62f, bw, 0.006f}, 0.0f, F_NZ);
        Slab(b, {0.62f - bw, 1.70f, bz}, {bw, 0.36f - 2 * bw, 0.006f}, 0.0f, F_NZ);
        Slab(b, {-0.62f + bw, 1.70f, bz}, {bw, 0.36f - 2 * bw, 0.006f}, 0.0f, F_NZ);
        const int letters = 11;
        const float lw = 0.105f, gap = 0.055f;
        float x0 = -0.5f * (letters * lw + (letters - 1) * gap) + 0.5f * lw;
        for (int i = 0; i < letters; ++i)
        {
            float r = rng.Uniform();
            if (r < 0.22f) continue; // fallen off: bare concrete
            float hgt = r < 0.36f ? rng.Range(0.05f, 0.10f) : 0.17f;  // broken stub
            float x = x0 + i * (lw + gap);
            Slab(b, {x, 2.215f + 0.5f * hgt, zf + 0.012f}, {0.5f * lw * rng.Range(0.75f, 1.0f), 0.5f * hgt, 0.012f}, 0.0f, F_NZ);
        }
    }
    const size_t statueV1 = b.mesh().vertices.size();
    for (size_t i = statueV0; i < statueV1; ++i)
    {
        Vertex& v = b.mesh().vertices[i];
        v.panelPos = {0.0f, 0.55f};   // half exposed, under the cornice
        v.extra.y = 0.35f;
    }

    // ---------------------------------------------------------------- the figure
    Figure fig;
    fig.Setup();
    auto figSdf = [&fig](V3 p, int* part) { return fig.Eval(p, part); };
    Grid grid;
    constexpr float defaultCell = 0.0105f;
    constexpr float minCell = 0.006f; // Keep the scalar field below eight million samples.
    float cell = cfg.Num("statue", "grid_cell", defaultCell);
    if (!std::isfinite(cell) || cell < minCell)
    {
        std::printf("[statue] invalid grid_cell %.4g; using %.4g\n", cell, defaultCell);
        cell = defaultCell;
    }
    NetMesh net = SurfaceNet(figSdf, V3{-0.40f, -0.07f, -0.35f}, V3{0.40f, 1.90f, 0.56f}, cell, grid);
    std::vector<float> expo = Exposure(net, grid);
    std::vector<float> streak = Runoff(net, expo);

    const float yBase = plinthTop + 0.056f * S; // plate underside on the plinth top
    auto toLocal = [&](V3 p) { return V3{p.x * S, yBase + p.y * S, p.z * S}; };
    b.material = MAT_STATUE;
    b.seed = Hash01(seed, 3);
    const V3 T0 = Normalize(V3{0.8f, 0.0f, 0.6f});
    const uint32_t figBase = static_cast<uint32_t>(b.mesh().vertices.size());
    for (size_t i = 0; i < net.p.size(); ++i)
    {
        V3 n = net.n[i];
        V3 T = T0 - n * Dot(T0, n);
        if (Dot(T, T) < 1e-4f) T = AnyPerp(n);
        T = Normalize(T);
        V3 Bt = Cross(n, T);
        if (Bt.y < 0) Bt = -Bt;
        V3 lp = toLocal(net.p[i]);
        uint32_t id = b.EmitUV(lp, n, T, Bt, Dot(lp, T0), lp.y - plinthTop);
        Vertex& v = b.mesh().vertices[id];
        float polish = 0;
        if (net.part[i] == P_HANDLE)
        {
            float dg = Length(net.p[i] - fig.grip);
            float ds = Length(net.p[i] - (fig.hamC - fig.hamD * 0.19f));
            polish = 0.55f + 0.45f * std::max(std::exp(-dg * dg / 0.006f), std::exp(-ds * ds / 0.004f));
        }
        v.panelPos = {polish, expo[i]};
        v.extra.y = streak[i];
    }
    EmitNetTriangles(b.mesh(), net, figBase);

    // Marker at the head, looking where the face looks.
    {
        V3 headC = toLocal(fig.headO + fig.hy * 0.11f);
        SceneGeometry::Marker mk;
        mk.name = "statue";
        V3 wp = b.xf.Point(headC);
        V3 wn = Normalize(b.xf.Dir(fig.hz));
        mk.pos = {wp.x, wp.y, wp.z};
        mk.normal = {wn.x, wn.y, wn.z};
        scene.markers.push_back(mk);
    }

    // ---------------------------------------------------------------- wreath and carnations
    {
        const float th = 18.0f * kPi / 180.0f;
        const V3 wu{0, std::cos(th), -std::sin(th)};     // up in the wreath plane (leans on the die)
        const V3 wn{0, std::sin(th), std::cos(th)};      // wreath plane normal
        const V3 wr{1, 0, 0};
        const float R = 0.28f, r = 0.065f;
        const V3 W{-0.5f, 0.62f + (R + r) * std::cos(th), 1.119f};
        auto wSdf = [&](V3 p, int* part) {
            V3 q = p - W;
            float hgt = Dot(q, wn);
            V3 rad = q - wn * hgt;
            float rl = Length(rad);
            float d = std::sqrt((rl - R) * (rl - R) + hgt * hgt) - r;
            d -= 0.018f * (Noise3(p * 22.0f) - 0.45f) + 0.01f * (Noise3(p * 45.0f + V3{3, 1, 7}) - 0.5f); // fir clumps
            float fl = 1e9f;
            for (int i = 0; i < 6; ++i)
            {
                float a = (205.0f + 13.0f * i) * kPi / 180.0f;
                V3 fc = W + wr * (std::cos(a) * R) + wu * (std::sin(a) * R) + wn * 0.05f;
                fl = std::min(fl, Sphere(p - fc, 0.036f + 0.004f * float(i % 2)));
            }
            if (part) *part = fl < d ? 1 : 0;
            return std::min(d, fl);
        };
        Grid wg;
        V3 ext{R + r + 0.06f, R + r + 0.06f, R + r + 0.06f};
        NetMesh wm = SurfaceNet(wSdf, W - ext, W + ext, 0.02f, wg);
        const float flowerSeed = RedClothSeed(seed + 11);
        const float firSeed = Hash01(seed, 5);
        const uint32_t wb = static_cast<uint32_t>(b.mesh().vertices.size());
        for (size_t i = 0; i < wm.p.size(); ++i)
        {
            b.material = wm.part[i] == 1 ? MAT_CLOTH : MAT_BARK;
            b.seed = wm.part[i] == 1 ? flowerSeed : firSeed;
            V3 n = wm.n[i];
            V3 T = AnyPerp(n);
            b.Emit(wm.p[i], n, T, Cross(n, T));
        }
        EmitNetTriangles(b.mesh(), wm, wb);
        // Two ribbon tails lying on the step.
        b.material = MAT_CLOTH;
        b.seed = flowerSeed;
        for (int s = -1; s <= 1; s += 2)
        {
            float x = W.x + 0.06f * s;
            V3 p0{x - 0.03f, 0.626f, 1.24f}, p1{x + 0.03f, 0.626f, 1.24f};
            V3 p2{x + 0.03f + 0.1f * s, 0.626f, 1.58f}, p3{x - 0.03f + 0.1f * s, 0.626f, 1.58f};
            b.Quad(p0, p1, p2, p3, {0, 1, 0});
        }
        // Three dead carnations dropped on the ground step.
        for (int i = 0; i < 3; ++i)
        {
            float x = 0.35f + 0.12f * i + rng.Range(-0.03f, 0.03f);
            float z = 2.02f + rng.Range(-0.06f, 0.08f);
            float a = rng.Range(-0.5f, 0.5f);
            V3 s0{x, 0.306f, z}, s1{x + 0.42f * std::cos(a), 0.306f, z + 0.42f * std::sin(a) - 0.05f};
            b.material = MAT_BARK;
            b.seed = firSeed;
            b.Pole(s0, s1, 0.006f, 0.005f, 4, false, false);
            b.material = MAT_CLOTH;
            b.seed = flowerSeed;
            Slab(b, s0 + V3{0, 0.012f, 0}, {0.026f, 0.018f, 0.026f}, a);
        }
    }

    // ---------------------------------------------------------------- floodlight
    // A cold lamp head on a short rusty mast inside the kept-clear circle, aimed up at the figure.
    {
        const V3 base{1.10f, 0.0f, 3.05f};
        b.material = MAT_CONCRETE;
        b.seed = Hash01(seed, 7);
        b.Box(base - V3{0.17f, 0.0f, 0.17f}, base + V3{0.17f, 0.14f, 0.17f}, F_NY);
        b.material = MAT_RUST_METAL;
        b.seed = Hash01(seed, 8);
        const float mastTop = 3.05f;
        b.Pole(base + V3{0, 0.14f, 0}, base + V3{0, mastTop, 0}, 0.045f, 0.04f, 8, false, true);
        V3 head = base + V3{0, mastTop + 0.16f, 0.0f};
        V3 aim = toLocal(V3{0, 1.30f, 0.05f});
        V3 az = Normalize(aim - head);
        V3 ax = Normalize(Cross(V3{0, 1, 0}, az));
        V3 ay = Cross(az, ax);
        b.Pole(base + V3{0, mastTop - 0.02f, 0}, head - az * 0.05f, 0.025f, 0.025f, 6, false, false); // yoke
        b.OBox(head, ax, ay, az, {0.17f, 0.13f, 0.12f});
        b.material = MAT_SEALANT;                     // dark glass lens
        b.flags = VF_NO_SNOW;
        b.OBox(head + az * 0.125f, ax, ay, az, {0.135f, 0.10f, 0.006f}, F_NZ);
        b.flags = 0;

        PointLight L{};
        V3 lp = b.xf.Point(head + az * 0.35f);
        L.pos = {lp.x, lp.y, lp.z};
        L.range = cfg.Num("statue", "light_range", 14.0f);
        float3 col = cfg.Vec3("statue", "light_color", {0.75f, 0.85f, 1.0f});
        L.color = col;
        L.intensity = cfg.Num("statue", "light_intensity", 4.5f);
        L.routing = LightRouting(LIGHT_CHANNEL_STREET, -1, false);
        scene.lights.push_back(L);
    }

    b.xf = sv.xf;
    b.material = sv.material;
    b.flags = sv.flags;
    b.seed = sv.seed;
    b.uOff = sv.uOff;
    b.vOff = sv.vOff;
    b.maxCell = sv.maxCell;
    b.uvOrigin = sv.uvOrigin;
    b.panel = sv.panel;
    b.facade = sv.facade;
}

} // namespace sw::geo

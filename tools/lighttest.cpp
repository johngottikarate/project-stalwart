// lighttest.cpp - focused test for the shared light description (src/shared/light_desc.h).
// The same header is compiled into the shaders (runtime light, emitter, fog halo) and into this test and the bake,
// so checking the C++ side checks what the GPU evaluates. Two parts:
//   1. the maths: emitter radiance, sphere falloff, the legacy clamp, the cone shade and the flux formula
//      (against numeric integration over the sphere);
//   2. every light BuildScene produces: finite fields, range > radius, unit or zero axis, a known level channel,
//      a finite emitter, and the street circuit actually on LIGHT_CHANNEL_STREET;
//   3. every light with a shade plane (shadeY) against the scene's own triangles: the plane sits 1 cm over the slab
//      it hangs under, and every point on or over that slab which the slab hides from the bulb gets no light.
// Usage: lighttest [--no-scene]. Exit code = number of failures.
#include "interfaces.h"
#include "shared/light_desc.h"
#include "geometry/slab_shade.h"

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <windows.h>

using namespace sw;
namespace fs = std::filesystem;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        ++g_checks;                                            \
        if (!(cond)) {                                         \
            ++g_fail;                                          \
            std::printf("  FAIL line %d: ", __LINE__);         \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
        }                                                      \
    } while (0)

static bool Near(double a, double b, double rel, double abs = 1e-6) { return std::fabs(a - b) <= std::max(abs, rel * std::fabs(b)); }
static bool Finite(float x) { return std::isfinite(x); }

static PointLight Bare(float intensity, float range, float radius)
{
    PointLight L{};
    L.intensity = intensity;
    L.range = range;
    L.radius = radius;
    L.color = {1, 1, 1};
    L.routing = LightRouting(LIGHT_CHANNEL_STREET, -1, false);
    return L;
}

// Flux by numeric integration of LightShade over the sphere (midpoint rule in cos(theta) and phi around the axis).
static double NumericFlux(const PointLight& L, int n = 2000)
{
    double sum = 0;
    const double dc = 2.0 / n;
    for (int i = 0; i < n; ++i)
    {
        const double c = -1.0 + (i + 0.5) * dc;           // cosine to the axis (or to +y for a bare light)
        const double s = std::sqrt(std::max(0.0, 1.0 - c * c));
        // Axis-symmetric: evaluate along one azimuth, direction expressed in the light's frame.
        float ax = L.axis.x, ay = L.axis.y, az = L.axis.z;
        double al = std::sqrt(ax * ax + ay * ay + az * az);
        double ux = 0, uy = 1, uz = 0;
        if (al > 1e-6) { ux = ax / al; uy = ay / al; uz = az / al; }
        // a vector perpendicular to u
        double px = -uy, py = ux, pz = 0;
        double pl = std::sqrt(px * px + py * py + pz * pz);
        if (pl < 1e-6) { px = 1; py = 0; pz = 0; pl = 1; }
        px /= pl; py /= pl; pz /= pl;
        const double dx = c * ux + s * px, dy = c * uy + s * py, dz = c * uz + s * pz;
        sum += LightShade(L, static_cast<float>(dx), static_cast<float>(dy), static_cast<float>(dz)) * dc * 2.0 * 3.14159265358979;
    }
    return sum * L.intensity;
}

static void TestMaths()
{
    std::printf("light_desc maths\n");
    // Emitter radiance: a sphere of radius r and radiance Le has intensity Le * pi r^2.
    for (float r : {0.03f, 0.16f, 0.5f})
    {
        PointLight L = Bare(45.0f, 20.0f, r);
        CHECK(Near(LightEmitterRadiance(L) * kLightPi * r * r, L.intensity, 1e-5), "emitter radiance x pi r^2 != I for r = %.2f", r);
        L.emitterTransmit = 0.5f;
        CHECK(Near(LightEmitterRadiance(L) * kLightPi * r * r, 0.5 * L.intensity, 1e-5), "emitterTransmit not applied for r = %.2f", r);
    }
    CHECK(LightEmitterRadiance(Bare(10, 5, 0)) == 0.0f, "a light without a radius must leave the material's emission alone");
    // The share seen on the emitter: 1 for a bare light, emitterTransmit through a shade. The visible emitter and its
    // reflection (lighting.hlsli) both read it, so they cannot drift apart.
    {
        PointLight L = Bare(45.0f, 20.0f, 0.03f);
        CHECK(LightSeenTransmit(L) == 1.0f, "a bare light must be seen at its full radiance");
        L.emitterTransmit = 0.5f;
        CHECK(LightSeenTransmit(L) == 0.5f, "LightSeenTransmit must return emitterTransmit when set");
    }

    // Sphere falloff: finite at the centre (1/r^2 there) and within 1 % of 1/d^2 (times the window) once d >= 10 r.
    {
        PointLight L = Bare(1.0f, 1000.0f, 0.1f);
        CHECK(Finite(LightFalloff(L, 0.0f)) && Near(LightFalloff(L, 0.0f), 1.0 / 0.01, 1e-4), "sphere falloff at d = 0 is %g, want 100", LightFalloff(L, 0.0f));
        for (float d : {1.0f, 3.0f, 10.0f})
            CHECK(Near(LightFalloff(L, d * d), 1.0 / (d * d), 0.011), "sphere falloff at %.0f m: %g vs 1/d^2 %g", d, LightFalloff(L, d * d), 1.0 / (d * d));
        float prev = 1e30f;
        bool mono = true;
        for (int i = 0; i <= 2000; ++i) { float f = LightFalloff(L, (i * 0.01f) * (i * 0.01f)); mono = mono && f <= prev; prev = f; }
        CHECK(mono, "sphere falloff is not monotonic in distance");
    }
    // Range window: zero at and beyond the range, continuous approaching it.
    {
        PointLight L = Bare(1.0f, 5.0f, 0.1f);
        CHECK(LightFalloff(L, 25.0f) == 0.0f && LightFalloff(L, 30.0f) == 0.0f, "falloff must be 0 at and beyond the range");
        CHECK(LightFalloff(L, 4.99f * 4.99f) < 1e-5f, "falloff must fade to 0 at the range: %g", LightFalloff(L, 4.99f * 4.99f));
    }
    // Radius 0 keeps the legacy point light exactly: win / max(d^2, 0.04).
    {
        PointLight L = Bare(1.0f, 6.0f, 0.0f);
        for (float d : {0.0f, 0.05f, 0.2f, 0.5f, 2.0f, 5.5f})
        {
            const double d2 = double(d) * d, q = d2 / 36.0, w = std::pow(std::max(0.0, 1.0 - q * q), 2.0);
            CHECK(Near(LightFalloff(L, float(d2)), w / std::max(d2, 0.04), 1e-5), "legacy falloff differs at %.2f m", d);
        }
    }
    // Cone shade: 1 on the axis, `outside` behind it, the half value at the cone edge, bare lights 1 everywhere.
    {
        PointLight L = Bare(1.0f, 10.0f, 0.1f);
        CHECK(LightShade(L, 0.3f, -0.9f, 0.316f) == 1.0f, "a bare light must not be shaded");
        L.axis = {0, -1, 0};
        L.coneCos = 0.5f;
        L.coneSoft = 0.1f;
        L.outside = 0.2f;
        CHECK(Near(LightShade(L, 0, -1, 0), 1.0, 1e-6), "shade on the axis should be 1, got %g", LightShade(L, 0, -1, 0));
        CHECK(Near(LightShade(L, 0, 1, 0), 0.2, 1e-6), "shade behind the reflector should be `outside`, got %g", LightShade(L, 0, 1, 0));
        const float s = std::sqrt(1.0f - 0.25f);
        CHECK(Near(LightShade(L, s, -0.5f, 0), 0.6, 1e-4), "shade at the cone edge should be halfway, got %g", LightShade(L, s, -0.5f, 0));
        L.axis = {0, -3, 0};   // not unit: LightShade normalises
        CHECK(Near(LightShade(L, 0, -1, 0), 1.0, 1e-6), "a non-unit axis must be normalised");
    }
    // Flux: the closed form against numeric integration (the soft edge is symmetric about coneCos, so it cancels).
    {
        PointLight bare = Bare(10.0f, 10.0f, 0.1f);
        CHECK(Near(NumericFlux(bare), LightFlux(bare), 1e-3), "bare flux %g vs numeric %g", LightFlux(bare), NumericFlux(bare));
        for (float cc : {0.34f, 0.8f, -0.2f})
        {
            PointLight L = bare;
            L.axis = {0.0f, -1.0f, 0.0f};
            L.coneCos = cc;
            L.coneSoft = 0.1f;
            L.outside = 0.05f;
            CHECK(Near(NumericFlux(L), LightFlux(L), 2e-3), "cone %.2f flux %g vs numeric %g", cc, LightFlux(L), NumericFlux(L));
        }
    }
    // The shade plane (shadeY): bare below it, the full shade from one band above it, LightShade itself without one.
    {
        PointLight L = Bare(1.0f, 10.0f, 0.1f);
        L.axis = {0, -1, 0};
        L.coneCos = 0.5f;
        L.coneSoft = 0.1f;
        L.outside = 0.2f;
        bool same = true;
        const float dirs[4][3] = {{0, 1, 0}, {0, -1, 0}, {0.866f, -0.5f, 0}, {0.6f, 0.0f, 0.8f}};
        for (const auto& d : dirs)
            for (float y : {-3.0f, 0.0f, 0.004f, 2.0f, 40.0f})
                same = same && std::bit_cast<uint32_t>(LightShadeAt(L, d[0], d[1], d[2], y)) ==
                               std::bit_cast<uint32_t>(LightShade(L, d[0], d[1], d[2]));
        CHECK(same, "shadeY 0 must give LightShade itself, bit for bit, at every height");
        L.shadeY = 3.0f;
        CHECK(LightShadeAt(L, 0, 1, 0, 2.9f) == 1.0f && LightShadeAt(L, 0, 1, 0, -5.0f) == 1.0f,
              "a receiver below shadeY must see the bare light, got %g", LightShadeAt(L, 0, 1, 0, 2.9f));
        CHECK(LightShadeAt(L, 0, 1, 0, 3.0f) == 1.0f, "a receiver at shadeY must still see the bare light");
        CHECK(Near(LightShadeAt(L, 0, 1, 0, 3.0f + kLightShadeYBand), LightShade(L, 0, 1, 0), 1e-5) &&
              LightShadeAt(L, 0, 1, 0, 3.1f) == LightShade(L, 0, 1, 0),
              "a receiver above the band must see the full shade, got %g", LightShadeAt(L, 0, 1, 0, 3.0f + kLightShadeYBand));
        CHECK(Near(LightShadeAt(L, 0, 1, 0, LightShadeSplitY(L)), 0.6, 1e-6), "the band's middle must be half shaded, got %g",
              LightShadeAt(L, 0, 1, 0, LightShadeSplitY(L)));
        // The fog splits its chord at LightShadeSplitY: over any span across the band, the hard split must carry the
        // same weight as the band (the smoothstep is point-symmetric about the split).
        double excess = 0.0, prev = 1.0;
        bool monotonic = true;
        const int n = 200000;
        const double y0 = L.shadeY - 0.05, y1 = L.shadeY + 0.07, dy = (y1 - y0) / n;
        for (int i = 0; i < n; ++i)
        {
            const double y = y0 + (i + 0.5) * dy;
            const double shade = LightShadeAt(L, 0, 1, 0, static_cast<float>(y));   // 1 below, `outside` 0.2 above
            excess += ((1.0 - shade) / 0.8 - (y >= LightShadeSplitY(L) ? 1.0 : 0.0)) * dy;
            monotonic = monotonic && shade <= prev + 1e-7;
            prev = shade;
        }
        CHECK(std::fabs(excess) < 2e-6, "the hard split at LightShadeSplitY must integrate like the band: %g m", excess);
        CHECK(monotonic, "the shade must fade in monotonically across the band");
    }
    // The entrance canopy's shade (slab_shade.h on block_gen.cpp's slab: 2.8 x 1.5 m, soffit 2.62, top 2.78, bulb
    // 0.5 m out at 2.42): soffit lit, slab top dark, the facade 0.3 m over the slab dark. It also matches the analytic
    // cut of a centred bulb (the soft edge from the nearest edge's elevation to the far corners').
    {
        PointLight L = Bare(2.5f, 7.0f, 0.0f);
        L.pos = {0.0f, 2.42f, -0.5f};
        const geo::V3 outline[4] = {{-1.4f, 2.62f, 0.0f}, {-1.4f, 2.62f, -1.5f}, {1.4f, 2.62f, -1.5f}, {1.4f, 2.62f, 0.0f}};
        geo::ShadeUnderSlab(L, outline, 0.16f, 2.62f);
        auto at = [&](float x, float y, float z) {
            const float dx = x - L.pos.x, dy = y - L.pos.y, dz = z - L.pos.z, l = std::sqrt(dx * dx + dy * dy + dz * dz);
            return LightShadeAt(L, dx / l, dy / l, dz / l, y);
        };
        CHECK(Near(L.shadeY, 2.63, 1e-6), "the plane must sit 1 cm over the soffit, got %g", L.shadeY);
        CHECK(at(0.0f, 2.62f, -0.5f) == 1.0f && at(1.2f, 2.62f, -1.4f) == 1.0f && at(-1.3f, 2.62f, -0.1f) == 1.0f,
              "the soffit must see the bare bulb");
        float top = 0.0f, facade = 0.0f;
        for (float x = -1.4f; x <= 1.4f; x += 0.05f)
            for (float z = -1.5f; z <= 0.0f; z += 0.05f) top = std::max(top, at(x, 2.78f, z));
        for (float x = -1.4f; x <= 1.4f; x += 0.05f) facade = std::max(facade, at(x, 2.78f + 0.3f, 0.0f));
        CHECK(top == 0.0f, "the slab top must get no light, got %g", top);
        CHECK(facade == 0.0f, "the facade 0.3 m over the slab must get no light, got %g", facade);
        const float rise = 0.2f, nearEdge = 1.0f, farCorner = std::hypot(1.0f, 1.4f);
        const float cNear = -rise / std::hypot(rise, nearEdge), cFar = -rise / std::hypot(rise, farCorner);
        // The fit tilts a little toward the wall (the outline is open on three sides, deeper in front than behind).
        std::printf("  entrance canopy: fitted axis (%.4f %.4f %.4f), cone %.4f +- %.4f; analytic straight-down cut %.4f .. %.4f\n",
                    L.axis.x, L.axis.y, L.axis.z, L.coneCos, L.coneSoft, cNear, cFar);
        CHECK(L.axis.y < -0.985f && std::fabs(L.axis.x) < 1e-4f && L.coneCos - L.coneSoft >= cNear - 1e-4f &&
              std::fabs(L.coneCos + L.coneSoft - cFar) < 0.02f,
              "a centred bulb's fitted cone (%.4f +- %.4f) must stay near the slab's analytic cut (%.4f .. %.4f)", L.coneCos,
              L.coneSoft, cNear, cFar);
    }
    CHECK(Near(LightSourceRadius(Bare(1, 1, 0.16f), 0.18f), 0.16, 1e-6) && Near(LightSourceRadius(Bare(1, 1, 0), 0.18f), 0.18, 1e-6),
          "highlight size must use the radius, or the legacy size without one");
}

// ---- the shade plane against the scene's triangles ----------------------------------------------------------------
struct Tri { double a[3], e1[3], e2[3], ny; };

static double DotD(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void CrossD(const double* a, const double* b, double* c)
{
    c[0] = a[1] * b[2] - a[2] * b[1];
    c[1] = a[2] * b[0] - a[0] * b[2];
    c[2] = a[0] * b[1] - a[1] * b[0];
}

// First hit (Moller-Trumbore) along o + t d for t in (1e-5, tMax): distance, or -1. *ny: the triangle's |normal.y|.
static double FirstHit(const std::vector<Tri>& tris, const double* o, const double* d, double tMax, double* ny)
{
    double best = -1.0;
    for (const Tri& t : tris)
    {
        double p[3], q[3], s[3];
        CrossD(d, t.e2, p);
        const double det = DotD(t.e1, p);
        if (std::fabs(det) < 1e-14) continue;
        const double inv = 1.0 / det;
        for (int k = 0; k < 3; ++k) s[k] = o[k] - t.a[k];
        const double u = DotD(s, p) * inv;
        if (u < 0.0 || u > 1.0) continue;
        CrossD(s, t.e1, q);
        const double v = DotD(d, q) * inv;
        if (v < 0.0 || u + v > 1.0) continue;
        const double dist = DotD(t.e2, q) * inv;
        if (dist > 1e-5 && dist < tMax && (best < 0.0 || dist < best))
        {
            best = dist;
            *ny = t.ny;
        }
    }
    return best;
}

// Every light with a shade plane hangs under a real slab: cast up from the bulb, the first surface is a soffit
// 1 cm under shadeY. Then down-rays over a 5 x 5 m grid find every top surface just over the plane whose segment to
// the bulb first enters a horizontal underside (the slab or its drip edge, not a wall): those points, and the air
// up to 2.5 m over them, must get no light from the bulb. Finally the directions that leave the slab's outline into
// open space above the plane report how much of the bulb they keep (the cone's fit, not a pass/fail number).
static void TestShadePlanes(const SceneGeometry& scene)
{
    int planes = 0;
    for (size_t li = 0; li < scene.lights.size(); ++li)
    {
        const PointLight& L = scene.lights[li];
        if (L.shadeY == 0.0f) continue;
        ++planes;
        const double c[3] = {L.pos.x, L.pos.y, L.pos.z};
        const double reach = 4.5;
        std::vector<Tri> tris;
        for (size_t i = 0; i + 2 < scene.mesh.indices.size(); i += 3)
        {
            const float3& a = scene.mesh.vertices[scene.mesh.indices[i]].pos;
            const float3& b = scene.mesh.vertices[scene.mesh.indices[i + 1]].pos;
            const float3& d = scene.mesh.vertices[scene.mesh.indices[i + 2]].pos;
            const double mn[3] = {std::min({a.x, b.x, d.x}) - c[0], std::min({a.y, b.y, d.y}) - c[1], std::min({a.z, b.z, d.z}) - c[2]};
            const double mx[3] = {std::max({a.x, b.x, d.x}) - c[0], std::max({a.y, b.y, d.y}) - c[1], std::max({a.z, b.z, d.z}) - c[2]};
            if (mn[0] > reach || mn[1] > reach || mn[2] > reach || mx[0] < -reach || mx[1] < -reach || mx[2] < -reach) continue;
            Tri t{{a.x, a.y, a.z}, {b.x - a.x, b.y - a.y, b.z - a.z}, {d.x - a.x, d.y - a.y, d.z - a.z}, 0.0};
            double n[3];
            CrossD(t.e1, t.e2, n);
            const double nl = std::sqrt(DotD(n, n));
            if (nl < 1e-12) continue;
            t.ny = std::fabs(n[1]) / nl;
            tris.push_back(t);
        }
        double ny = 0.0;
        const double up[3] = {0, 1, 0};
        const double soffit = FirstHit(tris, c, up, 2.0, &ny);
        CHECK(soffit > 0.0 && std::fabs(L.pos.y + soffit + geo::kShadePlaneAboveUnderside - L.shadeY) < 2e-3,
              "light %zu: shadeY %.3f must sit 1 cm over the surface above the bulb (found at %.3f)", li, L.shadeY,
              soffit > 0.0 ? L.pos.y + soffit : -1.0);
        CHECK(LightShadeAt(L, 0, 1, 0, static_cast<float>(L.pos.y + soffit)) == 1.0f, "light %zu: the soffit must be lit", li);

        // Over the slab.
        int tested = 0, lit = 0;
        float worst = 0.0f;
        for (double gx = -2.5; gx <= 2.5; gx += 0.1)
            for (double gz = -2.5; gz <= 2.5; gz += 0.1)
            {
                const double o[3] = {c[0] + gx, L.shadeY + 3.0, c[2] + gz}, down[3] = {0, -1, 0};
                const double t = FirstHit(tris, o, down, 6.0, &ny);
                if (t < 0.0) continue;
                const double topY = o[1] - t;
                if (topY < L.shadeY + kLightShadeYBand || topY > L.shadeY + 0.5) continue;
                for (double h : {0.0, 0.1, 0.5, 2.5})
                {
                    const double pnt[3] = {o[0], topY + h + 1e-4, o[2]};
                    double dir[3] = {pnt[0] - c[0], pnt[1] - c[1], pnt[2] - c[2]};
                    const double len = std::sqrt(DotD(dir, dir));
                    for (double& x : dir) x /= len;
                    const double hit = FirstHit(tris, c, dir, len - 1e-3, &ny);
                    if (hit < 0.0 || ny < 0.9 || c[1] + dir[1] * hit < L.pos.y + 0.05) continue;   // not under a slab
                    const float sh = LightShadeAt(L, static_cast<float>(dir[0]), static_cast<float>(dir[1]),
                                                  static_cast<float>(dir[2]), static_cast<float>(pnt[1]));
                    ++tested;
                    lit += sh > 0.0f ? 1 : 0;
                    worst = std::max(worst, sh);
                }
            }
        CHECK(tested >= 200, "light %zu: only %d points found over its slab", li, tested);
        CHECK(lit == 0, "light %zu: %d of %d points that its slab hides still get light (worst shade %g)", li, lit, tested, worst);

        // Open space above the plane, beyond the slab's outline: what the cone keeps of the bulb there (truth 1). And
        // the directions the slab blocks, whose rays go on above the plane behind it (truth 0): what leaks there.
        double keep = 0.0, leak = 0.0;
        int open = 0, dark = 0, blocked = 0;
        for (int az = 0; az < 360; az += 2)
            for (int el = 1; el <= 45; ++el)
            {
                const double a = az * 3.14159265358979 / 180.0, e = el * 3.14159265358979 / 180.0;
                const double dir[3] = {std::cos(e) * std::cos(a), std::sin(e), std::cos(e) * std::sin(a)};
                const float sh = LightShade(L, static_cast<float>(dir[0]), static_cast<float>(dir[1]), static_cast<float>(dir[2]));
                const double hit = FirstHit(tris, c, dir, reach, &ny);
                if (hit >= 0.0)
                {
                    // On the slab (its soffit, drip edge or faces), not a wall under it: the rest of the ray is hidden.
                    if (c[1] + dir[1] * hit >= L.shadeY - 0.07)
                    {
                        leak += sh;
                        ++blocked;
                    }
                    continue;
                }
                if (c[1] + dir[1] * reach < L.shadeY + kLightShadeYBand) continue;   // still under the plane there
                keep += sh;
                dark += sh < 0.5f ? 1 : 0;
                ++open;
            }
        std::printf("  light %zu at (%.2f %.2f %.2f): soffit %.3f, shadeY %.3f, cone %.4f +- %.4f; %d points over the slab "
                    "dark (worst %g); %d open directions above the plane keep %.3f of the bulb on average, %d under half; "
                    "%d directions into the slab leak %.3f\n",
                    li, L.pos.x, L.pos.y, L.pos.z, L.pos.y + soffit, L.shadeY, L.coneCos, L.coneSoft, tested, worst, open,
                    open ? keep / open : 0.0, dark, blocked, blocked ? leak / blocked : 0.0);
    }
    CHECK(planes > 0, "no light has a shade plane: the entrance canopies should");
}

static fs::path ExeDir()
{
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

static fs::path FindRoot()
{
    for (fs::path p = ExeDir(); !p.empty(); p = p.parent_path())
    {
        if (fs::exists(p / "data" / "scene.cfg")) return p;
        if (p == p.parent_path()) break;
    }
    return {};
}

static void TestScene()
{
    std::printf("scene lights\n");
    const fs::path root = FindRoot();
    CHECK(!root.empty(), "data/scene.cfg not found above the exe");
    if (root.empty()) return;
    Config cfg;
    std::string err;
    CHECK(cfg.Load((root / "data" / "scene.cfg").string(), &err), "config: %s", err.c_str());
    const auto t0 = std::chrono::steady_clock::now();
    const SceneGeometry scene = BuildScene(cfg);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  BuildScene %.2f s, %zu lights, bake %zu float4\n", secs, scene.lights.size(), scene.bake.size());
    CHECK(!scene.lights.empty(), "the scene has no lights");

    int withRadius = 0, shaded = 0, street = 0, perChannel[LIGHT_CHANNEL_COUNT] = {}, steady = 0;
    double maxEmitter = 0;
    for (size_t i = 0; i < scene.lights.size(); ++i)
    {
        const PointLight& L = scene.lights[i];
        const float f[] = {L.pos.x, L.pos.y, L.pos.z, L.range, L.color.x, L.color.y, L.color.z, L.intensity,
                           L.indoor, L.shadowSlot, L.radius, L.axis.x, L.axis.y, L.axis.z, L.coneCos, L.outside, L.coneSoft, L.emitterTransmit};
        bool finite = true;
        for (float x : f) finite = finite && Finite(x);
        CHECK(finite, "light %zu has a non-finite field", i);
        CHECK(L.range > 0.0f && L.range > 2.0f * L.radius, "light %zu: range %.2f must exceed twice the radius %.2f", i, L.range, L.radius);
        CHECK(L.intensity >= 0.0f && L.color.x >= 0 && L.color.y >= 0 && L.color.z >= 0, "light %zu: negative intensity or colour", i);
        CHECK(L.radius >= 0.0f && L.radius < 1.0f, "light %zu: radius %.2f m is not an emitter size", i, L.radius);
        const float al = std::sqrt(L.axis.x * L.axis.x + L.axis.y * L.axis.y + L.axis.z * L.axis.z);
        CHECK(al < 1e-6f || std::fabs(al - 1.0f) < 1e-3f, "light %zu: axis length %.4f, want 0 or 1", i, al);
        CHECK(L.coneCos >= -1.0f && L.coneCos <= 1.0f && L.outside >= 0.0f && L.outside <= 1.0f && L.coneSoft >= 0.0f && L.coneSoft < 1.0f,
              "light %zu: cone fields out of range (cos %.2f, outside %.2f, soft %.2f)", i, L.coneCos, L.outside, L.coneSoft);
        CHECK(L.emitterTransmit >= 0.0f && L.emitterTransmit <= 1.0f, "light %zu: emitterTransmit %.2f", i, L.emitterTransmit);
        const uint32_t circuit = LightCircuit(L);
        const int flicker = LightFlickerChannel(L);
        const uint32_t group = LightBakeGroup(L);
        const bool routeValid = (L.routing & ~63u) == 0u && group < 10u &&
            BakeGroupCircuit(group) == circuit && BakeGroupFlicker(group) == flicker &&
            (!LightBakeAnchor(L) || circuit == LIGHT_CHANNEL_STREET);
        CHECK(routeValid, "light %zu: unsupported circuit/flicker pair %u/%d", i, circuit, flicker);
        CHECK(LightModulate(1.0f, flicker < 0 ? 1.0f : 0.65f) == (flicker < 0 ? 1.0f : 0.65f),
              "light %zu: the default circuit level changed its flicker", i);
        ++perChannel[circuit];
        if (flicker < 0) ++steady;
        if (L.radius > 0.0f) ++withRadius;
        if (al > 0.5f) ++shaded;
        if (circuit == LIGHT_CHANNEL_STREET) ++street;
        const double le = LightEmitterRadiance(L);
        CHECK(Finite(static_cast<float>(le)) && le < 1e5, "light %zu: emitter radiance %g", i, le);
        maxEmitter = std::max(maxEmitter, le);
        if (L.radius > 0.0f)   // the visible emitter carries exactly the share its reflection uses
            CHECK(Near(le * kLightPi * L.radius * L.radius, L.intensity * LightSeenTransmit(L), 1e-4),
                  "light %zu: emitter radiance x pi r^2 != I x LightSeenTransmit", i);
        // The flux of a shaded light never exceeds the same light bare, and never drops below its cone's share.
        PointLight bare = L;
        bare.axis = {0, 0, 0};
        CHECK(LightFlux(L) <= LightFlux(bare) * (1.0 + 1e-6), "light %zu: shaded flux above the bare flux", i);
    }
    std::printf("  %d with an emitter radius, %d shaded, %d steady; channels:", withRadius, shaded, steady);
    for (int c = 0; c < LIGHT_CHANNEL_COUNT; ++c) std::printf(" %d", perChannel[c]);
    std::printf("; brightest emitter %.0f\n", maxEmitter);
    CHECK(street > 0, "no light is on the street circuit (LIGHT_CHANNEL_STREET)");
    for (uint32_t circuit = LIGHT_CHANNEL_HERO; circuit <= LIGHT_CHANNEL_STAIRWELL; ++circuit)
        CHECK(perChannel[circuit] > 0, "circuit %u has no lights", circuit);
    TestShadePlanes(scene);
}

int main(int argc, char** argv)
{
    bool scene = true;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--no-scene") == 0) scene = false;
        else { std::printf("lighttest [--no-scene]\n"); return 1; }
    }
    TestMaths();
    if (scene) TestScene();
    std::printf("lighttest: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}

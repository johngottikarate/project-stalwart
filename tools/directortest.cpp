// directortest.cpp - console test for the Director (director track).
// Loads data/scene.cfg, builds a fake SceneGeometry holding only markers (BuildScene belongs to
// the geometry track and is not called), prints samples across the loop and checks:
// Seek determinism, cameras in front of the facade, marker resolution and fallback, events,
// flicker ranges, age, the scene clock, and free-roam input. Exit code = number of failures.
#include "interfaces.h"
#include "director/director_impl.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace sw;
namespace fs = std::filesystem;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(cond)) {                                                      \
            ++g_fail;                                                       \
            std::printf("FAIL line %d: ", __LINE__);                        \
            std::printf(__VA_ARGS__);                                       \
            std::printf("\n");                                              \
        }                                                                   \
    } while (0)

static fs::path ExeDir()
{
    wchar_t buf[MAX_PATH] = {};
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

static SceneGeometry FakeScene()
{
    SceneGeometry g;
    g.boundsMin = {-80, 0, -80};
    g.boundsMax = {80, 40, 110};
    const float3 n{0, 0, -1};
    g.markers.push_back({"hero_window", {-6.0f, 18.4f, -0.1f}, n});
    for (int i = 0; i < 4; ++i)
        g.markers.push_back({"entrance_" + std::to_string(i), {-36.0f + 18.0f * float(i) + 7.5f, 0.0f, -0.3f}, n});
    g.markers.push_back({"playground", {-14.0f, 0.0f, -26.0f}, {0, 1, 0}});
    g.markers.push_back({"block_center", {0.0f, 13.2f, 6.0f}, {0, 1, 0}});
    return g;
}

struct Snap
{
    CameraState cam;
    float4 flick;
    float hero, age, fog, time;
    std::string status;
};

static Snap Take(const Director& d)
{
    return {d.Camera(), d.Flicker(), d.HeroWindowOn(), d.Age(), d.FogDensityScale(), d.SceneTime(), d.Status()};
}

static bool Same(const Snap& a, const Snap& b)
{
    return std::memcmp(&a.cam, &b.cam, sizeof(CameraState)) == 0 && std::memcmp(&a.flick, &b.flick, sizeof(float4)) == 0 &&
           a.hero == b.hero && a.age == b.age && a.fog == b.fog && a.time == b.time && a.status == b.status;
}

static float Dist(float3 a, float3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
static float3 Dir(const CameraState& c)
{
    const float3 v{c.target.x - c.pos.x, c.target.y - c.pos.y, c.target.z - c.pos.z};
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / l, v.y / l, v.z / l};
}

static void Step(Director& d, double seconds, const InputState& in = {})
{
    // Feed 0.1 s frames; edge-triggered fields fire only on the first frame.
    InputState first = in, rest = in;
    rest.toggleFreeRoam = rest.nextShot = rest.prevShot = rest.togglePause = rest.toggleHero = false;
    rest.mouseDX = rest.mouseDY = 0;
    const int n = std::max(1, int(std::lround(seconds / 0.1)));
    for (int i = 0; i < n; ++i) d.Update(seconds / n, i == 0 ? first : rest);
}

static int FindHeroShot(const Director& d)
{
    for (size_t i = 0; i < d.impl->shots.size(); ++i)
        if (d.impl->shots[i].heroOnAt >= 0) return int(i);
    return -1;
}

int main()
{
    const fs::path root = FindRoot();
    CHECK(!root.empty(), "data/scene.cfg not found above %ls", ExeDir().c_str());
    if (root.empty()) return 1;
    Config cfg;
    std::string err;
    CHECK(cfg.Load((root / "data" / "scene.cfg").string(), &err), "config: %s", err.c_str());
    const SceneGeometry scene = FakeScene();

    Director d;
    d.Load(cfg, scene);
    Director::Impl& I = *d.impl;
    const int n = d.ShotCount();
    std::printf("Loaded %d shots, loop %.1f s, unresolved markers %d\n", n, I.totalDuration, I.unresolvedMarkers);
    CHECK(n == 5, "expected 5 shots, got %d", n);
    CHECK(I.unresolvedMarkers == 0, "%d marker names did not resolve", I.unresolvedMarkers);
    CHECK(I.totalDuration > 60 && I.totalDuration < 80, "loop length %.1f s is not ~70 s", I.totalDuration);
    double start = 0;
    for (int i = 0; i < n; ++i)
    {
        const auto& s = I.shots[i];
        std::printf("  %d %-14s %5.1f-%5.1f s  from (%.1f %.1f %.1f) to (%.1f %.1f %.1f)  aim (%.1f %.1f %.1f)->(%.1f %.1f %.1f)  fov %.0f->%.0f fog %.2f->%.2f%s%s\n",
                    i + 1, s.name.c_str(), start, start + s.duration, s.from.x, s.from.y, s.from.z, s.to.x, s.to.y, s.to.z,
                    s.lookFrom.x, s.lookFrom.y, s.lookFrom.z, s.lookTo.x, s.lookTo.y, s.lookTo.z, s.fov, s.fovTo, s.fogScale, s.fogScaleTo,
                    s.heroOnAt >= 0 ? "  hero" : "", s.flickerChannel >= 0 ? "  flicker" : "");
        start += s.duration;
    }
    const int hero = FindHeroShot(d);
    CHECK(hero >= 0, "no shot has hero_on_at");
    {   // markers resolved into the hero shot exactly
        const auto& s = I.shots[std::max(hero, 0)];
        CHECK(Dist(s.lookFrom, {-6.0f, 18.4f, -0.1f}) < 1e-4f && Dist(s.lookTo, {-6.0f, 18.4f, -0.1f}) < 1e-4f,
              "hero shot does not aim at the hero_window marker");
    }

    // ---------------- samples every 0.5 s across one loop (played, not seeked)
    std::printf("\n  time shot             t    camera pos              aim                     fov   tube  sodium tv    hero  age   fog\n");
    d.Seek(0, 0.0);
    int wraps = 0, lastShot = 0;
    const int samples = int(I.totalDuration / 0.5) + 2;
    for (int k = 0; k <= samples; ++k)
    {
        const CameraState c = d.Camera();
        const float4 f = d.Flicker();
        std::printf("  %5.1f %-14s %5.1f  (%6.2f %6.2f %7.2f)  (%6.2f %6.2f %6.2f)  %4.1f  %.2f  %.3f  %.2f  %.2f  %.3f %.2f\n",
                    d.SceneTime(), I.shots[I.shot].name.c_str(), I.ShotTime(), c.pos.x, c.pos.y, c.pos.z, c.target.x, c.target.y,
                    c.target.z, c.fovYDegrees, f.x, f.y, f.z, d.HeroWindowOn(), d.Age(), d.FogDensityScale());
        Step(d, 0.5);
        if (I.shot < lastShot) ++wraps;
        lastShot = I.shot;
    }
    CHECK(wraps == 1, "expected the loop to wrap once, saw %d", wraps);
    std::printf("  status: %s\n\n", d.Status().c_str());

    // ---------------- Seek determinism
    {
        Director fresh;
        fresh.Load(cfg, scene);
        int bad = 0;
        for (int i = 0; i < n; ++i)
            for (double frac : {0.0, 0.31, 0.5, 0.77, 1.0})
            {
                const double t = frac * I.shots[i].duration;
                d.Seek(i, t);
                const Snap a = Take(d);
                InputState mess;
                mess.toggleHero = mess.toggleFreeRoam = true;
                mess.forward = true;
                mess.ageDelta = 1;
                mess.mouseDX = 33;
                mess.moveY = 0.7f;
                mess.lookX = -0.6f;
                mess.rise = 0.4f;
                mess.padConnected = true;
                Step(d, 1.3, mess);
                d.Seek(i, t);
                const Snap b = Take(d);
                fresh.Seek(i, t);
                const Snap c = Take(fresh);
                if (!Same(a, b) || !Same(a, c)) ++bad;
            }
        CHECK(bad == 0, "%d Seek samples were not reproducible", bad);

        // Seek(shot, t) matches playing the timeline up to the same scene time.
        const int s = std::min(2, n - 1);
        double before = 0;
        for (int i = 0; i < s; ++i) before += I.shots[i].duration;
        d.Seek(0, 0.0);
        Step(d, before + 4.0);
        const Snap played = Take(d);
        fresh.Seek(s, 4.0);
        const Snap seeked = Take(fresh);
        CHECK(d.impl->shot == s, "playing to %.1f s landed in shot %d", before + 4.0, d.impl->shot);
        CHECK(Dist(played.cam.pos, seeked.cam.pos) < 1e-3f && Dist(played.cam.target, seeked.cam.target) < 1e-2f,
              "played vs seeked camera differ");
        CHECK(std::fabs(played.hero - seeked.hero) < 1e-4f && std::fabs(played.age - seeked.age) < 1e-4f, "played vs seeked events differ");
    }

    // ---------------- every shot camera stays outside the block
    {
        int bad = 0;
        for (int i = 0; i < n; ++i)
            for (double t = 0; t <= I.shots[i].duration + 1e-9; t += 0.05)
            {
                d.Seek(i, t);
                const CameraState c = d.Camera();
                const bool nearBlock = std::fabs(c.pos.x) < 36.0f && c.pos.y < 30.0f;
                const bool ok = (!nearBlock || c.pos.z < -0.5f) && c.pos.y > 0.3f && std::isfinite(c.target.x) &&
                                Dist(c.pos, c.target) > 0.5f && c.fovYDegrees > 5 && c.fovYDegrees < 120;
                if (!ok && bad++ < 5)
                    std::printf("  camera out of bounds: shot %d t=%.2f pos (%.2f %.2f %.2f)\n", i, t, c.pos.x, c.pos.y, c.pos.z);
            }
        CHECK(bad == 0, "%d camera samples inside or behind the facade", bad);
    }

    // ---------------- hero window event
    if (hero >= 0)
    {
        const float on = I.shots[hero].heroOnAt;
        d.Seek(hero, on - 0.05);
        CHECK(d.HeroWindowOn() == 0.0f, "hero lit before hero_on_at");
        d.Seek(hero, on + 0.7);
        CHECK(d.HeroWindowOn() == 1.0f, "hero not steady 0.7 s after switch-on");
        d.Seek(hero, I.shots[hero].duration);
        CHECK(d.HeroWindowOn() == 1.0f, "hero not on at the end of its shot");
        int drops = 0;
        float prev = 0;
        for (double t = 0; t < 0.7; t += 0.01)
        {
            d.Seek(hero, on + t);
            const float v = d.HeroWindowOn();
            if (v < prev - 0.3f) ++drops;
            prev = v;
        }
        CHECK(drops == 2, "bulb should stutter twice, saw %d drops", drops);
        for (int i = 0; i < n; ++i)
            if (i != hero)
            {
                d.Seek(i, I.shots[i].duration * 0.5);
                CHECK(d.HeroWindowOn() == 0.0f, "hero lit in shot %d", i);
            }
        // H toggles: on in a dark shot, off again, and off inside the hero shot.
        d.Seek(0, 1.0);
        InputState h;
        h.toggleHero = true;
        Step(d, 1.0, h);
        CHECK(d.HeroWindowOn() == 1.0f, "H did not switch the hero window on (%.2f)", d.HeroWindowOn());
        Step(d, 1.0, h);
        CHECK(d.HeroWindowOn() == 0.0f, "H did not switch the hero window off (%.3f)", d.HeroWindowOn());
        d.Seek(hero, on + 1.0);
        Step(d, 1.0, h);
        CHECK(d.HeroWindowOn() == 0.0f, "H did not override the scripted hero window");
    }

    // ---------------- flicker channels
    {
        int rangeBad = 0;
        for (int i = 0; i < n; ++i)
        {
            int low = 0, cnt = 0, tvChanges = 0;
            float prevTv = -1;
            for (double t = 0; t < I.shots[i].duration; t += 0.01)
            {
                d.Seek(i, t);
                const float4 f = d.Flicker();
                const bool agitatedSodium = I.shots[i].flickerChannel == 1;
                if (f.x < 0 || f.x > 1 || f.y < (agitatedSodium ? 0.7f : 0.93f) || f.y > 1 || f.z < 0.2f || f.z > 1 || f.w != (I.shots[i].flickerChannel == 0 ? 1.0f : 0.0f)) ++rangeBad;
                if (f.x < 0.5f) ++low;
                if (prevTv >= 0 && std::fabs(f.z - prevTv) > 0.12f) ++tvChanges;
                prevTv = f.z;
                ++cnt;
            }
            const float lowFrac = float(low) / float(cnt);
            const float tvRate = float(tvChanges) / I.shots[i].duration;
            std::printf("  flicker %-14s tube low %.1f%%  tv changes %.1f/s\n", I.shots[i].name.c_str(), 100 * lowFrac, tvRate);
            if (I.shots[i].flickerChannel == 0)
                CHECK(lowFrac > 0.08f, "stairwell tube barely flickers (%.3f)", lowFrac);
            else
                CHECK(lowFrac < 0.03f, "tube flickers too much outside the stairwell shot (%.3f)", lowFrac);
            CHECK(tvRate > 1.5f && tvRate < 6.0f, "tv changes %.1f per second", tvRate);
        }
        CHECK(rangeBad == 0, "%d flicker samples out of range", rangeBad);
    }

    // ---------------- age and the scene clock
    {
        d.Seek(0, 0.0);
        CHECK(std::fabs(d.Age() - I.ageStart) < 1e-6f, "age at start %.3f", d.Age());
        d.Seek(std::min(2, n - 1), 4.0);
        const double st = d.SceneTime();
        CHECK(std::fabs(d.Age() - std::clamp(I.ageStart + I.ageRate * float(st), 0.0f, 1.0f)) < 1e-5f, "age does not follow age_rate");
        InputState p;
        p.togglePause = true;
        Step(d, 0.1, p);
        const float a0 = d.Age();
        CHECK(d.SceneTime() == float(st), "pause did not stop scene time");
        InputState up;
        up.ageDelta = 1;
        Step(d, 1.0, up);
        CHECK(std::fabs(d.Age() - a0 - 0.08f) < 1e-4f, "] for 1 s changed age by %.4f", d.Age() - a0);
        Step(d, 30.0, up);
        CHECK(std::fabs(d.Age() - 1.0f) < 1e-5f, "age not clamped to 1");
        CHECK(d.Status().find("[paused]") != std::string::npos, "status lacks [paused]: %s", d.Status().c_str());
        Step(d, 0.1, p);   // unpause
        d.Seek(0, 0.0);
        d.Update(5.0, {});
        CHECK(std::fabs(d.SceneTime() - 0.1f) < 1e-6f, "a 5 s hitch advanced scene time by %.3f", d.SceneTime());
        d.Seek(n - 1, I.shots[n - 1].duration - 0.05);
        d.Update(0.1, {});
        CHECK(I.shot == 0 && std::fabs(I.ShotTime() - 0.05) < 1e-6, "loop wrap landed in shot %d t=%.3f", I.shot, I.ShotTime());
        d.Seek(std::min(2, n - 1), 4.2);
        const std::string s = d.Status();
        CHECK(s.rfind("Stalwart | shot 3/5 " + I.shots[std::min(2, n - 1)].name + " t=4.2s age=", 0) == 0, "status format: %s", s.c_str());
        std::printf("  status sample: %s\n", s.c_str());
    }

    // ---------------- free-roam
    {
        const int s = std::min(2, n - 1);
        d.Seek(s, 3.0);
        const CameraState c0 = d.Camera();
        InputState f;
        f.toggleFreeRoam = true;
        d.Update(0.0, f);
        const CameraState c1 = d.Camera();
        CHECK(I.freeRoam, "F did not enter free-roam");
        CHECK(Dist(c0.pos, c1.pos) < 1e-6f, "free-roam did not start at the Director camera");
        const float3 d0 = Dir(c0), d1 = Dir(c1);
        CHECK(Dist(d0, d1) < 1e-4f, "free-roam did not start with the Director's view direction");
        CHECK(d.Status().find("[free]") != std::string::npos, "status lacks [free]");

        const float yaw = I.freeYaw;
        const float t0 = d.SceneTime();
        InputState w;
        w.forward = true;
        Step(d, 1.0, w);
        float3 p = d.Camera().pos;
        const float3 expect{c1.pos.x + 4 * std::sin(yaw), c1.pos.y, c1.pos.z + 4 * std::cos(yaw)};
        CHECK(Dist(p, expect) < 1e-3f, "W for 1 s moved to (%.3f %.3f %.3f), expected (%.3f %.3f %.3f)", p.x, p.y, p.z, expect.x, expect.y, expect.z);
        CHECK(std::fabs(d.SceneTime() - t0 - 1.0f) < 1e-4f, "scene time stopped during free-roam");

        InputState r;
        r.right = true;
        r.fast = true;
        Step(d, 0.5, r);
        const float3 p2 = d.Camera().pos;
        const float3 expect2{p.x + 8 * std::cos(yaw), p.y, p.z - 8 * std::sin(yaw)};
        CHECK(Dist(p2, expect2) < 1e-3f, "Shift+D for 0.5 s did not move 8 m right");

        InputState e;
        e.up = true;
        Step(d, 0.5, e);
        CHECK(std::fabs(d.Camera().pos.y - p2.y - 2.0f) < 1e-3f, "E did not raise the camera 2 m in 0.5 s");
        InputState q;
        q.down = true;
        Step(d, 20.0, q);
        CHECK(std::fabs(d.Camera().pos.y - 0.3f) < 1e-5f, "Q did not stop at the ground clamp (y=%.3f)", d.Camera().pos.y);

        InputState m;
        m.mouseDX = 100;
        d.Update(0.016, m);
        CHECK(std::fabs(I.freeYaw - yaw - 12.0f * 3.14159265f / 180.0f) < 1e-4f, "100 px did not turn 12 degrees");
        m.mouseDX = 0;
        m.mouseDY = -10000;
        d.Update(0.016, m);
        CHECK(std::fabs(I.freePitch - 85.0f * 3.14159265f / 180.0f) < 1e-5f, "pitch not clamped at 85 degrees");
        const float3 look = Dir(d.Camera());
        CHECK(look.y > 0.99f, "camera does not look up after mouse up");

        // Space pauses scene time; the free camera still moves.
        InputState sp;
        sp.togglePause = true;
        Step(d, 0.1, sp);
        const float tp = d.SceneTime();
        const float3 pp = d.Camera().pos;
        Step(d, 1.0, w);
        CHECK(d.SceneTime() == tp, "scene time ran while paused");
        CHECK(Dist(d.Camera().pos, pp) > 3.9f, "free camera did not move while paused");
        Step(d, 0.1, sp);   // unpause

        // F again: back on the timeline where scene time is.
        d.Update(0.0, f);
        CHECK(!I.freeRoam, "F did not leave free-roam");
        Director ref;
        ref.Load(cfg, scene);
        ref.Seek(I.shot, I.ShotTime());
        CHECK(Dist(d.Camera().pos, ref.Camera().pos) < 1e-3f, "leaving free-roam did not resume the timeline camera");

        // N / B leave free-roam and jump shots.
        d.Update(0.0, f);
        const int before = I.shot;
        InputState nx;
        nx.nextShot = true;
        d.Update(0.0, nx);
        CHECK(!I.freeRoam && I.shot == (before + 1) % n && I.ShotTime() == 0.0, "N did not jump to the next shot");
        InputState pv;
        pv.prevShot = true;
        d.Update(0.0, pv);
        CHECK(I.shot == before, "B did not jump back");

        // Events still play in free-roam.
        if (hero >= 0)
        {
            d.Seek(hero, I.shots[hero].heroOnAt - 1.0);
            d.Update(0.0, f);
            Step(d, 2.0);
            CHECK(I.freeRoam && d.HeroWindowOn() == 1.0f, "hero event did not play during free-roam");
        }
    }

    // ---------------- Xbox controller (analog) input
    {
        auto wrapDeg = [](float rad) {
            float deg = rad * 180.0f / 3.14159265f;
            while (deg > 180) deg -= 360;
            while (deg < -180) deg += 360;
            return deg;
        };
        const int s = std::min(2, n - 1);
        InputState f;
        f.toggleFreeRoam = true;

        // Pure analog forward: moves along the view yaw on the horizontal plane, eased in.
        d.Seek(s, 3.0);
        d.Update(0.0, f);
        const float yaw = I.freeYaw;
        const float3 p0 = d.Camera().pos;
        InputState fwd;
        fwd.padConnected = true;
        fwd.moveY = 1.0f;
        Step(d, 1.0, fwd);
        const float3 p1 = d.Camera().pos;
        const float3 dp{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
        const float moved = Dist(p0, p1);
        CHECK(moved > 3.5f && moved <= 4.0f + 1e-3f, "analog forward 1 s moved %.3f m (expected 3.5-4, smoothed)", moved);
        CHECK(std::fabs(dp.y) < 1e-5f && std::fabs(dp.x / moved - std::sin(yaw)) < 1e-4f && std::fabs(dp.z / moved - std::cos(yaw)) < 1e-4f,
              "analog forward not along view yaw");
        std::printf("  pad forward 1 s: %.3f m (smoothing lag %.2f m)\n", moved, 4.0f - moved);

        // Release: the smoothed velocity eases out instead of stopping dead, then settles.
        Step(d, 0.1);
        const float3 p2 = d.Camera().pos;
        CHECK(Dist(p1, p2) > 0.05f && Dist(p1, p2) < 0.4f, "release did not ease out (%.3f m in 0.1 s)", Dist(p1, p2));
        Step(d, 1.0);
        const float3 p3 = d.Camera().pos;
        Step(d, 0.5);
        CHECK(Dist(p3, d.Camera().pos) < 1e-3f, "camera keeps drifting after the stick is released");

        // lookX turns right; lookY looks up (and down with pad_invert_y).
        const float y0 = I.freeYaw;
        InputState lk;
        lk.lookX = 1.0f;
        Step(d, 1.0, lk);
        const float turned = wrapDeg(I.freeYaw - y0);
        CHECK(turned > 100.0f && turned <= 110.0f + 1e-3f, "lookX 1 s turned %.2f deg (expected ~110, right = +)", turned);
        Step(d, 1.0);
        const float pitch0 = I.freePitch;
        InputState lu;
        lu.lookY = 0.25f;
        Step(d, 0.5, lu);
        CHECK(I.freePitch > pitch0 + 2.0f * 3.14159265f / 180.0f, "lookY up did not raise pitch");
        I.padInvertY = true;
        const float pitch1 = I.freePitch;
        Step(d, 0.5, lu);
        CHECK(I.freePitch < pitch1, "pad_invert_y did not invert pitch");
        I.padInvertY = false;
        Step(d, 1.0);

        // Rise (RT - LT) raises the camera.
        const float yb = d.Camera().pos.y;
        InputState rs;
        rs.rise = 1.0f;
        Step(d, 0.5, rs);
        const float rose = d.Camera().pos.y - yb;
        CHECK(rose > 1.5f && rose <= 2.0f + 1e-3f, "rise 0.5 s raised %.3f m", rose);
        Step(d, 1.0);

        // Keyboard + analog together never exceed 1x speed.
        const float3 q0 = d.Camera().pos;
        InputState both;
        both.forward = both.right = both.up = true;
        both.moveY = both.moveX = both.rise = 1.0f;
        Step(d, 2.0, both);
        const float q = Dist(q0, d.Camera().pos);
        CHECK(q <= 8.0f + 1e-3f && q > 7.9f, "keyboard + analog moved %.3f m in 2 s (limit 8)", q);
        Step(d, 1.0);

        // Mouse still works alongside the stick.
        const float y1 = I.freeYaw;
        InputState mm;
        mm.mouseDX = 50;
        mm.lookX = 0.0f;
        d.Update(0.016, mm);
        CHECK(std::fabs(wrapDeg(I.freeYaw - y1) - 6.0f) < 1e-3f, "mouse stopped working with the pad connected");

        // Seek resets smoothing state.
        Step(d, 0.2, fwd);
        d.Seek(s, 3.0);
        CHECK(I.padMoveX == 0 && I.padMoveY == 0 && I.padRise == 0 && I.padLookX == 0 && I.padLookY == 0 && I.padHeld == 0,
              "Seek did not reset controller smoothing");

        // Auto free-roam: only after holding a stick past 0.5 for 0.3 s.
        InputState hold;
        hold.moveY = 0.8f;
        Step(d, 0.2, hold);
        CHECK(!I.freeRoam, "auto free-roam fired before the hold time");
        Step(d, 0.1, hold);
        CHECK(I.freeRoam, "auto free-roam did not fire after 0.3 s");
        d.Seek(s, 3.0);
        InputState weak;
        weak.lookX = 0.45f;
        Step(d, 1.0, weak);
        CHECK(!I.freeRoam, "a stick under 0.5 entered free-roam");
        d.Seek(s, 3.0);
        Step(d, 0.2, hold);
        Step(d, 0.1);
        Step(d, 0.2, hold);
        CHECK(!I.freeRoam, "the hold timer did not reset when the stick was released");
        Step(d, 0.1, hold);
        CHECK(I.freeRoam, "auto free-roam did not fire after a fresh 0.3 s hold");
        const CameraState shotCam = [&] { Director r; r.Load(cfg, scene); r.Seek(s, 3.5); return r.Camera(); }();  // entered before the last frame advanced time
        CHECK(Dist(shotCam.pos, d.Camera().pos) < 0.3f, "auto free-roam did not start from the shot camera (%.3f m off)", Dist(shotCam.pos, d.Camera().pos));
        // Leaving with Y while still holding the stick must not re-enter immediately.
        InputState leave = hold;
        leave.toggleFreeRoam = true;
        Step(d, 1.0, leave);
        CHECK(!I.freeRoam, "auto free-roam re-entered while the stick was still held after Y");
        Step(d, 0.1);
        Step(d, 0.3, hold);
        CHECK(I.freeRoam, "auto free-roam did not re-arm after the stick was released");
        d.Seek(s, 3.0);
        I.padAutoFreeRoam = false;
        Step(d, 1.0, hold);
        CHECK(!I.freeRoam, "pad_auto_free_roam = 0 still entered free-roam");
        I.padAutoFreeRoam = true;
    }

    // ---------------- marker fallback, marker offsets, empty shot list
    {
        const fs::path tmp = ExeDir() / "directortest_tmp.cfg";
        {
            std::ofstream o(tmp);
            o << "[director]\nloop = 0\n"
                 "[shot.a]\nduration = 2\nfrom = 0, 5, -20\nlook_from = nowhere_marker\nlook_to = playground, 1, 2, 3\n"
                 "[shot.b]\nduration = 1\nfrom = entrance_1, 0, 1.5, -6\n";
        }
        Config c2;
        CHECK(c2.Load(tmp.string()), "cannot write/read %ls", tmp.c_str());
        std::printf("  (an unknown-marker warning is expected next)\n");
        Director x;
        x.Load(c2, scene);
        const auto& a = x.impl->shots[0];
        CHECK(x.impl->unresolvedMarkers == 1, "unknown marker count %d", x.impl->unresolvedMarkers);
        CHECK(Dist(a.lookFrom, {0, 13.2f, 6}) < 1e-5f, "unknown marker did not fall back to block_center");
        CHECK(Dist(a.lookTo, {-13, 2, -23}) < 1e-5f, "marker + offset wrong");
        CHECK(Dist(x.impl->shots[1].from, {-10.5f, 1.5f, -6.3f}) < 1e-5f, "entrance_1 offset wrong");
        CHECK(Dist(x.impl->shots[1].lookFrom, {0, 13.2f, 6}) < 1e-5f, "missing look_from did not default to block_center");
        Step(x, 5.0);
        CHECK(x.impl->shot == 1 && x.impl->ShotTime() == 1.0, "loop = 0 did not hold the last shot");

        std::ofstream(tmp) << "[director]\nloop = 1\n";
        Config c3;
        c3.Load(tmp.string());
        Director y;
        y.Load(c3, scene);
        CHECK(y.ShotCount() == 1, "empty shot list did not fall back to a default shot");
        Step(y, 1.0);
        CHECK(std::isfinite(y.Camera().pos.x), "default shot camera invalid");
        std::error_code ec;
        fs::remove(tmp, ec);
    }

    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}

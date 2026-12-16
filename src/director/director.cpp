// director.cpp - the Director: a scene clock separate from wall time, a shot list from
// data/scene.cfg, eased camera moves with hand-held drift, timed events (hero window, flicker),
// and free-roam as a separate input mode.
#include "director/director_impl.h"
#include "director/signals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace sw {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.0f;
constexpr float kPitchLimit = 85.0f * kDeg;
constexpr float kAgePerSecond = 0.08f;   // [ ] held: age change per second
constexpr double kMaxDt = 0.1;           // survive hitches: never advance more than this per frame

float3 Add(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
float3 Sub(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float3 Mul(float3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float  Dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float  Len(float3 a) { return std::sqrt(Dot(a, a)); }
float3 Cross(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float3 Lerp(float3 a, float3 b, float t) { return Add(a, Mul(Sub(b, a), t)); }
float  Lerp(float a, float b, float t) { return a + (b - a) * t; }

std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool ParseFloat(const std::string& s, float& out)
{
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtof(s.c_str(), &end);
    return end != s.c_str() && *end == '\0';
}

std::vector<std::string> SplitCommas(const std::string& s)
{
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= s.size())
    {
        size_t c = s.find(',', p);
        if (c == std::string::npos) c = s.size();
        out.push_back(Trim(s.substr(p, c - p)));
        p = c + 1;
    }
    return out;
}

// Resolves a point value: "x, y, z", "marker" or "marker, dx, dy, dz" (marker plus offset).
class PointResolver
{
public:
    PointResolver(const SceneGeometry& scene, int& unresolved) : scene_(scene), unresolved_(unresolved) {}

    bool FindMarker(const std::string& name, float3& out) const
    {
        for (const auto& m : scene_.markers)
            if (m.name == name) { out = m.pos; return true; }
        return false;
    }

    float3 Fallback() const
    {
        float3 p{0, 0, 0};
        if (FindMarker("block_center", p) || FindMarker("block_centre", p)) return p;
        return {0, 0, 0};
    }

    float3 Resolve(const std::string& value, const std::string& where, float3 def) const
    {
        const auto tok = SplitCommas(value);
        if (tok.empty() || tok[0].empty()) return def;
        float v[3] = {};
        if (ParseFloat(tok[0], v[0]))
        {
            if (tok.size() >= 3 && ParseFloat(tok[1], v[1]) && ParseFloat(tok[2], v[2])) return {v[0], v[1], v[2]};
            std::fprintf(stderr, "director: %s: expected \"x, y, z\" or a marker name, got \"%s\"\n", where.c_str(), value.c_str());
            return def;
        }
        float3 base{};
        if (!FindMarker(tok[0], base))
        {
            base = Fallback();
            ++unresolved_;
            std::fprintf(stderr, "director: %s: unknown marker \"%s\", using block_center (%.1f, %.1f, %.1f)\n",
                         where.c_str(), tok[0].c_str(), base.x, base.y, base.z);
        }
        if (tok.size() >= 4 && ParseFloat(tok[1], v[0]) && ParseFloat(tok[2], v[1]) && ParseFloat(tok[3], v[2]))
            return Add(base, {v[0], v[1], v[2]});
        if (tok.size() > 1)
            std::fprintf(stderr, "director: %s: offset after marker needs three numbers, ignoring it in \"%s\"\n", where.c_str(), value.c_str());
        return base;
    }

private:
    const SceneGeometry& scene_;
    int& unresolved_;
};

DirectorShot DefaultShot()
{
    DirectorShot s;
    s.name = "default";
    s.duration = 30.0f;
    s.from = {0.0f, 12.0f, -60.0f};
    s.to = {0.0f, 12.0f, -50.0f};
    s.lookFrom = s.lookTo = {0.0f, 13.0f, 6.0f};
    return s;
}

} // namespace

// ------------------------------------------------------------------ Impl helpers

double Director::Impl::ShotTime() const
{
    const double t = sceneTime - shotStart;
    return std::clamp(t, 0.0, static_cast<double>(shots[shot].duration));
}

float Director::Impl::ShotEase() const
{
    const float d = shots[shot].duration;
    return sig::Smootherstep(d > 0.0f ? static_cast<float>(ShotTime() / d) : 1.0f);
}

CameraState Director::Impl::TimelineCamera() const
{
    const DirectorShot& s = shots[shot];
    const float e = ShotEase();
    const float3 pos = Lerp(s.from, s.to, e);
    const float3 look = Lerp(s.lookFrom, s.lookTo, e);

    // Hand-held drift: low-frequency deterministic noise of scene time. A few centimetres of
    // translation and a fraction of a degree of yaw/pitch so the move feels filmed, not plotted.
    const double t = sceneTime;
    const float k = s.drift;
    const float3 off = Mul({sig::Drift(t * 0.23, 1), sig::Drift(t * 0.31, 2), sig::Drift(t * 0.19, 3)}, driftMeters * k);
    const float yaw = driftDegrees * kDeg * k * sig::Drift(t * 0.27, 4);
    const float pitch = driftDegrees * kDeg * k * 0.8f * sig::Drift(t * 0.21, 5);

    float3 fwd = Sub(look, pos);
    float dist = Len(fwd);
    if (dist < 1e-4f) { fwd = {0, 0, 1}; dist = 1.0f; }
    else fwd = Mul(fwd, 1.0f / dist);
    float3 right = Cross({0, 1, 0}, fwd);
    const float rl = Len(right);
    right = rl > 1e-4f ? Mul(right, 1.0f / rl) : float3{1, 0, 0};
    const float3 up = Cross(fwd, right);

    CameraState c;
    c.pos = Add(pos, off);
    const float3 dir = Add(fwd, Add(Mul(right, std::tan(yaw)), Mul(up, std::tan(pitch))));
    c.target = Add(c.pos, Mul(dir, dist));
    c.fovYDegrees = Lerp(s.fov, s.fovTo, e);
    return c;
}

float Director::Impl::ScriptedHero() const
{
    const DirectorShot& s = shots[shot];
    if (s.heroOnAt < 0.0f) return 0.0f;
    return sig::BulbOn(ShotTime() - s.heroOnAt);
}

void Director::Impl::SeekTo(int shotIndex, double shotTime)
{
    const int n = static_cast<int>(shots.size());
    shot = std::clamp(shotIndex, 0, n - 1);
    double start = 0.0;
    for (int i = 0; i < shot; ++i) start += shots[i].duration;
    shotStart = start;
    sceneTime = start + std::clamp(shotTime, 0.0, static_cast<double>(shots[shot].duration));
    loopStart = 0.0;
    freeRoam = false;
    heroManual = -1;
    ageUser = 0.0f;
    ResetPad();
}

void Director::Impl::ResetPad()
{
    padMoveX = padMoveY = padRise = 0.0f;
    padLookX = padLookY = 0.0f;
    padHeld = 0.0;
}

void Director::Impl::EnterFreeRoam()
{
    const CameraState c = TimelineCamera();
    const float3 dir = Sub(c.target, c.pos);
    const float len = Len(dir);
    freePos = c.pos;
    freeYaw = std::atan2(dir.x, dir.z);
    freePitch = len > 1e-5f ? std::clamp(std::asin(std::clamp(dir.y / len, -1.0f, 1.0f)), -kPitchLimit, kPitchLimit) : 0.0f;
    freeFovNow = c.fovYDegrees;
    freeRoam = true;
    ResetPad();
}

void Director::Impl::AdvanceShots()
{
    const int n = static_cast<int>(shots.size());
    for (;;)
    {
        const double d = shots[shot].duration;
        if (sceneTime - shotStart < d) return;
        if (shot + 1 < n) { shotStart += d; ++shot; }
        else if (loop) { shotStart += d; shot = 0; loopStart = shotStart; }
        else return;   // hold the last shot's final frame; scene time (flicker) keeps running
    }
}

void Director::Impl::JumpShot(int delta)
{
    // Scene time is never rewound by navigation: the new shot starts now.
    const int n = static_cast<int>(shots.size());
    const int next = ((shot + delta) % n + n) % n;
    if (delta > 0 && next < shot) loopStart = sceneTime;
    shot = next;
    shotStart = sceneTime;
    freeRoam = false;
    heroManual = -1;
    ResetPad();
    padHeld = -1.0;   // a stick still held from free-roam must be released before auto-entry re-arms
}

// ------------------------------------------------------------------ Director

Director::Director() : impl(new Impl)
{
    impl->shots.push_back(DefaultShot());
    impl->totalDuration = impl->shots[0].duration;
}

Director::~Director() { delete impl; }

void Director::Load(const Config& cfg, const SceneGeometry& scene)
{
    *impl = Impl{};
    Impl& d = *impl;
    const std::string D = "director";
    d.startShot = cfg.Int(D, "start_shot", 0);
    d.ageStart = cfg.Num(D, "age_start", 0.65f);
    d.ageRate = cfg.Num(D, "age_rate", 0.0f);
    d.ageResetOnLoop = cfg.Int(D, "age_reset_on_loop", 1) != 0;
    d.loop = cfg.Int(D, "loop", 1) != 0;
    d.freeFov = cfg.Num(D, "free_fov", 60.0f);
    d.freeSpeed = cfg.Num(D, "free_speed", 4.0f);
    d.mouseDegPerPixel = cfg.Num(D, "mouse_deg_per_px", 0.12f);
    d.driftMeters = cfg.Num(D, "drift_m", 0.035f);
    d.driftDegrees = cfg.Num(D, "drift_deg", 0.25f);
    d.padLookDegPerS = cfg.Num(D, "pad_look_deg_per_s", 110.0f);
    d.padLookPitchScale = cfg.Num(D, "pad_look_pitch_scale", 0.8f);
    d.padInvertY = cfg.Int(D, "pad_invert_y", 0) != 0;
    d.padAutoFreeRoam = cfg.Int(D, "pad_auto_free_roam", 1) != 0;
    d.padSmoothTime = std::max(0.0f, cfg.Num(D, "pad_smooth_s", 0.08f));
    d.padAutoThreshold = cfg.Num(D, "pad_auto_threshold", 0.5f);
    d.padAutoHold = cfg.Num(D, "pad_auto_hold_s", 0.3f);

    PointResolver res(scene, d.unresolvedMarkers);
    const float3 aimDefault = res.Fallback();
    for (const std::string& sec : cfg.SectionsWithPrefix("shot."))
    {
        DirectorShot s;
        s.name = sec.substr(5);
        const std::string where = "[" + sec + "]";
        s.duration = std::max(0.1f, cfg.Num(sec, "duration", 10.0f));
        if (!cfg.Has(sec, "from"))
            std::fprintf(stderr, "director: %s has no 'from', using the default camera\n", where.c_str());
        s.from = res.Resolve(cfg.Str(sec, "from"), where + " from", DefaultShot().from);
        s.to = cfg.Has(sec, "to") ? res.Resolve(cfg.Str(sec, "to"), where + " to", s.from) : s.from;
        s.lookFrom = res.Resolve(cfg.Str(sec, "look_from"), where + " look_from", aimDefault);
        s.lookTo = cfg.Has(sec, "look_to") ? res.Resolve(cfg.Str(sec, "look_to"), where + " look_to", s.lookFrom) : s.lookFrom;
        s.fov = std::clamp(cfg.Num(sec, "fov", 50.0f), 5.0f, 120.0f);
        s.fovTo = std::clamp(cfg.Num(sec, "fov_to", s.fov), 5.0f, 120.0f);
        s.fogScale = std::max(0.0f, cfg.Num(sec, "fog_scale", 1.0f));
        s.fogScaleTo = std::max(0.0f, cfg.Num(sec, "fog_scale_to", s.fogScale));
        s.heroOnAt = cfg.Has(sec, "hero_on_at") ? cfg.Num(sec, "hero_on_at", -1.0f) : -1.0f;
        s.flickerChannel = cfg.Has(sec, "flicker_channel") ? cfg.Int(sec, "flicker_channel", -1) : -1;
        s.drift = std::max(0.0f, cfg.Num(sec, "drift", 1.0f));
        d.shots.push_back(s);
    }
    if (d.shots.empty())
    {
        std::fprintf(stderr, "director: no [shot.*] sections, using a default shot\n");
        d.shots.push_back(DefaultShot());
    }
    d.totalDuration = 0.0;
    for (const auto& s : d.shots) d.totalDuration += s.duration;
    d.freeFovNow = d.freeFov;
    d.SeekTo(std::clamp(d.startShot, 0, static_cast<int>(d.shots.size()) - 1), 0.0);
}

void Director::Update(double realDt, const InputState& in)
{
    Impl& d = *impl;
    double dt = realDt;
    if (!(dt > 0.0)) dt = 0.0;          // also catches NaN
    dt = std::min(dt, kMaxDt);
    const float fdt = static_cast<float>(dt);
    d.liveTime += dt;

    // Edge-triggered commands commit their state before time moves.
    if (in.togglePause) d.paused = !d.paused;
    if (in.nextShot) d.JumpShot(+1);
    else if (in.prevShot) d.JumpShot(-1);
    if (in.toggleFreeRoam)
    {
        if (!d.freeRoam) d.EnterFreeRoam();
        else { d.freeRoam = false; d.ResetPad(); d.padHeld = -1.0; }
    }
    else if (!d.freeRoam && d.padAutoFreeRoam)
    {
        // Holding either stick past the threshold for padAutoHold seconds takes over the camera.
        const float moveMag = std::sqrt(in.moveX * in.moveX + in.moveY * in.moveY);
        const float lookMag = std::sqrt(in.lookX * in.lookX + in.lookY * in.lookY);
        // padHeld < 0 means disarmed (just left free-roam or jumped shots): release the sticks first.
        if (std::max(moveMag, lookMag) > d.padAutoThreshold)
        {
            if (d.padHeld >= 0.0)
            {
                d.padHeld += dt;
                if (d.padHeld >= static_cast<double>(d.padAutoHold) - 1e-5) d.EnterFreeRoam();   // tolerance: float key vs summed frame times
            }
        }
        else d.padHeld = 0.0;
    }
    if (in.toggleHero)
    {
        const float cur = HeroWindowOn();
        d.heroManual = cur > 0.5f ? 0 : 1;
        d.heroManualAt = d.liveTime;
        d.heroManualFrom = cur;
    }

    // Age: [ ] adjust in real time (works while paused); keep the sum inside 0..1.
    {
        const double ageT = d.sceneTime - (d.ageResetOnLoop ? d.loopStart : 0.0);
        const float base = std::clamp(d.ageStart + d.ageRate * static_cast<float>(ageT), 0.0f, 1.0f);
        d.ageUser = std::clamp(d.ageUser + in.ageDelta * kAgePerSecond * fdt, -base, 1.0f - base);
    }

    if (!d.paused)
    {
        d.sceneTime += dt;
        d.AdvanceShots();
    }

    if (d.freeRoam)
    {
        // Analog input is smoothed exponentially (time constant padSmoothTime) so the stick
        // feels like a fluid head rather than a twitchy cursor. Keyboard and mouse are immediate.
        const float a = d.padSmoothTime > 0.0f ? 1.0f - std::exp(-fdt / d.padSmoothTime) : 1.0f;
        auto smooth = [a](float& s, float target) { s += (std::clamp(target, -1.0f, 1.0f) - s) * a; };
        smooth(d.padMoveX, in.moveX);
        smooth(d.padMoveY, in.moveY);
        smooth(d.padRise, in.rise);
        smooth(d.padLookX, in.lookX);
        smooth(d.padLookY, in.lookY);

        const float lookRate = d.padLookDegPerS * kDeg * fdt;
        d.freeYaw += in.mouseDX * d.mouseDegPerPixel * kDeg + d.padLookX * lookRate;
        const float padPitch = d.padLookY * lookRate * d.padLookPitchScale * (d.padInvertY ? -1.0f : 1.0f);
        d.freePitch = std::clamp(d.freePitch - in.mouseDY * d.mouseDegPerPixel * kDeg + padPitch, -kPitchLimit, kPitchLimit);
        if (d.freeYaw > kPi) d.freeYaw -= 2.0f * kPi;
        if (d.freeYaw < -kPi) d.freeYaw += 2.0f * kPi;

        const float3 fwd{std::sin(d.freeYaw), 0.0f, std::cos(d.freeYaw)};
        const float3 right{std::cos(d.freeYaw), 0.0f, -std::sin(d.freeYaw)};
        const float f = float(in.forward) - float(in.back) + d.padMoveY;
        const float s = float(in.right) - float(in.left) + d.padMoveX;
        float3 move = Add(Mul(fwd, f), Mul(right, s));
        move.y = float(in.up) - float(in.down) + d.padRise;
        const float ml = Len(move);
        if (ml > 1.0f) move = Mul(move, 1.0f / ml);
        const float speed = d.freeSpeed * (in.fast ? 4.0f : 1.0f);
        d.freePos = Add(d.freePos, Mul(move, speed * fdt));
        d.freePos.y = std::max(d.freePos.y, 0.3f);
        d.freeFovNow += (d.freeFov - d.freeFovNow) * (1.0f - std::exp(-2.5f * fdt));
    }
}

void Director::Seek(int shotIndex, double shotTime) { impl->SeekTo(shotIndex, shotTime); }

CameraState Director::Camera() const
{
    const Impl& d = *impl;
    if (!d.freeRoam) return d.TimelineCamera();
    const float cp = std::cos(d.freePitch);
    const float3 dir{cp * std::sin(d.freeYaw), std::sin(d.freePitch), cp * std::cos(d.freeYaw)};
    CameraState c;
    c.pos = d.freePos;
    c.target = Add(d.freePos, Mul(dir, 10.0f));
    c.fovYDegrees = d.freeFovNow;
    return c;
}

float Director::SceneTime() const { return static_cast<float>(impl->sceneTime); }

float Director::Age() const
{
    const Impl& d = *impl;
    const double ageT = d.sceneTime - (d.ageResetOnLoop ? d.loopStart : 0.0);
    return std::clamp(d.ageStart + d.ageRate * static_cast<float>(ageT) + d.ageUser, 0.0f, 1.0f);
}

float4 Director::Flicker() const
{
    const Impl& d = *impl;
    // Free roam drops the shot's agitated channel: a whole block stuttering in sync reads as a glitch.
    const int ch = d.freeRoam ? -1 : d.shots[d.shot].flickerChannel;
    const double t = d.sceneTime;
    // w = 1: every stairwell tube follows x (the close-up stairwell shot); w = 0: only a few tired tubes do.
    return {sig::TubeFlicker(t, ch == 0), sig::SodiumHum(t, ch == 1), sig::TvFlicker(t), ch == 0 ? 1.0f : 0.0f};
}

float Director::HeroWindowOn() const
{
    const Impl& d = *impl;
    if (d.heroManual == 1) return sig::BulbOn(d.liveTime - d.heroManualAt);
    if (d.heroManual == 0) return sig::BulbOff(d.liveTime - d.heroManualAt, d.heroManualFrom);
    return d.ScriptedHero();
}

float Director::FogDensityScale() const
{
    const Impl& d = *impl;
    const DirectorShot& s = d.shots[d.shot];
    return Lerp(s.fogScale, s.fogScaleTo, d.ShotEase());
}

std::string Director::Status() const
{
    const Impl& d = *impl;
    char buf[256];
    std::snprintf(buf, sizeof(buf), "Stalwart | shot %d/%d %s t=%.1fs age=%.2f%s%s",
                  d.shot + 1, static_cast<int>(d.shots.size()), d.shots[d.shot].name.c_str(),
                  d.ShotTime(), Age(), d.paused ? " [paused]" : "", d.freeRoam ? " [free]" : "");
    return buf;
}

int Director::ShotCount() const { return static_cast<int>(impl->shots.size()); }

} // namespace sw

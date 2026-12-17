// padtest.cpp - the gamepad mapping (src/engine/pad_map.h) checked against the code it replaced. Engine track.
// Run through tools/run_tests.py; no controller needed.
//
//   1. legacy   the XInput mapping before the split (input_pad.cpp at c8b9be9, copied below as LegacyPad) and
//               PadStateFromXInput + PadMapper see the same frames: every stick value on both axes, every
//               trigger pair, all 65536 button words, random frame sequences with connects and disconnects.
//               Pass: identical booleans, |analog diff| <= 1e-6.
//   2. rules    dead-zone edges, square-gate saturation, no edges for buttons held at connect, one-update edges,
//               a disconnect clears the pad, ageDelta clamps.
#include "engine/pad_xinput.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <random>

namespace {
using namespace sw;

int failures = 0;
void Check(bool pass, const char* what)
{
    if (pass) return;
    if (++failures <= 20) std::printf("  FAIL: %s\n", what);
}

// ---- The legacy mapping, verbatim from src/engine/input_pad.cpp at c8b9be9 (XInputGetState replaced by a
// fed reading: nullopt = the slot does not answer). Only the slot scan timing is left out; it moved unchanged
// into pad_xinput.cpp.
class LegacyPad
{
public:
    void Poll(const std::optional<XINPUT_GAMEPAD>& reading)
    {
        pressed_ = 0;
        if (slot_ >= 0)
        {
            if (!reading)
            {
                slot_ = -1;
                buttons_ = 0;
                moveX_ = moveY_ = lookX_ = lookY_ = rise_ = 0.0f;
                return;
            }
        }
        else
        {
            if (!reading) return;
            slot_ = 0;
            buttons_ = reading->wButtons;  // buttons already held on connect do not fire edges
        }
        const XINPUT_GAMEPAD& g = *reading;
        pressed_ = static_cast<unsigned short>(g.wButtons & ~buttons_);
        buttons_ = g.wButtons;
        Stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, moveX_, moveY_);
        Stick(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, lookX_, lookY_);
        rise_ = Trigger(g.bRightTrigger) - Trigger(g.bLeftTrigger);
    }

    void Apply(InputState& in) const
    {
        in.padConnected = slot_ >= 0;
        if (slot_ < 0) return;
        in.moveX = moveX_;
        in.moveY = moveY_;
        in.lookX = lookX_;
        in.lookY = lookY_;
        in.rise = rise_;
        in.fast = in.fast || (buttons_ & XINPUT_GAMEPAD_LEFT_THUMB) != 0;
        in.toggleFreeRoam = in.toggleFreeRoam || (pressed_ & XINPUT_GAMEPAD_Y) != 0;
        in.nextShot = in.nextShot || (pressed_ & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
        in.prevShot = in.prevShot || (pressed_ & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
        in.togglePause = in.togglePause || (pressed_ & XINPUT_GAMEPAD_START) != 0;
        in.toggleHero = in.toggleHero || (pressed_ & XINPUT_GAMEPAD_X) != 0;
        float age = (buttons_ & XINPUT_GAMEPAD_DPAD_RIGHT ? 1.0f : 0.0f) - (buttons_ & XINPUT_GAMEPAD_DPAD_LEFT ? 1.0f : 0.0f);
        in.ageDelta = std::clamp(in.ageDelta + age, -1.0f, 1.0f);
    }

private:
    static void Stick(SHORT rawX, SHORT rawY, SHORT deadZone, float& outX, float& outY)
    {
        const float x = std::max(static_cast<float>(rawX), -32767.0f);
        const float y = std::max(static_cast<float>(rawY), -32767.0f);
        const float mag = std::sqrt(x * x + y * y);
        outX = outY = 0.0f;
        if (mag <= deadZone) return;
        float t = std::min((mag - deadZone) / (32767.0f - deadZone), 1.0f);
        t *= t;
        outX = x / mag * t;
        outY = y / mag * t;
    }

    static float Trigger(BYTE v)
    {
        if (v <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD) return 0.0f;
        return static_cast<float>(v - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) / (255.0f - XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
    }

    int slot_ = -1;
    unsigned short buttons_ = 0, pressed_ = 0;
    float moveX_ = 0, moveY_ = 0, lookX_ = 0, lookY_ = 0, rise_ = 0;
};

// ---- Comparison of two InputStates.
struct Diff
{
    double maxAnalog = 0;
    long long states = 0, boolMismatches = 0;

    void Add(const InputState& a, const InputState& b)
    {
        ++states;
        const float fa[] = {a.moveX, a.moveY, a.lookX, a.lookY, a.rise, a.ageDelta, a.mouseDX, a.mouseDY};
        const float fb[] = {b.moveX, b.moveY, b.lookX, b.lookY, b.rise, b.ageDelta, b.mouseDX, b.mouseDY};
        for (int i = 0; i < 8; ++i) maxAnalog = std::max(maxAnalog, static_cast<double>(std::fabs(fa[i] - fb[i])));
        const bool ba[] = {a.forward, a.back, a.left, a.right, a.up, a.down, a.fast, a.toggleFreeRoam,
                           a.nextShot, a.prevShot, a.togglePause, a.toggleHero, a.padConnected};
        const bool bb[] = {b.forward, b.back, b.left, b.right, b.up, b.down, b.fast, b.toggleFreeRoam,
                           b.nextShot, b.prevShot, b.togglePause, b.toggleHero, b.padConnected};
        for (int i = 0; i < 13; ++i) boolMismatches += ba[i] != bb[i];
    }
};

// A keyboard/mouse frame to merge into, so OR-ing and ageDelta clamping are exercised too.
InputState RandomKeyboard(std::mt19937& rng)
{
    InputState in;
    auto bit = [&] { return (rng() & 7) == 0; };
    in.forward = bit(); in.back = bit(); in.left = bit(); in.right = bit(); in.up = bit(); in.down = bit();
    in.fast = bit(); in.toggleFreeRoam = bit(); in.nextShot = bit(); in.prevShot = bit();
    in.togglePause = bit(); in.toggleHero = bit();
    in.ageDelta = static_cast<float>(static_cast<int>(rng() % 3) - 1);
    in.mouseDX = static_cast<float>(rng() % 200) - 100.0f;
    return in;
}

// Feeds one frame to the legacy and the new mapping and records how their InputStates differ.
struct Pair
{
    LegacyPad legacy;
    PadMapper mapper;

    void Frame(const std::optional<XINPUT_GAMEPAD>& g, const InputState& keyboard, Diff& d)
    {
        legacy.Poll(g);
        mapper.Update(g ? PadStateFromXInput(*g) : PadState{});
        InputState a = keyboard, b = keyboard;
        legacy.Apply(a);
        mapper.Apply(b);
        d.Add(a, b);
    }
};

XINPUT_GAMEPAD Pad(WORD buttons, SHORT lx, SHORT ly, SHORT rx, SHORT ry, BYTE lt, BYTE rt)
{
    XINPUT_GAMEPAD g = {};
    g.wButtons = buttons;
    g.sThumbLX = lx; g.sThumbLY = ly; g.sThumbRX = rx; g.sThumbRY = ry;
    g.bLeftTrigger = lt; g.bRightTrigger = rt;
    return g;
}

// ---- 1. legacy vs new
Diff CheckLegacy()
{
    Diff d;
    std::mt19937 rng(20261217);
    const InputState none;

    // Every stick value on one axis, with the other axis at values that hit the dead-zone edges.
    const int others[] = {-32768, -32767, -30000, -20000, -8690, -8689, -8688, -7850, -7849, -7848, -5000, -1,
                          0, 1, 5000, 7848, 7849, 7850, 8688, 8689, 8690, 16384, 23170, 23171, 30000, 32766, 32767};
    for (int other : others)
        for (int v = -32768; v <= 32767; ++v)
        {
            Pair p;
            const SHORT a = static_cast<SHORT>(v), b = static_cast<SHORT>(other);
            p.Frame(Pad(0, a, b, b, a, 0, 0), none, d);  // left (x sweeps), right (y sweeps)
            p.Frame(Pad(0, b, a, a, b, 0, 0), none, d);  // and the transpose
        }
    // Random stick pairs.
    for (int i = 0; i < 2000000; ++i)
    {
        Pair p;
        p.Frame(Pad(0, static_cast<SHORT>(rng()), static_cast<SHORT>(rng()), static_cast<SHORT>(rng()),
                    static_cast<SHORT>(rng()), 0, 0), none, d);
    }
    // Every trigger pair.
    for (int lt = 0; lt < 256; ++lt)
        for (int rt = 0; rt < 256; ++rt)
        {
            Pair p;
            p.Frame(Pad(0, 0, 0, 0, 0, static_cast<BYTE>(lt), static_cast<BYTE>(rt)), none, d);
        }
    // All 65536 button words (undefined bits included) as one connected sequence, then in random order with
    // random keyboard frames, connects and disconnects.
    {
        Pair p;
        p.Frame(Pad(0, 0, 0, 0, 0, 0, 0), none, d);
        for (int w = 0; w < 65536; ++w) p.Frame(Pad(static_cast<WORD>(w), 0, 0, 0, 0, 0, 0), RandomKeyboard(rng), d);
    }
    {
        Pair p;
        for (int i = 0; i < 500000; ++i)
        {
            std::optional<XINPUT_GAMEPAD> g;
            if (rng() % 50 != 0)
                g = Pad(static_cast<WORD>(rng()), static_cast<SHORT>(rng()), static_cast<SHORT>(rng()),
                        static_cast<SHORT>(rng()), static_cast<SHORT>(rng()), static_cast<BYTE>(rng()),
                        static_cast<BYTE>(rng()));
            p.Frame(g, RandomKeyboard(rng), d);
        }
    }
    return d;
}

// ---- 2. rules
void CheckRules()
{
    float x = 0, y = 0;
    PadStickCurve(kPadLeftStickDeadZone, 0, kPadLeftStickDeadZone, x, y);
    Check(x == 0 && y == 0, "a stick exactly on the dead zone is idle");
    PadStickCurve(1, 0, kPadLeftStickDeadZone, x, y);
    Check(x == 1 && y == 0, "full deflection gives 1");
    PadStickCurve(1, 1, kPadLeftStickDeadZone, x, y);
    Check(std::fabs(std::sqrt(x * x + y * y) - 1.0f) < 1e-6f && std::fabs(x - y) < 1e-7f,
          "a square-gate corner saturates at 1 and keeps its 45 degree direction");
    PadStickCurve(0, -0.5f, kPadRightStickDeadZone, x, y);
    Check(x == 0 && y < 0, "direction is kept (down stays down)");
    Check(PadTriggerCurve(kPadTriggerDeadZone) == 0 && PadTriggerCurve(1) == 1, "trigger dead zone and full pull");

    PadMapper m;
    InputState in;
    PadState s;
    s.connected = true;
    s.buttons = kPadY | kPadMenu | kPadLeftStick;
    m.Update(s);
    m.Apply(in);
    Check(in.padConnected && !in.toggleFreeRoam && !in.togglePause && in.fast,
          "buttons held at connect do not fire, held buttons still count");
    s.buttons = kPadLeftStick;
    m.Update(s);
    s.buttons = kPadLeftStick | kPadY;
    m.Update(s);
    in = {};
    m.Apply(in);
    Check(in.toggleFreeRoam, "a press after connect fires");
    m.Update(s);
    in = {};
    m.Apply(in);
    Check(!in.toggleFreeRoam, "an edge fires for exactly one update");
    m.Update(PadState{});
    in = {};
    in.moveX = 0.25f;
    m.Apply(in);
    Check(!in.padConnected && !in.fast && in.moveX == 0.25f,
          "a disconnect clears the pad and leaves keyboard input alone");

    s.buttons = kPadDPadRight;
    m.Update(s);
    in = {};
    in.ageDelta = 1;
    m.Apply(in);
    Check(in.ageDelta == 1, "ageDelta adds and clamps to 1");
}

} // namespace

int main()
{
    const auto t0 = std::chrono::steady_clock::now();

    const Diff legacy = CheckLegacy();
    std::printf("legacy vs new XInput mapping: %lld states, max |analog diff| %.3g, boolean mismatches %lld\n",
                legacy.states, legacy.maxAnalog, legacy.boolMismatches);
    Check(legacy.maxAnalog <= 1e-6, "legacy vs new: analog within 1e-6");
    Check(legacy.boolMismatches == 0, "legacy vs new: identical buttons");

    CheckRules();

    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (failures)
    {
        std::printf("padtest: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("padtest: OK, %lld states compared in %.1f s\n", legacy.states, s);
    return 0;
}

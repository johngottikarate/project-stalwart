// pad_map.h - platform-neutral gamepad snapshot and its mapping to sw::InputState.
//
// A back end (pad_xinput.cpp on win32, pad_gameinput.cpp on the GDK targets) only translates its native
// reading into a PadState. Everything a player can feel lives here, once: dead zones, the response curve,
// edge detection, the button mapping and the merge with keyboard/mouse. So two back ends cannot drift apart.
//
// Header-only and free of Windows headers on purpose: tools/padtest.cpp checks it without the engine.
#pragma once
#include "interfaces.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sw {

// Stalwart's own button bits. The back ends translate to these; no native bit value leaks past them.
enum PadButton : uint32_t
{
    kPadA = 1u << 0,
    kPadB = 1u << 1,
    kPadX = 1u << 2,
    kPadY = 1u << 3,
    kPadLeftShoulder = 1u << 4,
    kPadRightShoulder = 1u << 5,
    kPadMenu = 1u << 6,  // XInput: Start
    kPadView = 1u << 7,  // XInput: Back
    kPadLeftStick = 1u << 8,
    kPadRightStick = 1u << 9,
    kPadDPadUp = 1u << 10,
    kPadDPadDown = 1u << 11,
    kPadDPadLeft = 1u << 12,
    kPadDPadRight = 1u << 13,
};

// One reading of one pad, in GameInput's native units (that format is the one the console keeps):
// sticks -1..1 with right and up positive, triggers 0..1. No dead zone applied yet.
struct PadState
{
    bool connected = false;
    uint32_t buttons = 0;  // PadButton bits
    float leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    float leftTrigger = 0, rightTrigger = 0;
};

// Dead zones: XInput's documented defaults (XINPUT_GAMEPAD_LEFT/RIGHT_THUMB_DEADZONE = 7849 / 8689 of 32767,
// XINPUT_GAMEPAD_TRIGGER_THRESHOLD = 30 of 255), expressed in normalized units so GameInput gets the same feel.
// GameInput applies no dead zone of its own.
inline constexpr float kPadLeftStickDeadZone = 7849.0f / 32767.0f;
inline constexpr float kPadRightStickDeadZone = 8689.0f / 32767.0f;
inline constexpr float kPadTriggerDeadZone = 30.0f / 255.0f;

// Radial dead zone, remainder rescaled to 0..1 (no jump at the edge), direction kept, squared magnitude
// for fine aiming near the centre. Input outside the unit circle (square-gate pads) saturates at 1.
inline void PadStickCurve(float x, float y, float deadZone, float& outX, float& outY)
{
    x = std::clamp(x, -1.0f, 1.0f);
    y = std::clamp(y, -1.0f, 1.0f);
    const float mag = std::sqrt(x * x + y * y);
    outX = outY = 0.0f;
    if (mag <= deadZone) return;
    float t = std::min((mag - deadZone) / (1.0f - deadZone), 1.0f);
    t *= t;
    outX = x / mag * t;
    outY = y / mag * t;
}

inline float PadTriggerCurve(float v)
{
    if (v <= kPadTriggerDeadZone) return 0.0f;
    return std::min((v - kPadTriggerDeadZone) / (1.0f - kPadTriggerDeadZone), 1.0f);
}

// Turns successive PadStates into InputState fields. Buttons already held when a pad connects do not fire
// edges; a disconnect clears everything.
class PadMapper
{
public:
    void Update(const PadState& s)
    {
        pressed_ = 0;
        if (!s.connected)
        {
            *this = PadMapper{};
            return;
        }
        if (!connected_)
        {
            connected_ = true;
            held_ = s.buttons;  // no edges for buttons held at connect
        }
        pressed_ = s.buttons & ~held_;
        held_ = s.buttons;
        PadStickCurve(s.leftX, s.leftY, kPadLeftStickDeadZone, moveX_, moveY_);
        PadStickCurve(s.rightX, s.rightY, kPadRightStickDeadZone, lookX_, lookY_);
        rise_ = PadTriggerCurve(s.rightTrigger) - PadTriggerCurve(s.leftTrigger);
    }

    // Merges into keyboard/mouse input: analog fields are set, held buttons OR in, edge-triggered buttons
    // fire for exactly one Update after the press, ageDelta adds and clamps.
    void Apply(InputState& in) const
    {
        in.padConnected = connected_;
        if (!connected_) return;
        in.moveX = moveX_;
        in.moveY = moveY_;
        in.lookX = lookX_;
        in.lookY = lookY_;
        in.rise = rise_;
        in.fast = in.fast || (held_ & kPadLeftStick) != 0;
        in.toggleFreeRoam = in.toggleFreeRoam || (pressed_ & kPadY) != 0;
        in.nextShot = in.nextShot || (pressed_ & kPadRightShoulder) != 0;
        in.prevShot = in.prevShot || (pressed_ & kPadLeftShoulder) != 0;
        in.togglePause = in.togglePause || (pressed_ & kPadMenu) != 0;
        in.toggleHero = in.toggleHero || (pressed_ & kPadX) != 0;
        const float age = ((held_ & kPadDPadRight) ? 1.0f : 0.0f) - ((held_ & kPadDPadLeft) ? 1.0f : 0.0f);
        in.ageDelta = std::clamp(in.ageDelta + age, -1.0f, 1.0f);
    }

    bool Connected() const { return connected_; }

private:
    bool connected_ = false;
    uint32_t held_ = 0, pressed_ = 0;
    float moveX_ = 0, moveY_ = 0, lookX_ = 0, lookY_ = 0, rise_ = 0;
};

} // namespace sw

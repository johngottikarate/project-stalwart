// input_pad.cpp - XInput polling, dead zones and button mapping.
#include "input_pad.h"
#include "common.h"
#include <Xinput.h>
#include <algorithm>
#include <cmath>

namespace sw {

namespace {

const double kRescanSeconds = 2.0;

// Radial dead zone, remainder rescaled to 0..1 (no jump at the edge), direction kept,
// squared magnitude for fine control near the centre.
void Stick(SHORT rawX, SHORT rawY, SHORT deadZone, float& outX, float& outY)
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

float Trigger(BYTE v)
{
    if (v <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD) return 0.0f;
    return static_cast<float>(v - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) / (255.0f - XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
}

} // namespace

void Gamepad::Poll(double now)
{
    pressed_ = 0;
    XINPUT_STATE st = {};
    if (slot_ >= 0)
    {
        if (XInputGetState(static_cast<DWORD>(slot_), &st) != ERROR_SUCCESS)
        {
            Log("gamepad %d disconnected", slot_);
            slot_ = -1;
            buttons_ = 0;
            moveX_ = moveY_ = lookX_ = lookY_ = rise_ = 0.0f;
            nextScan_ = now + kRescanSeconds;
            return;
        }
    }
    else
    {
        if (now < nextScan_) return;
        nextScan_ = now + kRescanSeconds;
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
        {
            if (XInputGetState(i, &st) == ERROR_SUCCESS)
            {
                slot_ = static_cast<int>(i);
                buttons_ = st.Gamepad.wButtons;  // buttons already held on connect do not fire edges
                Log("gamepad connected on XInput slot %d", slot_);
                break;
            }
        }
        if (slot_ < 0) return;
    }

    const XINPUT_GAMEPAD& g = st.Gamepad;
    pressed_ = static_cast<unsigned short>(g.wButtons & ~buttons_);
    buttons_ = g.wButtons;
    Stick(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, moveX_, moveY_);
    Stick(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, lookX_, lookY_);
    rise_ = Trigger(g.bRightTrigger) - Trigger(g.bLeftTrigger);
}

void Gamepad::Apply(InputState& in) const
{
    in.padConnected = Connected();
    if (!Connected()) return;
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

} // namespace sw

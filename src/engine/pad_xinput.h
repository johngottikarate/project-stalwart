// pad_xinput.h - XInput reading -> PadState (win32 back end). Pure translation, no XInput calls, so a test
// can run it without a controller or xinput.lib.
#pragma once
#include "pad_map.h"
#include <windows.h>
#include <Xinput.h>

namespace sw {

inline PadState PadStateFromXInput(const XINPUT_GAMEPAD& g)
{
    struct Bit { WORD native; uint32_t pad; };
    static constexpr Bit kBits[] = {
        {XINPUT_GAMEPAD_A, kPadA},
        {XINPUT_GAMEPAD_B, kPadB},
        {XINPUT_GAMEPAD_X, kPadX},
        {XINPUT_GAMEPAD_Y, kPadY},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, kPadLeftShoulder},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, kPadRightShoulder},
        {XINPUT_GAMEPAD_START, kPadMenu},
        {XINPUT_GAMEPAD_BACK, kPadView},
        {XINPUT_GAMEPAD_LEFT_THUMB, kPadLeftStick},
        {XINPUT_GAMEPAD_RIGHT_THUMB, kPadRightStick},
        {XINPUT_GAMEPAD_DPAD_UP, kPadDPadUp},
        {XINPUT_GAMEPAD_DPAD_DOWN, kPadDPadDown},
        {XINPUT_GAMEPAD_DPAD_LEFT, kPadDPadLeft},
        {XINPUT_GAMEPAD_DPAD_RIGHT, kPadDPadRight},
    };
    // -32768 maps to -1 like -32767, so the axis is symmetric.
    auto axis = [](SHORT v) { return std::max(static_cast<float>(v), -32767.0f) / 32767.0f; };

    PadState s;
    s.connected = true;
    for (const Bit& b : kBits)
        if (g.wButtons & b.native) s.buttons |= b.pad;
    s.leftX = axis(g.sThumbLX);
    s.leftY = axis(g.sThumbLY);
    s.rightX = axis(g.sThumbRX);
    s.rightY = axis(g.sThumbRY);
    s.leftTrigger = g.bLeftTrigger / 255.0f;
    s.rightTrigger = g.bRightTrigger / 255.0f;
    return s;
}

} // namespace sw

// pad_gameinput.h - GameInput gamepad reading -> PadState (GDK back end). Pure translation, no GameInput
// calls, so a test can run it without a controller or gameinput.lib. Written against the v0 GameInput.h
// that ships in both the Windows SDK (10.0.26100) and the GDK, so it compiles before the GDK is installed.
#pragma once
#include "pad_map.h"
#include <windows.h>
#include <GameInput.h>

namespace sw {

inline PadState PadStateFromGameInput(const GameInputGamepadState& g)
{
    struct Bit { uint32_t native; uint32_t pad; };
    static constexpr Bit kBits[] = {
        {GameInputGamepadA, kPadA},
        {GameInputGamepadB, kPadB},
        {GameInputGamepadX, kPadX},
        {GameInputGamepadY, kPadY},
        {GameInputGamepadLeftShoulder, kPadLeftShoulder},
        {GameInputGamepadRightShoulder, kPadRightShoulder},
        {GameInputGamepadMenu, kPadMenu},
        {GameInputGamepadView, kPadView},
        {GameInputGamepadLeftThumbstick, kPadLeftStick},
        {GameInputGamepadRightThumbstick, kPadRightStick},
        {GameInputGamepadDPadUp, kPadDPadUp},
        {GameInputGamepadDPadDown, kPadDPadDown},
        {GameInputGamepadDPadLeft, kPadDPadLeft},
        {GameInputGamepadDPadRight, kPadDPadRight},
    };

    PadState s;
    s.connected = true;
    for (const Bit& b : kBits)
        if (static_cast<uint32_t>(g.buttons) & b.native) s.buttons |= b.pad;
    s.leftX = g.leftThumbstickX;  // already -1..1, right and up positive, like XInput
    s.leftY = g.leftThumbstickY;
    s.rightX = g.rightThumbstickX;
    s.rightY = g.rightThumbstickY;
    s.leftTrigger = g.leftTrigger;  // already 0..1
    s.rightTrigger = g.rightTrigger;
    return s;
}

} // namespace sw

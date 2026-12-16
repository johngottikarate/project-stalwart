// input_pad.h - Xbox controller input (XInput today; a console port swaps this file for
// GameInput). No XInput types leak out of this header.
#pragma once
#include "interfaces.h"

namespace sw {

class Gamepad
{
public:
    // Polls the first connected pad. Disconnected slots are rescanned only every ~2 s,
    // because XInputGetState on an empty slot can stall.
    void Poll(double nowSeconds);

    // Merges the pad into keyboard/mouse input: analog fields are set, held buttons OR in,
    // edge-triggered buttons fire for exactly one Poll after the press, ageDelta adds and clamps.
    void Apply(InputState& in) const;

    bool Connected() const { return slot_ >= 0; }

private:
    int slot_ = -1;              // XInput user index, -1 = none
    double nextScan_ = 0.0;
    unsigned short buttons_ = 0, pressed_ = 0;
    float moveX_ = 0, moveY_ = 0, lookX_ = 0, lookY_ = 0, rise_ = 0;
};

} // namespace sw

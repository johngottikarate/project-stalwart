// input_pad.h - the game controller, whatever API reads it.
//
// Gamepad = one platform back end (PadReader) + the shared mapping (PadMapper, pad_map.h). CMake compiles
// exactly one PadReader: pad_xinput.cpp for STALWART_PLATFORM=win32, pad_gameinput.cpp for the GDK targets
// (src/engine/platform.cmake). No XInput or GameInput type appears outside those files and their headers.
#pragma once
#include "pad_map.h"
#include <memory>

namespace sw {

// Reads the pad the player is using. Defined once per back end.
class PadReader
{
public:
    PadReader();
    ~PadReader();
    PadReader(const PadReader&) = delete;
    PadReader& operator=(const PadReader&) = delete;

    PadState Read(double nowSeconds);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class Gamepad
{
public:
    // Reads the pad once per frame and updates edges and curves.
    void Poll(double nowSeconds) { map_.Update(reader_.Read(nowSeconds)); }

    // Merges the pad into keyboard/mouse input (see PadMapper::Apply).
    void Apply(InputState& in) const { map_.Apply(in); }

    bool Connected() const { return map_.Connected(); }

private:
    PadReader reader_;
    PadMapper map_;
};

} // namespace sw

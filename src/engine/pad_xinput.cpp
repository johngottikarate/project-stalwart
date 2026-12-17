// pad_xinput.cpp - PadReader on XInput (STALWART_PLATFORM=win32). Polls the first connected pad.
#include "input_pad.h"
#include "common.h"
#include "pad_xinput.h"

namespace sw {

namespace {
// XInputGetState on an empty slot can stall, so disconnected slots are rescanned only this often.
const double kRescanSeconds = 2.0;
} // namespace

struct PadReader::Impl
{
    int slot = -1;  // XInput user index, -1 = none
    double nextScan = 0.0;
};

PadReader::PadReader() : impl_(std::make_unique<Impl>()) {}
PadReader::~PadReader() = default;

PadState PadReader::Read(double now)
{
    Impl& m = *impl_;
    XINPUT_STATE st = {};
    if (m.slot >= 0)
    {
        if (XInputGetState(static_cast<DWORD>(m.slot), &st) != ERROR_SUCCESS)
        {
            Log("gamepad %d disconnected", m.slot);
            m.slot = -1;
            m.nextScan = now + kRescanSeconds;
            return {};
        }
    }
    else
    {
        if (now < m.nextScan) return {};
        m.nextScan = now + kRescanSeconds;
        for (DWORD i = 0; i < XUSER_MAX_COUNT && m.slot < 0; ++i)
        {
            if (XInputGetState(i, &st) == ERROR_SUCCESS)
            {
                m.slot = static_cast<int>(i);
                Log("gamepad connected on XInput slot %d", m.slot);
            }
        }
        if (m.slot < 0) return {};
    }
    return PadStateFromXInput(st.Gamepad);
}

} // namespace sw

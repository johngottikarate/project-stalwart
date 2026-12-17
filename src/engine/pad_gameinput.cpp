// pad_gameinput.cpp - PadReader on GameInput (STALWART_PLATFORM=gdk_desktop / gdk_xbox).
//
// GameInput is input-centric: GetCurrentReading(Gamepad, nullptr) returns the newest reading from any pad,
// so there is no slot scan. The reader locks onto the first pad that produces a reading (the one the
// player is holding) and lets go when that pad stops answering, exactly like the XInput reader's slot.
#include "input_pad.h"
#include "common.h"
#include "pad_gameinput.h"

namespace sw {

struct PadReader::Impl
{
    ComPtr<IGameInput> input;
    ComPtr<IGameInputDevice> device;  // the pad we are locked onto, null = any
    bool failed = false;              // GameInputCreate failed: behave as "no pad", as XInput does
};

PadReader::PadReader() : impl_(std::make_unique<Impl>()) {}
PadReader::~PadReader() = default;

PadState PadReader::Read(double)
{
    Impl& m = *impl_;
    if (!m.input)
    {
        if (m.failed) return {};
        const HRESULT hr = GameInputCreate(&m.input);
        if (FAILED(hr))
        {
            m.failed = true;
            Log("GameInput unavailable (%s); running without a controller", HrText(hr).c_str());
            return {};
        }
    }

    ComPtr<IGameInputReading> reading;
    if (FAILED(m.input->GetCurrentReading(GameInputKindGamepad, m.device.Get(), &reading)))
    {
        if (m.device)
        {
            Log("gamepad disconnected (GameInput)");
            m.device.Reset();
        }
        return {};
    }
    if (!m.device)
    {
        reading->GetDevice(&m.device);
        const GameInputDeviceInfo* info = m.device->GetDeviceInfo();
        Log("gamepad connected (GameInput, VID %04X PID %04X)", info->vendorId, info->productId);
    }
    GameInputGamepadState g = {};
    if (!reading->GetGamepadState(&g)) return {};
    return PadStateFromGameInput(g);
}

} // namespace sw

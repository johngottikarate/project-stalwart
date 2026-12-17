// window.h - Win32 window and keyboard/mouse -> sw::InputState.
#pragma once
#include "common.h"
#include "interfaces.h"

namespace sw {

class Window
{
public:
    // Creates a window whose client area is width x height. Hidden windows are never shown.
    void Create(const std::wstring& title, uint32_t width, uint32_t height, bool visible);
    void Destroy();

    // Pumps pending messages. Returns false once the window was closed or Esc was pressed.
    bool PumpMessages();

    // Builds the InputState for this frame. Edge-triggered flags and mouse deltas are
    // consumed (reset) by this call, so each edge is seen by exactly one frame.
    InputState TakeInput();

    void SetTitle(const std::wstring& title);
    HWND Handle() const { return hwnd_; }
    uint32_t ClientWidth() const { return width_; }
    uint32_t ClientHeight() const { return height_; }
    bool Minimized() const { return minimized_; }

    // True once after the client area changed size.
    bool TakeResized();

private:
    static LRESULT CALLBACK StaticProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Proc(HWND, UINT, WPARAM, LPARAM);
    void OnKey(WPARAM vk, bool down, bool repeat);
    void ToggleFullscreen();

    HWND hwnd_ = nullptr;
    uint32_t width_ = 0, height_ = 0;
    bool minimized_ = false;
    bool resized_ = false;
    bool quit_ = false;
    bool fullscreen_ = false;
    LONG_PTR windowedStyle_ = 0;
    WINDOWPLACEMENT windowedPlacement_{};

    bool keys_[256] = {};
    bool rightHeld_ = false;
    POINT lastMouse_ = {};
    float mouseDX_ = 0, mouseDY_ = 0;
    bool edgeFreeRoam_ = false, edgeNext_ = false, edgePrev_ = false, edgePause_ = false, edgeHero_ = false;
};

} // namespace sw

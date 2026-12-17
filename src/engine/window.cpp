// window.cpp - Win32 window class, message pump and input mapping.
#include "window.h"
#include <windowsx.h>

namespace sw {

namespace {
const wchar_t* kClassName = L"StalwartWindow";
}

void Window::Create(const std::wstring& title, uint32_t width, uint32_t height, bool visible)
{
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::StaticProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);  // may already be registered; CreateWindow reports real failures

    const DWORD style = WS_OVERLAPPEDWINDOW;
    RECT r = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    AdjustWindowRect(&r, style, FALSE);
    width_ = width;
    height_ = height;
    hwnd_ = CreateWindowExW(0, kClassName, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, this);
    if (!hwnd_) Fail("CreateWindowEx failed: " + HrText(HRESULT_FROM_WIN32(GetLastError())));
    if (visible)
    {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);
    }
    // Hidden windows keep the requested size even if it exceeds the desktop.
    resized_ = false;
}

void Window::Destroy()
{
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
}

bool Window::PumpMessages()
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT) quit_ = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return !quit_;
}

void Window::SetTitle(const std::wstring& title)
{
    if (hwnd_) SetWindowTextW(hwnd_, title.c_str());
}

bool Window::TakeResized()
{
    bool r = resized_;
    resized_ = false;
    return r;
}

void Window::ToggleFullscreen()
{
    if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return;
    constexpr UINT frame = SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;
    if (!fullscreen_)
    {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        windowedPlacement_.length = sizeof(windowedPlacement_);
        if (!GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor) ||
            !GetWindowPlacement(hwnd_, &windowedPlacement_))
            return;

        windowedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE) & ~static_cast<LONG_PTR>(WS_MAXIMIZE);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, windowedStyle_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        const RECT& r = monitor.rcMonitor;
        if (SetWindowPos(hwnd_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, frame))
        {
            fullscreen_ = true;
            return;
        }
    }

    SetWindowLongPtrW(hwnd_, GWL_STYLE, windowedStyle_);
    SetWindowPlacement(hwnd_, &windowedPlacement_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, frame | SWP_NOMOVE | SWP_NOSIZE);
    fullscreen_ = false;
}

InputState Window::TakeInput()
{
    InputState in;
    in.forward = keys_['W'];
    in.back = keys_['S'];
    in.left = keys_['A'];
    in.right = keys_['D'];
    in.up = keys_['E'];
    in.down = keys_['Q'];
    in.fast = keys_[VK_SHIFT];
    in.mouseDX = rightHeld_ ? mouseDX_ : 0.0f;
    in.mouseDY = rightHeld_ ? mouseDY_ : 0.0f;
    in.toggleFreeRoam = edgeFreeRoam_;
    in.nextShot = edgeNext_;
    in.prevShot = edgePrev_;
    in.togglePause = edgePause_;
    in.toggleHero = edgeHero_;
    in.ageDelta = (keys_[VK_OEM_6] ? 1.0f : 0.0f) - (keys_[VK_OEM_4] ? 1.0f : 0.0f);  // ] and [
    mouseDX_ = mouseDY_ = 0.0f;
    edgeFreeRoam_ = edgeNext_ = edgePrev_ = edgePause_ = edgeHero_ = false;
    return in;
}

void Window::OnKey(WPARAM vk, bool down, bool repeat)
{
    if (vk < 256) keys_[vk] = down;
    if (!down || repeat) return;
    switch (vk)
    {
    case 'F': edgeFreeRoam_ = true; break;
    case 'N': edgeNext_ = true; break;
    case 'B': edgePrev_ = true; break;
    case VK_SPACE: edgePause_ = true; break;
    case 'H': edgeHero_ = true; break;
    case VK_F11: ToggleFullscreen(); break;
    case VK_ESCAPE: PostMessageW(hwnd_, WM_CLOSE, 0, 0); break;
    default: break;
    }
}

LRESULT CALLBACK Window::StaticProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Window* self = nullptr;
    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    else
    {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->Proc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_SIZE:
    {
        minimized_ = wp == SIZE_MINIMIZED;
        uint32_t w = LOWORD(lp), h = HIWORD(lp);
        if (!minimized_ && w > 0 && h > 0 && (w != width_ || h != height_))
        {
            width_ = w;
            height_ = h;
            resized_ = true;
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        OnKey(wp, true, (lp & (1 << 30)) != 0);
        if (msg == WM_SYSKEYDOWN && wp != VK_F4) return 0;  // swallow Alt menus, keep Alt+F4
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        OnKey(wp, false, false);
        if (msg == WM_SYSKEYUP) return 0;
        break;
    case WM_KILLFOCUS:
        for (bool& k : keys_) k = false;
        if (rightHeld_) ReleaseCapture();
        rightHeld_ = false;
        break;
    case WM_RBUTTONDOWN:
        rightHeld_ = true;
        lastMouse_ = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SetCapture(hwnd);
        return 0;
    case WM_RBUTTONUP:
        rightHeld_ = false;
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        rightHeld_ = false;
        break;
    case WM_MOUSEMOVE:
        if (rightHeld_)
        {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            mouseDX_ += static_cast<float>(p.x - lastMouse_.x);
            mouseDY_ += static_cast<float>(p.y - lastMouse_.y);
            lastMouse_ = p;
        }
        return 0;
    case WM_CLOSE:
        quit_ = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        hwnd_ = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace sw

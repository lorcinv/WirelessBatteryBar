#include "TooltipWindow.h"

namespace wbb {
namespace { constexpr wchar_t TooltipClass[] = L"WirelessBatteryBar.Tooltip"; }
TooltipWindow::TooltipWindow(HINSTANCE instance) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance; wc.lpfnWndProc = procedure; wc.lpszClassName = TooltipClass;
    RegisterClassExW(&wc);
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        TooltipClass, L"电量提示", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, this);
}
TooltipWindow::~TooltipWindow() { if (window_) DestroyWindow(window_); }
void TooltipWindow::hide() {
    if (window_) { KillTimer(window_, 1); KillTimer(window_, 2); ShowWindow(window_, SW_HIDE); }
    text_.clear(); owner_ = nullptr;
}
void TooltipWindow::track(HWND owner, std::wstring text, RECT anchor, Theme theme) {
    if (!window_) return;
    if (text.empty()) { hide(); return; }
    if (owner_ == owner && text_ == text && theme_ == theme && EqualRect(&anchor, &anchor_)) return;
    hide(); owner_ = owner; text_ = std::move(text); anchor_ = anchor; theme_ = theme;
    SetTimer(window_, 1, 240, nullptr);
}
void TooltipWindow::show() {
    if (!IsWindowVisible(owner_) || text_.empty()) { hide(); return; }
    POINT cursor{}; GetCursorPos(&cursor);
    RECT ownerRect{}; GetWindowRect(owner_, &ownerRect);
    if (!PtInRect(&ownerRect, cursor) || !PtInRect(&anchor_, cursor)) { hide(); return; }
    const UINT dpi = GetDpiForWindow(owner_);
    const float scale = static_cast<float>(dpi ? dpi : 96) / 96;
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int width = std::min(static_cast<int>((renderer_.textWidth(text_, 12) + 36) * scale + 1),
        static_cast<int>(monitor.rcWork.right - monitor.rcWork.left - 16));
    const int height = static_cast<int>(42 * scale);
    if (!surface_.resize(width, height) || !renderer_.tooltip(surface_, dpi ? dpi : 96, text_, theme_)) return;
    const int left = monitor.rcWork.left + 4, top = monitor.rcWork.top + 4;
    destination_.x = std::clamp(static_cast<int>(anchor_.left), left, std::max(left, static_cast<int>(monitor.rcWork.right) - width - 4));
    destination_.y = anchor_.top - height - static_cast<int>(5 * scale);
    if (destination_.y < top) destination_.y = anchor_.bottom + static_cast<int>(5 * scale);
    destination_.y = std::clamp(static_cast<int>(destination_.y), top, std::max(top, static_cast<int>(monitor.rcWork.bottom) - height - 4));
    fadeStart_ = GetTickCount64(); submit(32);
    SetWindowPos(window_, HWND_TOPMOST, destination_.x, destination_.y, surface_.width, surface_.height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(window_, 2, 16, nullptr);
}
void TooltipWindow::submit(BYTE opacity) {
    POINT source{}; SIZE size{surface_.width, surface_.height};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
    UpdateLayeredWindow(window_, nullptr, &destination_, &size, surface_.dc, &source, 0, &blend, ULW_ALPHA);
}
LRESULT CALLBACK TooltipWindow::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA,
        reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    const auto self = reinterpret_cast<TooltipWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        if (msg == WM_TIMER && w == 1) { KillTimer(hwnd, 1); self->show(); return 0; }
        if (msg == WM_TIMER && w == 2) {
            const auto elapsed = GetTickCount64() - self->fadeStart_;
            self->submit(static_cast<BYTE>(std::min<ULONGLONG>(255, 32 + elapsed * 223 / 80)));
            if (elapsed >= 80) KillTimer(hwnd, 2);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
}

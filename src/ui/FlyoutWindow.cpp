#include "FlyoutWindow.h"
#include "ThemeColors.h"
#include <dwmapi.h>
#include <windowsx.h>

namespace wbb {
namespace {
constexpr int AliasDialog = 102, AliasEdit = 1001;
constexpr wchar_t ClassName[] = L"WirelessBatteryBar.Flyout";
struct AliasData { std::wstring name, alias; };
// WCA_ACCENT_POLICY is dynamically resolved; the documented DWM backdrop is fallback only.
struct AccentPolicy { int state, flags; DWORD gradientColor; int animation; };
struct CompositionAttributeData { int attribute; void* data; SIZE_T size; };
using SetCompositionAttribute = BOOL(WINAPI*)(HWND, CompositionAttributeData*);
INT_PTR CALLBACK aliasProcedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    auto* data = reinterpret_cast<AliasData*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        data = reinterpret_cast<AliasData*>(l);
        SetWindowLongPtrW(hwnd, DWLP_USER, l);
        SetDlgItemTextW(hwnd, 1002, data->name.c_str());
        SetDlgItemTextW(hwnd, AliasEdit, data->alias.c_str());
        SendDlgItemMessageW(hwnd, AliasEdit, EM_SETLIMITTEXT, 96, 0);
        SendDlgItemMessageW(hwnd, AliasEdit, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(hwnd, AliasEdit));
        return FALSE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(w) == IDOK && data) {
            wchar_t text[97]{};
            GetDlgItemTextW(hwnd, AliasEdit, text, static_cast<int>(std::size(text)));
            data->alias = text;
            const auto first = data->alias.find_first_not_of(L" \t");
            if (first == std::wstring::npos) data->alias.clear();
            else data->alias = data->alias.substr(first, data->alias.find_last_not_of(L" \t") - first + 1);
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
    }
    return FALSE;
}
}
FlyoutWindow::FlyoutWindow(HINSTANCE instance, HWND owner, std::function<void(const Hit&)> action,
                           const std::vector<DeviceState>& devices, const Config& config)
    : instance_(instance), owner_(owner), tip_(instance), action_(std::move(action)), devices_(devices), config_(config) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance_;
    wc.lpfnWndProc = procedure;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = ClassName;
    RegisterClassExW(&wc);
}
FlyoutWindow::~FlyoutWindow() { close(); }
void FlyoutWindow::toggle(RECT anchor) {
    if (window_) { close(); return; }
    if (GetTickCount64() - closedAt_ < 320) return;
    anchor_ = anchor;
    settings_ = false; scroll_ = 0; focus_ = -1; hoverX_ = -1; hoverY_ = -1;
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, ClassName, L"无线设备电量", WS_POPUP,
                              anchor.left, anchor.top, 1, 1, owner_, nullptr, instance_, this);
    if (!window_) return;
    dpi_ = GetDpiForWindow(window_);
    if (!dpi_) dpi_ = 96;
    applyBackdrop(darkTheme(config_.theme));
    position();
    if (!window_) return;
    ShowWindow(window_, SW_SHOWNORMAL);
    SetForegroundWindow(window_);
    if (window_ && GetForegroundWindow() == window_) { SetActiveWindow(window_); SetFocus(window_); }
    else close(); // Never leave an inactive flyout behind an application.
    if (window_ && refreshing_) SetTimer(window_, 2, 16, nullptr);
}
void FlyoutWindow::close() {
    if (window_) DestroyWindow(window_);
}
void FlyoutWindow::toggleSettings() {
    settings_ = !settings_;
    focus_ = -1;
    update();
    if (settings_) scroll(Renderer::flyoutHeight({devices_, config_, true}) - height_);
}
void FlyoutWindow::update() {
    if (!window_) return;
    applyBackdrop(darkTheme(config_.theme));
    if (!position()) RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}
void FlyoutWindow::foregroundChanged(HWND foreground) {
    if (window_ && !editing_ && foreground != window_ && !IsChild(window_, foreground)) close();
}
void FlyoutWindow::setRefreshing(bool value) {
    if (value) { refreshStarted_ = GetTickCount64(); refreshedUntil_ = 0; }
    else if (refreshing_) refreshedUntil_ = GetTickCount64() + 1400;
    refreshing_ = value;
    if (window_) {
        if (value) SetTimer(window_, 2, 16, nullptr);
        else {
            KillTimer(window_, 2);
            if (refreshedUntil_) SetTimer(window_, 3, 1400, nullptr);
        }
    }
    update();
}
void FlyoutWindow::applyBackdrop(bool dark) {
    if (appliedThemeDark_ == dark) return;
    ++backdropApplications_;
    const BOOL immersiveDark = dark;
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    const COLORREF border = dark ? 0x004E413A : 0x00E6DED8;
    const DWM_SYSTEMBACKDROP_TYPE none = DWMSBT_NONE;
    const MARGINS margins{-1, -1, -1, -1};
    DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersiveDark, sizeof(immersiveDark));
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    DwmSetWindowAttribute(window_, DWMWA_BORDER_COLOR, &border, sizeof(border));
    DwmSetWindowAttribute(window_, DWMWA_SYSTEMBACKDROP_TYPE, &none, sizeof(none));
    DwmExtendFrameIntoClientArea(window_, &margins);
    static const auto composition = reinterpret_cast<SetCompositionAttribute>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    // GradientColor uses 0xAABBGGRR: cool milky Win11 frost #F4F6FA (light) / cool dark slate #1E222B (dark).
    AccentPolicy accent{4, 2, dark ? 0xCC2B221Eu : 0xCCFAF6F4u, 0};
    CompositionAttributeData data{19, &accent, sizeof(accent)};
    if (!composition || !composition(window_, &data)) {
        // Clear any previous accent before enabling the mutually exclusive fallback.
        accent.state = 0;
        if (composition) composition(window_, &data);
        const DWM_SYSTEMBACKDROP_TYPE fallback = DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(window_, DWMWA_SYSTEMBACKDROP_TYPE, &fallback, sizeof(fallback));
    }
    appliedThemeDark_ = dark;
}
bool FlyoutWindow::position() {
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const auto dp = [&](int v) { return MulDiv(v, static_cast<int>(dpi_), 96); };
    const int m = dp(8);
    const int w = dp(Renderer::FlyoutWidth);
    const int gap = dp(10);
    const int bottom = anchor_.top > (work.top + work.bottom) / 2
        ? std::min(static_cast<int>(work.bottom), static_cast<int>(anchor_.top)) - gap : work.bottom - m;
    const auto max = static_cast<float>(std::max(dp(90), bottom - static_cast<int>(work.top) - m)) * 96 / static_cast<float>(dpi_);
    FlyoutView view{devices_, config_, settings_};
    height_ = Renderer::flyoutHeight(view, max);
    scroll_ = std::clamp(scroll_, 0.f, std::max(0.f, Renderer::flyoutHeight(view) - height_));
    const int h = dp(static_cast<int>(height_));
    const int xMin = work.left + m;
    const int x = std::clamp(static_cast<int>((anchor_.left + anchor_.right - w) / 2), xMin,
        std::max(xMin, static_cast<int>(work.right) - w - m));
    const int yMin = work.top + m;
    const int y = anchor_.top <= (work.top + work.bottom) / 2
        ? std::clamp(static_cast<int>(anchor_.bottom) + gap, yMin, std::max(yMin, bottom - h))
        : std::max(yMin, bottom - h);
    const RECT bounds{x, y, x + w, y + h};
    if (EqualRect(&lastBounds_, &bounds)) return false;
    ++boundsChanges_;
    if (!SetWindowPos(window_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW)) return false;
    lastBounds_ = bounds;
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
    return true;
}
std::optional<std::wstring> FlyoutWindow::editAlias(std::wstring_view name, std::wstring initial) {
    if (!window_) return {};
    editing_ = true;
    tooltip(-1);
    AliasData data{std::wstring(name), std::move(initial)};
    const auto result = DialogBoxParamW(instance_, MAKEINTRESOURCEW(AliasDialog), window_, aliasProcedure,
                                       reinterpret_cast<LPARAM>(&data));
    editing_ = false;
    if (window_ && GetForegroundWindow() != window_) close();
    if (result == IDOK) return data.alias;
    return {};
}
void FlyoutWindow::paint(HWND hwnd) {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(hwnd, &paint);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    if (surface_.resize(rc.right, rc.bottom) && renderer_.flyout(surface_, dpi_,
        {devices_, config_, settings_, refreshing_, hoverX_, hoverY_, scroll_, focus_,
            refreshing_ ? static_cast<float>((GetTickCount64() - refreshStarted_) % 900) * .4f : 0,
            refreshedUntil_ > GetTickCount64()}, hits_)) {
        BitBlt(dc, 0, 0, rc.right, rc.bottom, surface_.dc, 0, 0, SRCCOPY);
    }
    EndPaint(hwnd, &paint);
}
void FlyoutWindow::move(int x, int y) {
    const float factor = 96.f / static_cast<float>(dpi_);
    hoverX_ = static_cast<float>(x) * factor;
    hoverY_ = static_cast<float>(y) * factor;
    TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window_, 0};
    TrackMouseEvent(&track);
    int over = -1;
    for (size_t i = 0; i < hits_.size(); ++i) if (contains(hits_[i].rect, hoverX_, hoverY_)) { over = static_cast<int>(i); break; }
    if (over >= 0 && hits_[over].action != Action::Info) SetCursor(LoadCursorW(nullptr, IDC_HAND));
    tooltip(over);
    InvalidateRect(window_, nullptr, FALSE);
}
void FlyoutWindow::tooltip(int hitIndex) {
    if (!window_ || hitIndex == tooltipIndex_) return;
    tooltipIndex_ = hitIndex;
    tip_.hide();
    if (hitIndex >= 0 && static_cast<size_t>(hitIndex) < hits_.size()) {
        const auto a = hits_[hitIndex].action;
        if (a == Action::Refresh || a == Action::Settings || a == Action::Alias || a == Action::Pin ||
            a == Action::Test || a == Action::Offset || a == Action::Info) {
            const auto& hit = hits_[hitIndex];
            std::wstring tipText = hit.name;
            if (a == Action::Test) tipText = L"发送一条模拟低电量 Windows 弹窗通知";
            else if (a == Action::Offset) tipText = hit.value < 0 ? L"向左微调 1px" : hit.value > 0 ? L"向右微调 1px" : L"恢复默认水平位置";
            const auto scale = static_cast<float>(dpi_) / 96;
            RECT box{static_cast<LONG>(hit.rect.left * scale), static_cast<LONG>(hit.rect.top * scale),
                static_cast<LONG>(hit.rect.right * scale), static_cast<LONG>(hit.rect.bottom * scale)};
            MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&box), 2);
            tip_.track(window_, std::move(tipText), box, config_.theme);
        }
    }
}
void FlyoutWindow::scroll(float amount) {
    auto max = std::max(0.f, Renderer::flyoutHeight({devices_, config_, settings_}) - height_);
    const auto next = std::clamp(scroll_ + amount, 0.f, max);
    if (scroll_ == next) return;
    scroll_ = next;
    tooltip(-1);
    focus_ = -1;
    InvalidateRect(window_, nullptr, FALSE);
}
void FlyoutWindow::dispatch(Hit hit) {
    if (hit.action == Action::Info) return;
    tooltip(-1);
    if (hit.action == Action::Settings) { toggleSettings(); return; }
    action_(hit);
}
LRESULT CALLBACK FlyoutWindow::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        const auto init = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(init->lpCreateParams));
    }
    const auto self = reinterpret_cast<FlyoutWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->message(hwnd, msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}
LRESULT FlyoutWindow::message(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_PAINT: paint(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && !editing_) close();
        return 0;
    case WM_CANCELMODE: if (!editing_) close(); return 0;
    case WM_DPICHANGED: dpi_ = HIWORD(w); update(); return 0;
    case WM_MOUSEMOVE: move(GET_X_LPARAM(l), GET_Y_LPARAM(l)); return 0;
    case WM_MOUSELEAVE: hoverX_ = -1; hoverY_ = -1; tooltip(-1); InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: scroll(-static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA * 48); return 0;
    case WM_LBUTTONUP:
        for (const auto& hit : hits_) if (contains(hit.rect, static_cast<float>(GET_X_LPARAM(l)) * 96 / static_cast<float>(dpi_),
            static_cast<float>(GET_Y_LPARAM(l)) * 96 / static_cast<float>(dpi_))) { dispatch(hit); break; }
        return 0;
    case WM_TIMER:
        if (w == 2) InvalidateRect(hwnd, nullptr, FALSE);
        if (w == 3) { KillTimer(hwnd, 3); refreshedUntil_ = 0; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { close(); return 0; }
        if (w == VK_NEXT || w == VK_DOWN) scroll(51);
        if (w == VK_PRIOR || w == VK_UP) scroll(-51);
        if (w == VK_TAB && !hits_.empty()) {
            const auto count = static_cast<int>(hits_.size());
            const int delta = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            focus_ = (focus_ < 0 && delta < 0) ? count - 1 : (focus_ + delta + count) % count;
            for (int i = 0; i < count && hits_[focus_].action == Action::Info; ++i)
                focus_ = (focus_ + delta + count) % count;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if ((w == VK_RETURN || w == VK_SPACE) && focus_ >= 0 && static_cast<size_t>(focus_) < hits_.size())
            dispatch(hits_[focus_]);
        return 0;
    case WM_DESTROY:
        tooltip(-1);
        tip_.hide();
        renderer_.releaseResources();
        surface_.release();
        hits_.clear();
        appliedThemeDark_.reset();
        lastBounds_ = {};
        tooltipIndex_ = -1;
        window_ = nullptr;
        closedAt_ = GetTickCount64();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
}

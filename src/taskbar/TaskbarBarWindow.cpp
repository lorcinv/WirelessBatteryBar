#include "TaskbarBarWindow.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <cmath>

namespace wbb {
namespace {
constexpr wchar_t ClassName[] = L"WirelessBatteryBar.Taskbar";
std::vector<Interval> obstacles(const ObstacleMap& map) {
    auto intervals = map.intervals;
    struct Scan { RECT bar; std::vector<Interval>& intervals; } scan{map.bounds, intervals};
    EnumWindows([](HWND hwnd, LPARAM data) -> BOOL {
        auto& scan = *reinterpret_cast<Scan*>(data);
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
        DWORD process{};
        GetWindowThreadProcessId(hwnd, &process);
        if (process == GetCurrentProcessId()) return TRUE;
        wchar_t type[80]{};
        GetClassNameW(hwnd, type, static_cast<int>(std::size(type)));
        if (std::wstring_view(type).starts_with(L"Shell_") || wcscmp(type, L"Progman") == 0 || wcscmp(type, L"WorkerW") == 0)
            return TRUE;
        const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (!(style & (WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED))) return TRUE;
        RECT r{};
        if (!GetWindowRect(hwnd, &r) || r.right - r.left > (scan.bar.right - scan.bar.left) * 3 / 4 ||
            r.bottom - r.top > (scan.bar.bottom - scan.bar.top) * 3) return TRUE;
        DWORD cloaked{};
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
        RECT intersection{};
        if (IntersectRect(&intersection, &r, &scan.bar)) scan.intervals.push_back({intersection.left, intersection.right});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
    DWORD explorer{};
    GetWindowThreadProcessId(map.taskbar, &explorer);
    struct ChildScan { Scan& scan; DWORD explorer; } children{scan, explorer};
    EnumChildWindows(map.taskbar, [](HWND hwnd, LPARAM data) -> BOOL {
        auto& child = *reinterpret_cast<ChildScan*>(data);
        DWORD process{}; GetWindowThreadProcessId(hwnd, &process);
        if (process == child.explorer || process == GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
        RECT r{}, intersection{};
        if (GetWindowRect(hwnd, &r) && IntersectRect(&intersection, &r, &child.scan.bar))
            child.scan.intervals.push_back({intersection.left, intersection.right});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&children));
    return intervals;
}
}
TaskbarBarWindow::TaskbarBarWindow(HINSTANCE instance, HWND owner, std::function<void(RECT)> click,
                                   std::function<void(POINT)> menu)
    : tip_(instance), click_(std::move(click)), menu_(std::move(menu)) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance;
    wc.lpfnWndProc = procedure;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = ClassName;
    RegisterClassExW(&wc);
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, ClassName,
        L"WirelessBatteryBar", WS_POPUP, 0, 0, 0, 0, owner, nullptr, instance, this);
}
TaskbarBarWindow::~TaskbarBarWindow() { if (window_) DestroyWindow(window_); }
bool TaskbarBarWindow::shown() const { return window_ && IsWindowVisible(window_); }
RECT TaskbarBarWindow::anchor() const {
    RECT rect{};
    if (shown() && GetWindowRect(window_, &rect)) return rect;
    POINT point{};
    GetCursorPos(&point);
    return {point.x, point.y, point.x + 1, point.y + 1};
}
void TaskbarBarWindow::hide() {
    if (shown()) {
        tip_.hide();
        KillTimer(window_, 1);
        ShowWindow(window_, SW_HIDE);
    }
}
bool TaskbarBarWindow::refreshVisibility() {
    if (!window_ || !taskbar_ || !IsWindow(taskbar_)) {
        hide();
        return false;
    }
    const RECT queryRect = destination_.right > destination_.left ? destination_ : RECT{};
    if (!taskbarVisible(taskbar_, queryRect)) {
        hide();
        return false;
    }
    if (shown()) {
        seatAboveTaskbar(window_, taskbar_, false);
        return false;
    }
    return true;
}
void TaskbarBarWindow::sync(const ObstacleMap& map, const std::vector<DeviceState>& devices, const Config& config, bool force) {
    taskbar_ = map.taskbar;
    if (!window_ || !taskbar_ || !IsWindowVisible(taskbar_) || !map.ready || !taskbarVisible(taskbar_, {})) {
        hide();
        return;
    }
    const auto dpi = GetDpiForWindow(taskbar_);
    auto taken = obstacles(map);
    const auto dp = [&](int i) { return MulDiv(i, static_cast<int>(dpi), 96); };
    std::vector<DeviceState> visible;
    for (const auto& d : devices)
        if (taskbarReading(d)) visible.push_back(d);
    const auto next = placeBar({map.bounds.left, map.bounds.right}, taken, dp(8), config.anchor, config.offsetX,
                               static_cast<int>(visible.size()), config.maxTaskbarDevices, dpi);
    if (!next.width) { hide(); return; }
    const auto taskbarHeight = map.bounds.bottom - map.bounds.top;
    const auto monitor = MonitorFromWindow(taskbar_, MONITOR_DEFAULTTONULL);
    MONITORINFO screen{sizeof(screen)};
    if (!GetMonitorInfoW(monitor, &screen) || map.bounds.top >= screen.rcMonitor.bottom - 2 ||
        map.bounds.bottom <= screen.rcMonitor.top + 2 || taskbarHeight <= 4) {
        hide();
        return;
    }
    const auto visibleTaskbarHeight = std::min(map.bounds.bottom, screen.rcMonitor.bottom) - std::max(map.bounds.top, screen.rcMonitor.top);
    if (visibleTaskbarHeight < dp(20)) {
        hide();
        return;
    }
    const auto height = std::min(static_cast<int>(taskbarHeight), dp(32));
    const auto top = map.bounds.top + (taskbarHeight - height) / 2;
    const RECT target{next.x, top, next.x + next.width, top + height};
    if (!taskbarVisible(taskbar_, target)) {
        hide();
        return;
    }
    const bool drawnBefore = shown();
    const bool sizeChanged = static_cast<int>(surface_.width) != next.width || surface_.height != height || dpi_ != dpi;
    const bool redraw = force || sizeChanged || devices_ != visible || config_.backdrop != config.backdrop ||
        config_.lowBatteryThreshold != config.lowBatteryThreshold || layout_.visible != next.visible || layout_.hidden != next.hidden || !drawnBefore;
    dpi_ = dpi;
    if (redraw) devices_ = std::move(visible);
    config_.backdrop = config.backdrop;
    config_.lowBatteryThreshold = config.lowBatteryThreshold;
    config_.theme = config.theme;
    layout_ = next;
    if (!EqualRect(&destination_, &target) || !drawnBefore) {
        destination_ = target;
        KillTimer(window_, 1);
        if (drawnBefore && !sizeChanged && last_.left != target.left && last_.top == target.top &&
            std::abs(last_.left - target.left) <= dp(220)) {
            // Move within the same free span only. Crossing a native control would briefly obscure it.
            const auto free = freeIntervals({map.bounds.left, map.bounds.right}, taken, dp(8));
            if (std::ranges::any_of(free, [&](auto gap) {
                return std::min(last_.left, target.left) >= gap.left && std::max(last_.right, target.right) <= gap.right;
            })) {
                from_ = {last_.left, last_.top};
                animationStart_ = GetTickCount64();
                SetTimer(window_, 1, 15, nullptr);
            } else last_ = target;
        } else last_ = target;
        if (redraw || !drawnBefore) submit();
        else SetWindowPos(window_, nullptr, last_.left, last_.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    } else if (redraw) submit();
    seatAboveTaskbar(window_, taskbar_, !drawnBefore && surface_.dc);
}
void TaskbarBarWindow::animate() {
    const auto time = GetTickCount64() - animationStart_;
    if (time >= 150) { KillTimer(window_, 1); last_ = destination_; }
    else {
        const double t = static_cast<double>(time) / 150;
        const double ease = 1 - (1 - t) * (1 - t);
        last_ = destination_;
        OffsetRect(&last_, from_.x + static_cast<int>(std::lround((destination_.left - from_.x) * ease)) - destination_.left, 0);
    }
    SetWindowPos(window_, nullptr, last_.left, last_.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
void TaskbarBarWindow::submit() {
    if (!surface_.resize(last_.right - last_.left, last_.bottom - last_.top) ||
        !renderer_.bar(surface_, dpi_, devices_, layout_, config_, hover_)) return;
    POINT destination{last_.left, last_.top}, source{};
    SIZE size{surface_.width, surface_.height};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window_, nullptr, &destination, &size, surface_.dc, &source, 0, &blend, ULW_ALPHA);
}
void TaskbarBarWindow::tooltip(int x) {
    const int index = static_cast<int>(static_cast<float>(x) * 96 / static_cast<float>(dpi_) / 118);
    if (index < 0 || index >= layout_.visible || static_cast<size_t>(index) >= devices_.size()) {
        tip_.track(window_, L"查看无线设备电量", anchor(), config_.theme); return;
    }
    const auto& d = devices_[index];
    auto box = anchor();
    box.left += MulDiv(index * 118, static_cast<int>(dpi_), 96);
    box.right = std::min(box.right, box.left + MulDiv(118, static_cast<int>(dpi_), 96));
    const auto explanation = chargingExplanation(d);
    tip_.track(window_, d.label() + L" · " + deviceStatus(d) + L" · " + percentLabel(d) +
        (explanation.empty() ? L"（点击查看详情）" : L"\u3000" + explanation),
        box, config_.theme);
}
LRESULT CALLBACK TaskbarBarWindow::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        const auto init = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(init->lpCreateParams));
    }
    const auto self = reinterpret_cast<TaskbarBarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->message(hwnd, msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}
LRESULT TaskbarBarWindow::message(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return HIWORD(l) == WM_LBUTTONDOWN || HIWORD(l) == WM_RBUTTONDOWN ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (!hover_) {
            hover_ = true;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0}; TrackMouseEvent(&track);
            submit();
        }
        tooltip(GET_X_LPARAM(l));
        return 0;
    case WM_MOUSELEAVE: tip_.hide(); hover_ = false; submit(); return 0;
    case WM_LBUTTONDOWN: tip_.hide(); return 0;
    case WM_LBUTTONUP: tip_.hide(); click_(anchor()); return 0;
    case WM_RBUTTONUP: {
        tip_.hide(); SetForegroundWindow(hwnd);
        POINT point{}; GetCursorPos(&point); menu_(point); return 0;
    }
    case WM_TIMER: animate(); return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
}

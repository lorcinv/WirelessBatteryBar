#include "TaskbarLayout.h"
#include <shellapi.h>
#include <cwchar>

namespace wbb {
std::vector<Interval> freeIntervals(Interval bounds, std::span<const Interval> obstacles, int padding) {
    std::vector<Interval> taken;
    for (const auto& obstacle : obstacles) {
        const Interval interval{std::max(bounds.left, obstacle.left - padding), std::min(bounds.right, obstacle.right + padding)};
        if (interval.left < interval.right) taken.push_back(interval);
    }
    std::ranges::sort(taken, {}, &Interval::left);
    auto left = bounds.left;
    std::vector<Interval> free;
    for (const auto& i : taken) {
        if (left < i.left) free.push_back({left, i.left});
        left = std::max(left, i.right);
    }
    if (left < bounds.right) free.push_back({left, bounds.right});
    return free;
}
int barWidth(int visible, int hidden, bool compact) {
    if (compact) return 42;
    if (!visible) return 66;
    return 114 * visible + 4 * (visible - 1) + (hidden ? hidden >= 100 ? 50 : 38 : 0);
}
Placement placeBar(Interval bounds, std::span<const Interval> obstacles, int padding, Anchor anchor,
                   int offset, int devices, int maxDevices, unsigned dpi) {
    auto free = freeIntervals(bounds, obstacles, padding);
    if (anchor == Anchor::TrayLeft) std::ranges::reverse(free);
    const auto pixel = [&](int dp) { return MulDiv(dp, static_cast<int>(dpi), 96); };
    const auto span = [](Interval i) { return i.right - i.left; };
    const auto make = [&](Interval gap, int count, bool compact) {
        const int hidden = devices - count;
        const int width = pixel(barWidth(count, hidden, compact));
        const int x = anchor == Anchor::TrayLeft ? gap.right - width : gap.left;
        return Placement{std::clamp(x + offset, gap.left, gap.right - width), width, count, hidden, compact};
    };
    const int count = std::min(devices, maxDevices);
    for (const auto gap : free)
        if (span(gap) >= pixel(barWidth(count, devices - count, false))) return make(gap, count, false);
    const auto largest = std::ranges::max_element(free, {}, span);
    if (largest == free.end()) return {};
    for (int n = count - 1; n > 0; --n)
        if (span(*largest) >= pixel(barWidth(n, devices - n, false))) return make(*largest, n, false);
    if (span(*largest) >= pixel(barWidth(0, devices, true))) return make(*largest, 0, true);
    return {};
}
bool fullscreen(HWND taskbar) {
    QUERY_USER_NOTIFICATION_STATE status{};
    if (SUCCEEDED(SHQueryUserNotificationState(&status)) && status == QUNS_RUNNING_D3D_FULL_SCREEN) return true;
    const auto active = GetForegroundWindow();
    if (!active || active == taskbar || active == GetDesktopWindow() || IsIconic(active)) return false;
    wchar_t type[80]{};
    GetClassNameW(active, type, static_cast<int>(std::size(type)));
    if (wcscmp(type, L"Progman") == 0 || wcscmp(type, L"WorkerW") == 0 ||
        wcscmp(type, L"Shell_SecondaryTrayWnd") == 0 || wcscmp(type, L"WirelessBatteryBar.Flyout") == 0) return false;
    const auto monitor = MonitorFromWindow(taskbar, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    RECT rect{};
    if (!GetMonitorInfoW(monitor, &info) || !GetWindowRect(active, &rect)) return false;
    const auto m = info.rcMonitor;
    return rect.left <= m.left + 1 && rect.top <= m.top + 1 && rect.right >= m.right - 1 && rect.bottom >= m.bottom - 1;
}
}

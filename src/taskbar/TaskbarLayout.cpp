#include "TaskbarLayout.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

namespace wbb {
namespace {
bool coversMonitor(RECT r, RECT m) {
    constexpr int tol = 4;
    return r.left <= m.left + tol && r.top <= m.top + tol &&
           r.right >= m.right - tol && r.bottom >= m.bottom - tol;
}
std::wstring lowerCopy(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t ch : text) out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    return out;
}
std::wstring windowClassName(HWND hwnd) {
    wchar_t buffer[128]{};
    const int n = hwnd ? GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer))) : 0;
    return n > 0 ? std::wstring(buffer, n) : std::wstring{};
}
std::wstring processBaseName(DWORD pid) {
    if (!pid) return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    wchar_t path[MAX_PATH * 2]{};
    DWORD len = static_cast<DWORD>(std::size(path));
    std::wstring name;
    if (QueryFullProcessImageNameW(proc, 0, path, &len) && len > 0) {
        std::wstring_view full(path, len);
        const auto slash = full.find_last_of(L"\\/");
        name = lowerCopy(slash == std::wstring_view::npos ? full : full.substr(slash + 1));
    }
    CloseHandle(proc);
    return name;
}
bool isDesktopClass(std::wstring_view cls) {
    return cls == L"Progman" || cls == L"WorkerW";
}
bool isShellTaskbarClass(std::wstring_view cls) {
    return cls == L"Shell_TrayWnd" || cls == L"Shell_SecondaryTrayWnd" || cls == L"NotifyIconOverflowWindow";
}
bool isShellSummonedExe(std::wstring_view exe) {
    constexpr std::array<std::wstring_view, 5> shells{
        L"explorer.exe",
        L"startmenuexperiencehost.exe",
        L"searchhost.exe",
        L"shellexperiencehost.exe",
        L"searchapp.exe",
    };
    return std::ranges::find(shells, exe) != shells.end();
}
bool isTransientMenu(HWND hwnd) {
    const auto cls = windowClassName(hwnd);
    if (cls == L"#32768" || cls == L"tooltips_class32" || cls == L"SysShadow" ||
        cls == L"DropShadow" || cls == L"Xaml_WindowedPopupClass" || cls == L"PopupHost" ||
        cls == L"MSCTFIME UI" || cls == L"IME") return true;
    const auto lower = lowerCopy(cls);
    return lower.find(L"imecand") != std::wstring::npos;
}
bool isCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}
bool isClickThrough(HWND hwnd) {
    const auto ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_LAYERED) == 0) return false;
    if ((ex & WS_EX_TRANSPARENT) != 0) return true;
    BYTE alpha = 255;
    DWORD flags = 0;
    return GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) != 0 && alpha == 0;
}
bool effectiveWindowRect(HWND hwnd, RECT& out) {
    RECT r{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) &&
        r.right > r.left && r.bottom > r.top) {
        out = r;
        return true;
    }
    if (GetWindowRect(hwnd, &r) && r.right > r.left && r.bottom > r.top) {
        out = r;
        return true;
    }
    return false;
}
bool isWindowAbove(HWND target, HWND reference) {
    for (HWND cur = GetWindow(reference, GW_HWNDPREV); cur; cur = GetWindow(cur, GW_HWNDPREV)) {
        if (cur == target) return true;
    }
    return false;
}
}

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
bool evaluateTaskbarVisible(const VisibilityInput& input) {
    if (!input.taskbarVisible || input.taskbarCloaked) return false;
    const LONG visL = std::max(input.taskbar.left, input.monitor.left);
    const LONG visR = std::min(input.taskbar.right, input.monitor.right);
    const LONG visT = std::max(input.taskbar.top, input.monitor.top);
    const LONG visB = std::min(input.taskbar.bottom, input.monitor.bottom);
    const LONG visW = visR - visL;
    const LONG visH = visB - visT;
    if (visW <= 0 || visH < 12) return false;

    const RECT visTaskbar{visL, visT, visR, visB};
    bool sawNonClickthroughFull = false;
    bool sawOnlyClickthroughFull = false;

    const bool hasBar = input.bar.right > input.bar.left && input.bar.bottom > input.bar.top;
    const long long barArea = hasBar
        ? static_cast<long long>(input.bar.right - input.bar.left) * static_cast<long long>(input.bar.bottom - input.bar.top)
        : 0;

    for (const auto& w : input.windowsAboveTaskbar) {
        if (w.transientMenu) continue;
        const bool full = coversMonitor(w.rect, input.monitor);
        if (w.clickThrough) {
            if (full && !sawNonClickthroughFull) sawOnlyClickthroughFull = true;
            continue;
        }
        if (full) {
            sawNonClickthroughFull = true;
            return false;
        }
        RECT occ{};
        if (IntersectRect(&occ, &w.rect, &visTaskbar)) {
            const LONG occW = occ.right - occ.left;
            const LONG occH = occ.bottom - occ.top;
            if (occW * 2 >= visW && occH >= std::max<LONG>(12, visH - 6)) return false;
            if (!w.slimWidget && hasBar) {
                RECT bOcc{};
                if (IntersectRect(&bOcc, &w.rect, &input.bar)) {
                    const long long bOccArea = static_cast<long long>(bOcc.right - bOcc.left) * static_cast<long long>(bOcc.bottom - bOcc.top);
                    if (bOccArea * 2 >= barArea && occH * 2 >= visH) return false;
                }
            }
        }
    }

    if (!input.shellSummoned) {
        if (input.foregroundCoversMonitor) return false;
        if (input.qunsD3dFullscreen && (input.foregroundOnTaskbarMonitor || !input.taskbarTopmost)) return false;
        if (!input.taskbarTopmost && !sawOnlyClickthroughFull &&
            (input.qunsBusy || input.qunsD3dFullscreen || input.demotedMs >= 700)) {
            return false;
        }
    }
    return true;
}
bool taskbarVisible(HWND taskbar, RECT barRect) {
    if (!taskbar || !IsWindow(taskbar)) return false;
    VisibilityInput input;
    input.bar = barRect;
    input.taskbarVisible = IsWindowVisible(taskbar) != FALSE;
    input.taskbarCloaked = isCloaked(taskbar);
    input.taskbarTopmost = (GetWindowLongPtrW(taskbar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (!GetWindowRect(taskbar, &input.taskbar)) return false;

    const HMONITOR monitor = MonitorFromWindow(taskbar, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return false;
    input.monitor = mi.rcMonitor;

    QUERY_USER_NOTIFICATION_STATE quns{};
    if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
        input.qunsD3dFullscreen = quns == QUNS_RUNNING_D3D_FULL_SCREEN;
        input.qunsBusy = quns == QUNS_BUSY;
    }

    const DWORD selfPid = GetCurrentProcessId();
    const HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        const auto fgCls = windowClassName(fg);
        const bool fgDesktop = isDesktopClass(fgCls);
        const auto fgExe = fgDesktop ? std::wstring{} : processBaseName(fgPid);
        input.shellSummoned = fg == taskbar || fgPid == selfPid ||
            isShellTaskbarClass(fgCls) || (!fgDesktop && isShellSummonedExe(fgExe));
        input.foregroundOnTaskbarMonitor = !fgDesktop && MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) == monitor;

        if (!input.shellSummoned) {
            const HWND root = GetAncestor(fg, GA_ROOTOWNER);
            const std::array<HWND, 2> candidates{fg, root && root != fg ? root : nullptr};
            for (HWND cand : candidates) {
                if (!cand || !IsWindowVisible(cand) || IsIconic(cand) || isCloaked(cand) || isClickThrough(cand)) continue;
                DWORD candPid = 0;
                GetWindowThreadProcessId(cand, &candPid);
                if (candPid == selfPid) continue;
                const auto candCls = windowClassName(cand);
                if (isDesktopClass(candCls) || isShellTaskbarClass(candCls)) continue;
                const auto candExe = processBaseName(candPid);
                if (isShellSummonedExe(candExe) && cand != fg) continue;
                RECT eff{}, raw{};
                const bool hasEff = effectiveWindowRect(cand, eff);
                const bool hasRaw = GetWindowRect(cand, &raw) && raw.right > raw.left && raw.bottom > raw.top;
                if ((hasEff && coversMonitor(eff, input.monitor)) || (hasRaw && coversMonitor(raw, input.monitor))) {
                    input.foregroundCoversMonitor = true;
                    break;
                }
            }
        }
    }

    static HWND demotedTaskbar = nullptr;
    static ULONGLONG demotedSince = 0;
    const ULONGLONG now = GetTickCount64();
    if (!input.taskbarTopmost && !input.shellSummoned) {
        if (demotedTaskbar != taskbar || demotedSince == 0) {
            demotedTaskbar = taskbar;
            demotedSince = now;
        }
        input.demotedMs = now - demotedSince;
    } else if (demotedTaskbar == taskbar) {
        demotedSince = 0;
    }

    const LONG tbH = std::max<LONG>(0, input.taskbar.bottom - input.taskbar.top);
    const LONG monW = std::max<LONG>(0, input.monitor.right - input.monitor.left);
    std::vector<CoveringWindow> above;
    int steps = 0;
    for (HWND cur = GetWindow(taskbar, GW_HWNDPREV); cur && steps < 256; cur = GetWindow(cur, GW_HWNDPREV), ++steps) {
        DWORD pid = 0;
        GetWindowThreadProcessId(cur, &pid);
        if (pid == selfPid || !IsWindowVisible(cur) || IsIconic(cur) || isCloaked(cur)) continue;
        const auto cls = windowClassName(cur);
        if (isDesktopClass(cls) || cls == L"Shell_TrayWnd" || cls == L"Shell_SecondaryTrayWnd") continue;
        RECT r{};
        if (!effectiveWindowRect(cur, r)) continue;
        const LONG w = r.right - r.left;
        const LONG h = r.bottom - r.top;
        if (w < 16 || h < 16) continue;
        const bool slim = h <= tbH * 3 && w <= monW * 3 / 4;
        above.push_back({r, isTransientMenu(cur), isClickThrough(cur), slim});
    }
    input.windowsAboveTaskbar = above;
    return evaluateTaskbarVisible(input);
}
void seatAboveTaskbar(HWND bar, HWND taskbar, bool show) {
    if (!bar || !taskbar || !IsWindow(bar) || !IsWindow(taskbar)) return;
    const bool taskbarTopmost = (GetWindowLongPtrW(taskbar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    const bool barTopmost = (GetWindowLongPtrW(bar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    constexpr UINT bandFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    if (taskbarTopmost && !barTopmost) {
        SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, bandFlags);
    } else if (!taskbarTopmost && barTopmost) {
        SetWindowPos(bar, HWND_NOTOPMOST, 0, 0, 0, 0, bandFlags);
    }

    const HWND prev = GetWindow(taskbar, GW_HWNDPREV);
    if (prev == bar) {
        if (show) ShowWindow(bar, SW_SHOWNOACTIVATE);
        return;
    }
    const HWND insertAfter = prev ? prev : (taskbarTopmost ? HWND_TOPMOST : HWND_TOP);
    const UINT flags = bandFlags | (show ? SWP_SHOWWINDOW : 0);
    if (!SetWindowPos(bar, insertAfter, 0, 0, 0, 0, flags)) {
        if (isWindowAbove(taskbar, bar)) {
            SetWindowPos(bar, taskbarTopmost ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, flags);
        } else if (show) {
            ShowWindow(bar, SW_SHOWNOACTIVATE);
        }
    }
}
bool fullscreen(HWND taskbar) {
    return !taskbarVisible(taskbar);
}
}

#pragma once
#include "core/DeviceModel.h"
#include <windows.h>
#include <span>
#include <vector>

namespace wbb {
struct Interval { int left{}, right{}; bool operator==(const Interval&) const = default; };
struct Placement {
    int x{}, width{}, visible{}, hidden{};
    bool compact = false;
    bool operator==(const Placement&) const = default;
};
struct CoveringWindow {
    RECT rect{};
    bool transientMenu = false; // context menus, tooltips, shadows, IME candidates
    bool clickThrough = false;  // WS_EX_LAYERED + (WS_EX_TRANSPARENT or alpha == 0)
    bool slimWidget = false;    // height <= taskbarH * 3 && width <= monitorW * 3 / 4
};
struct VisibilityInput {
    RECT monitor{};
    RECT taskbar{};
    RECT bar{};
    bool taskbarVisible = false;
    bool taskbarCloaked = false;
    bool taskbarTopmost = true;
    bool shellSummoned = false;
    bool qunsD3dFullscreen = false;
    bool qunsBusy = false;
    bool foregroundCoversMonitor = false;
    bool foregroundOnTaskbarMonitor = false;
    unsigned long long demotedMs = 0;
    std::span<const CoveringWindow> windowsAboveTaskbar{};
};
std::vector<Interval> freeIntervals(Interval bounds, std::span<const Interval> obstacles, int padding);
Placement placeBar(Interval bounds, std::span<const Interval> obstacles, int padding, Anchor anchor,
                   int offset, int devices, int maxDevices, unsigned dpi);
bool evaluateTaskbarVisible(const VisibilityInput& input);
bool taskbarVisible(HWND taskbar, RECT barRect = {});
void seatAboveTaskbar(HWND bar, HWND taskbar, bool show);
bool fullscreen(HWND taskbar);
int barWidth(int visible, int hidden, bool compact);
}

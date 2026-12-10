#pragma once
#include "core/DeviceModel.h"
#include <windows.h>
#include <span>

namespace wbb {
struct Interval { int left{}, right{}; bool operator==(const Interval&) const = default; };
struct Placement {
    int x{}, width{}, visible{}, hidden{};
    bool compact = false;
    bool operator==(const Placement&) const = default;
};
std::vector<Interval> freeIntervals(Interval bounds, std::span<const Interval> obstacles, int padding);
Placement placeBar(Interval bounds, std::span<const Interval> obstacles, int padding, Anchor anchor,
                   int offset, int devices, int maxDevices, unsigned dpi);
bool fullscreen(HWND taskbar);
int barWidth(int visible, int hidden, bool compact);
}

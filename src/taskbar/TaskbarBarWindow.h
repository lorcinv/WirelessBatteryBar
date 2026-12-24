#pragma once
#include "TaskbarObstacleScanner.h"
#include "ui/D2DRenderer.h"
#include "ui/TooltipWindow.h"
#include <functional>

namespace wbb {
class TaskbarBarWindow {
public:
    TaskbarBarWindow(HINSTANCE instance, HWND owner, std::function<void(RECT)> click, std::function<void(POINT)> menu);
    ~TaskbarBarWindow();
    void sync(const ObstacleMap& map, const std::vector<DeviceState>& devices, const Config& config, bool force = false);
    bool refreshVisibility();
    void animate();
    RECT anchor() const;
    bool shown() const;
private:
    static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    LRESULT message(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    void hide();
    void submit();
    void tooltip(int x);
    HWND window_{}, taskbar_{};
    TooltipWindow tip_;
    std::function<void(RECT)> click_;
    std::function<void(POINT)> menu_;
    Renderer renderer_;
    Surface surface_;
    std::vector<DeviceState> devices_;
    Config config_;
    Placement layout_;
    RECT destination_{}, last_{};
    POINT from_{};
    unsigned dpi_ = 96;
    ULONGLONG animationStart_{};
    bool hover_ = false;
};
}

#pragma once
#include "D2DRenderer.h"
#include "TooltipWindow.h"
#include <functional>
#include <optional>

namespace wbb {
class FlyoutWindow {
public:
    FlyoutWindow(HINSTANCE instance, HWND owner, std::function<void(const Hit&)> action,
                 const std::vector<DeviceState>& devices, const Config& config);
    ~FlyoutWindow();
    bool visible() const { return window_ != nullptr; }
    HWND hwnd() const { return window_; }
    bool editing() const { return editing_; }
    void foregroundChanged(HWND foreground);
    void toggle(RECT anchor);
    void close();
    void update();
    void toggleSettings();
    void setRefreshing(bool value);
    bool refreshing() const { return refreshing_; }
    std::optional<std::wstring> editAlias(std::wstring_view name, std::wstring initial);
private:
    friend struct FlyoutWindowTest;
    static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    LRESULT message(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    void applyBackdrop(bool dark);
    bool position();
    void paint(HWND hwnd);
    void move(int x, int y);
    void scroll(float delta);
    void dispatch(Hit hit);
    void tooltip(int hitIndex);
    HINSTANCE instance_;
    HWND owner_, window_{};
    TooltipWindow tip_;
    std::function<void(const Hit&)> action_;
    const std::vector<DeviceState>& devices_;
    const Config& config_;
    RECT anchor_{};
    std::optional<bool> appliedThemeDark_;
    RECT lastBounds_{};
    unsigned backdropApplications_ = 0, boundsChanges_ = 0;
    Renderer renderer_;
    Surface surface_;
    std::vector<Hit> hits_;
    unsigned dpi_ = 96;
    float hoverX_ = -1, hoverY_ = -1, scroll_ = 0, height_ = 0;
    int focus_ = -1, tooltipIndex_ = -1;
    ULONGLONG closedAt_ = 0;
    ULONGLONG refreshStarted_ = 0, refreshedUntil_ = 0;
    bool settings_{}, refreshing_{}, editing_{};
};
}

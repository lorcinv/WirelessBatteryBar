#pragma once
#include "core/ConfigStore.h"
#include "taskbar/TaskbarLayout.h"
#include "SvgIcons.h"
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

namespace wbb {
struct Surface {
    ~Surface() { release(); }
    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    bool resize(int w, int h);
    void release();
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ original{};
    unsigned char* pixels{};
    int width{}, height{};
};
enum class Action { Refresh, Settings, Pin, Alias, Threshold, Position, Offset, Backdrop, Theme, Startup, PollInterval,
                    Offline, Phones, Test, Exit, Info };
struct Hit {
    D2D1_RECT_F rect{};
    Action action{};
    int value{};
    std::wstring id, name;
};
struct FlyoutView {
    const std::vector<DeviceState>& devices;
    const Config& config;
    bool settings = false;
    bool refreshing = false;
    float hoverX = -1, hoverY = -1, scroll = 0;
    int focus = -1;
    float refreshAngle = 0;
    bool refreshed = false;
};
class Renderer {
public:
    Renderer() = default;
    bool bar(Surface& surface, unsigned dpi, const std::vector<DeviceState>& devices, const Placement& layout,
             const Config& config, bool hover, bool preview = false);
    bool flyout(Surface& surface, unsigned dpi, const FlyoutView& view, std::vector<Hit>& hits, bool preview = false);
    bool tooltip(Surface& surface, unsigned dpi, std::wstring_view text, Theme theme);
    float textWidth(std::wstring_view text, float size);
    void releaseResources() { icons_.reset(); target_.Reset(); writing_.Reset(); factory_.Reset(); }
    static float flyoutHeight(const FlyoutView& view, float maximum = 2000);
    static constexpr int FlyoutWidth = 388;
private:
    bool begin(Surface& surface, unsigned dpi);
    bool end();
    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> writing_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
    SvgIcons icons_;
};
bool contains(D2D1_RECT_F r, float x, float y);
bool exportPreviews(const std::filesystem::path& dir);
}

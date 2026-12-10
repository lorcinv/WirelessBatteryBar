#pragma once
#include "D2DRenderer.h"

namespace wbb {
class TooltipWindow {
public:
    explicit TooltipWindow(HINSTANCE instance);
    ~TooltipWindow();
    void track(HWND owner, std::wstring text, RECT anchor, Theme theme);
    void hide();
private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    void show();
    void submit(BYTE opacity);
    HWND window_{}, owner_{};
    RECT anchor_{};
    POINT destination_{};
    std::wstring text_;
    Theme theme_{};
    Renderer renderer_;
    Surface surface_;
    ULONGLONG fadeStart_{};
};
}

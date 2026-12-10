#pragma once
#include "core/DeviceModel.h"
#include <d2d1.h>
#include <wrl/client.h>
#include <array>

namespace wbb {
enum class Icon { Mouse, Keyboard, Earbuds, Headset, Gamepad, Remote, Phone, Device,
                  HeaderBattery, Bolt, Refresh, Settings, Rename, PinOn, PinOff, Count };
Icon deviceIcon(DeviceKind kind);
class SvgIcons {
public:
    bool load(ID2D1Factory* factory);
    void draw(ID2D1RenderTarget* target, Icon icon, D2D1_RECT_F box, D2D1_COLOR_F color, float angle = 0) const;
    void reset();
    size_t shapeCount(Icon icon) const;
private:
    struct Shape {
        Microsoft::WRL::ComPtr<ID2D1Geometry> geometry;
        float width = 1.8f, opacity = 1;
        bool fill = false, stroke = true;
    };
    std::array<std::vector<Shape>, static_cast<size_t>(Icon::Count)> shapes_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> stroke_;
};
}

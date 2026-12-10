#include "SvgIcons.h"
#include "EmbeddedSvg.h"
#include <map>
#include <string_view>
#include <cstdlib>
#include <cctype>

namespace wbb {
namespace {
using Microsoft::WRL::ComPtr;
using Attributes = std::map<std::string, std::string, std::less<>>;
Attributes attributes(std::string_view tag) {
    Attributes a;
    size_t i = tag.find_first_of(" \t\r\n");
    if (i == tag.npos) return a;
    while (i < tag.size()) {
        i = tag.find_first_not_of(" \t\r\n/>", i);
        if (i == tag.npos) break;
        const auto end = tag.find('=', i);
        if (end == tag.npos) break;
        auto key = tag.substr(i, end - i);
        while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.remove_suffix(1);
        i = tag.find_first_of("\"'", end + 1);
        if (i == tag.npos) break;
        const auto last = tag.find(tag[i], i + 1);
        if (last == tag.npos) break;
        a.emplace(key, tag.substr(i + 1, last - i - 1));
        i = last + 1;
    }
    return a;
}
float number(const Attributes& a, const char* key, float fallback = 0) {
    const auto it = a.find(key);
    return it == a.end() ? fallback : std::strtof(it->second.c_str(), nullptr);
}
std::string value(const Attributes& a, const char* key, std::string fallback) {
    const auto it = a.find(key);
    return it == a.end() ? fallback : it->second;
}
class Numbers {
public:
    explicit Numbers(const std::string& text) : p(text.c_str()) {}
    void space() { while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p; }
    bool read(float& v) {
        space(); char* end{}; v = std::strtof(p, &end);
        if (end == p) return false;
        p = end; return true;
    }
    const char* p;
};
bool path(ID2D1Factory* f, const std::string& data, bool polyline, ComPtr<ID2D1Geometry>& output) {
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(f->CreatePathGeometry(&geometry)) || FAILED(geometry->Open(&sink))) return false;
    Numbers n(data);
    D2D1_POINT_2F current{}, start{};
    bool open = false;
    char command = polyline ? 'M' : 0;
    while (true) {
        n.space();
        if (!*n.p) break;
        if (std::isalpha(static_cast<unsigned char>(*n.p))) command = *n.p++;
        const bool relative = command >= 'a' && command <= 'z';
        const char op = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
        if (op == 'Z') {
            if (!open) return false;
            sink->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; current = start; command = 0; continue;
        }
        float a{}, b{}, c{}, d{}, e{}, g{};
        if (!n.read(a)) return false;
        if (op == 'H') {
            if (!open) return false;
            current.x = relative ? current.x + a : a; sink->AddLine(current);
        } else if (op == 'V') {
            if (!open) return false;
            current.y = relative ? current.y + a : a; sink->AddLine(current);
        } else {
            if (!n.read(b)) return false;
            const auto offset = relative ? current : D2D1::Point2F();
            auto point = D2D1::Point2F(a + offset.x, b + offset.y);
            if (op == 'M') {
                if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED); open = true; start = point;
                current = point; command = relative ? 'l' : 'L';
            } else if (op == 'L' && open) {
                sink->AddLine(point); current = point;
            } else if (op == 'C' && open) {
                if (!n.read(c) || !n.read(d) || !n.read(e) || !n.read(g)) return false;
                current = D2D1::Point2F(e + offset.x, g + offset.y);
                sink->AddBezier(D2D1::BezierSegment(point, D2D1::Point2F(c + offset.x, d + offset.y), current));
            } else return false;
        }
    }
    if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close())) return false;
    output = geometry; return true;
}
}
Icon deviceIcon(DeviceKind kind) {
    switch (kind) {
    case DeviceKind::Mouse: return Icon::Mouse;
    case DeviceKind::Keyboard: return Icon::Keyboard;
    case DeviceKind::Earbuds: return Icon::Earbuds;
    case DeviceKind::Headset: return Icon::Headset;
    case DeviceKind::Gamepad: return Icon::Gamepad;
    case DeviceKind::Remote: return Icon::Remote;
    case DeviceKind::Phone: return Icon::Phone;
    default: return Icon::Device;
    }
}
void SvgIcons::reset() { for (auto& s : shapes_) s.clear(); stroke_.Reset(); }
size_t SvgIcons::shapeCount(Icon icon) const { return shapes_[static_cast<size_t>(icon)].size(); }
bool SvgIcons::load(ID2D1Factory* factory) {
    if (stroke_) return true;
    reset();
    auto style = D2D1::StrokeStyleProperties();
    style.startCap = style.endCap = style.dashCap = D2D1_CAP_STYLE_ROUND;
    style.lineJoin = D2D1_LINE_JOIN_ROUND;
    if (FAILED(factory->CreateStrokeStyle(style, nullptr, 0, &stroke_))) return false;
    for (size_t i = 0; i < embedded::svg.size(); ++i) {
        const std::string_view source = embedded::svg[i];
        Attributes root;
        size_t at = 0;
        while ((at = source.find('<', at)) != source.npos) {
            const auto end = source.find('>', at);
            if (end == source.npos) { reset(); return false; }
            const auto tag = source.substr(at + 1, end - at - 1);
            at = end + 1;
            const auto type = tag.substr(0, tag.find_first_of(" \t\r\n/>"));
            if (type == "svg") { root = attributes(tag); continue; }
            if (type.empty() || type[0] == '/' || type[0] == '!') continue;
            const auto a = attributes(tag);
            Shape shape;
            shape.width = number(a, "stroke-width", number(root, "stroke-width", 1));
            shape.opacity = number(a, "opacity", 1) * number(root, "opacity", 1);
            shape.fill = value(a, "fill", value(root, "fill", "currentColor")) != "none";
            shape.stroke = value(a, "stroke", value(root, "stroke", "none")) != "none";
            HRESULT result = E_FAIL;
            if (type == "path" || type == "polyline") {
                auto it = a.find(type == "path" ? "d" : "points");
                if (it != a.end() && path(factory, it->second, type == "polyline", shape.geometry)) result = S_OK;
            } else if (type == "rect") {
                const float x = number(a, "x"), y = number(a, "y"), w = number(a, "width"), h = number(a, "height");
                const float rx = std::min(w / 2, number(a, "rx", number(a, "ry")));
                const float ry = std::min(h / 2, number(a, "ry", rx));
                ComPtr<ID2D1RoundedRectangleGeometry> g;
                result = factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), rx, ry), &g);
                shape.geometry = g;
            } else if (type == "circle") {
                ComPtr<ID2D1EllipseGeometry> g;
                const auto r = number(a, "r");
                result = factory->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(number(a, "cx"), number(a, "cy")), r, r), &g);
                shape.geometry = g;
            } else if (type == "line") {
                ComPtr<ID2D1PathGeometry> g; ComPtr<ID2D1GeometrySink> sink;
                result = factory->CreatePathGeometry(&g);
                if (SUCCEEDED(result)) result = g->Open(&sink);
                if (SUCCEEDED(result)) {
                    sink->BeginFigure(D2D1::Point2F(number(a, "x1"), number(a, "y1")), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddLine(D2D1::Point2F(number(a, "x2"), number(a, "y2")));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN); result = sink->Close();
                }
                shape.geometry = g;
            }
            if (FAILED(result)) { reset(); return false; }
            shapes_[i].push_back(std::move(shape));
        }
        if (shapes_[i].empty()) { reset(); return false; }
    }
    return true;
}
void SvgIcons::draw(ID2D1RenderTarget* target, Icon icon, D2D1_RECT_F box, D2D1_COLOR_F color, float angle) const {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(target->CreateSolidColorBrush(color, &brush))) return;
    D2D1::Matrix3x2F old; target->GetTransform(&old);
    target->SetTransform(D2D1::Matrix3x2F::Rotation(angle, D2D1::Point2F(12, 12)) *
        D2D1::Matrix3x2F::Scale((box.right - box.left) / 24, (box.bottom - box.top) / 24) *
        D2D1::Matrix3x2F::Translation(box.left, box.top) * old);
    for (const auto& shape : shapes_[static_cast<size_t>(icon)]) {
        auto ink = color; ink.a *= shape.opacity; brush->SetColor(ink);
        if (shape.fill) target->FillGeometry(shape.geometry.Get(), brush.Get());
        if (shape.stroke) target->DrawGeometry(shape.geometry.Get(), brush.Get(), shape.width, stroke_.Get());
    }
    target->SetTransform(old);
}
}

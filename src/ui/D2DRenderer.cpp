#include "D2DRenderer.h"
#include "ThemeColors.h"
#include "CardLayout.h"
#include <wincodec.h>
#include <cmath>
#include <array>
#include <cstring>

namespace wbb {
namespace {
using Microsoft::WRL::ComPtr;
using namespace D2D1;
D2D1_RECT_F rect(float x, float y, float w, float h) { return RectF(x, y, x + w, y + h); }
D2D1_POINT_2F pt(float x, float y) { return Point2F(x, y); }

class Canvas {
public:
    Canvas(ID2D1RenderTarget* target, IDWriteFactory* writing, SvgIcons& icons) : t(target), w(writing), icons_(icons) {
        t->CreateSolidColorBrush(rgb(0), &brush);
    }
    void fill(D2D1_RECT_F box, D2D1_COLOR_F color, float radius = 0) {
        brush->SetColor(color);
        if (radius) t->FillRoundedRectangle(RoundedRect(box, radius, radius), brush.Get());
        else t->FillRectangle(box, brush.Get());
    }
    void stroke(D2D1_RECT_F box, D2D1_COLOR_F color, float radius = 0, float width = 1) {
        brush->SetColor(color);
        t->DrawRoundedRectangle(RoundedRect(box, radius, radius), brush.Get(), width);
    }
    void line(float x, float y, float toX, float toY, D2D1_COLOR_F color, float weight = 1.4f) {
        brush->SetColor(color);
        t->DrawLine(pt(x, y), pt(toX, toY), brush.Get(), weight);
    }
    void circle(float x, float y, float rx, float ry, D2D1_COLOR_F color, bool solid = false) {
        brush->SetColor(color);
        const auto shape = Ellipse(pt(x, y), rx, ry);
        if (solid) t->FillEllipse(shape, brush.Get());
        else t->DrawEllipse(shape, brush.Get(), 1.4f);
    }
    float text(std::wstring_view value, D2D1_RECT_F box, D2D1_COLOR_F color, float size,
               DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
               DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, bool truncate = true) {
        if (value.empty() || box.right <= box.left) return 0;
        ComPtr<IDWriteTextFormat> format;
        if (FAILED(w->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &format))) return 0;
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetTextAlignment(align);
        if (truncate) {
            DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(w->CreateEllipsisTrimmingSign(format.Get(), &ellipsis))) format->SetTrimming(&trimming, ellipsis.Get());
        }
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(w->CreateTextLayout(value.data(), static_cast<UINT32>(value.size()), format.Get(),
            box.right - box.left, box.bottom - box.top, &layout))) return 0;
        brush->SetColor(color);
        t->DrawTextLayout(pt(box.left, box.top), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        return metrics.width;
    }
    void progress(const DeviceReading& d, D2D1_RECT_F box, D2D1_COLOR_F track, D2D1_COLOR_F fillColor) {
        const float radius = (box.bottom - box.top) * .5f;
        fill(box, track, radius);
        const int percent = progressPercent(d);
        if (!validPercent(percent) || percent == 0) return;
        box.right = box.left + (box.right - box.left) * static_cast<float>(percent) / 100;
        fill(box, fillColor, std::min(radius, (box.right - box.left) * .5f));
    }
    void icon(Icon icon, float x, float y, float size, D2D1_COLOR_F color, float angle = 0) {
        icons_.draw(t, icon, rect(x, y, size, size), color, angle);
    }
    void lightning(float x, float y, D2D1_COLOR_F color) { icon(Icon::Bolt, x - 2, y - 1, 12, color); }
    void device(DeviceKind kind, float x, float y, float size, D2D1_COLOR_F color) {
        icon(deviceIcon(kind), x, y, size, color);
    }
    void glyph(Action action, float x, float y, D2D1_COLOR_F c, bool on = false, float angle = 0) {
        const Icon name = action == Action::Refresh ? Icon::Refresh : action == Action::Settings ? Icon::Settings :
            action == Action::Alias ? Icon::Rename : on ? Icon::PinOn : Icon::PinOff;
        icon(name, x, y, 17, c, angle);
    }
    ID2D1RenderTarget* t;
private:
    IDWriteFactory* w;
    SvgIcons& icons_;
    ComPtr<ID2D1SolidColorBrush> brush;
};

bool liveRow(const DeviceState& d) { return d.link == LinkState::Online; }
bool offlineRow(const DeviceState& d) { return !liveRow(d) && validPercent(d.percent); }

bool png(const Surface& s, const std::filesystem::path& path, unsigned dpi) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> image;
    ComPtr<IWICFormatConverter> converter;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    const auto stride = static_cast<UINT>(s.width) * 4;
    const auto bytes = stride * static_cast<UINT>(s.height);
    return SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))
        && SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        && SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))
        && SUCCEEDED(frame->SetSize(s.width, s.height)) && SUCCEEDED(frame->SetResolution(dpi, dpi))
        && SUCCEEDED(frame->SetPixelFormat(&format))
        && SUCCEEDED(factory->CreateBitmapFromMemory(s.width, s.height, GUID_WICPixelFormat32bppPBGRA, stride, bytes, s.pixels, &image))
        && SUCCEEDED(factory->CreateFormatConverter(&converter))
        && SUCCEEDED(converter->Initialize(image.Get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
        && SUCCEEDED(frame->WriteSource(converter.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}
}

bool contains(D2D1_RECT_F r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
bool Surface::resize(int w, int h) {
    if (dc && w == width && h == height) return true;
    release();
    if (w <= 0 || h <= 0) return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr);
    void* data{};
    if (dc) bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!bitmap) { release(); return false; }
    original = SelectObject(dc, bitmap);
    pixels = static_cast<unsigned char*>(data);
    width = w;
    height = h;
    return true;
}
void Surface::release() {
    if (original) SelectObject(dc, original);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    dc = nullptr; bitmap = nullptr; original = nullptr; pixels = nullptr; width = 0; height = 0;
}
bool Renderer::begin(Surface& s, unsigned dpi) {
    if (!s.dc) return false;
    if (!factory_ && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()))) return false;
    if (!writing_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(writing_.GetAddressOf())))) return false;
    if (!icons_.load(factory_.Get())) return false;
    const auto properties = RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (!target_ && FAILED(factory_->CreateDCRenderTarget(&properties, target_.GetAddressOf()))) return false;
    const RECT bounds{0, 0, s.width, s.height};
    if (FAILED(target_->BindDC(s.dc, &bounds))) return false;
    memset(s.pixels, 0, static_cast<size_t>(s.width) * s.height * 4);
    target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target_->BeginDraw();
    return true;
}
bool Renderer::end() {
    const auto status = target_->EndDraw();
    if (FAILED(status)) target_.Reset();
    return SUCCEEDED(status);
}
float Renderer::textWidth(std::wstring_view text, float size) {
    if (!writing_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(writing_.GetAddressOf())))) return 0;
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(writing_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &format)) ||
        FAILED(writing_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format.Get(), 4000, 100, &layout))) return 0;
    DWRITE_TEXT_METRICS metrics{}; layout->GetMetrics(&metrics); return metrics.widthIncludingTrailingWhitespace;
}
bool Renderer::tooltip(Surface& s, unsigned dpi, std::wstring_view text, Theme theme) {
    if (!begin(s, dpi)) return false;
    target_->Clear(rgb(0, 0));
    Canvas c(target_.Get(), writing_.Get(), icons_);
    const auto p = colors(darkTheme(theme));
    const auto size = target_->GetSize();
    for (int i = 5; i >= 1; --i) {
        const auto inset = static_cast<float>(6 - i);
        c.fill(rect(inset, inset + 1, size.width - 2 * inset, size.height - 2 * inset - 1), rgb(0, .025f), 10 + static_cast<float>(i));
    }
    const auto box = rect(6, 5, size.width - 12, size.height - 12);
    c.fill(box, p.popup, 8); c.stroke(box, p.border, 8, 1);
    c.text(text, rect(17, 5, size.width - 34, size.height - 12), p.ink, 12);
    return end();
}

bool Renderer::bar(Surface& s, unsigned dpi, const std::vector<DeviceState>& devices, const Placement& layout,
                   const Config& config, bool hover, bool preview) {
    if (!begin(s, dpi)) return false;
    Canvas c(target_.Get(), writing_.Get(), icons_);
    const auto size = target_->GetSize();
    const float mid = size.height / 2;
    const auto plate = rect(.5f, 1, size.width - 1, size.height - 2);
    target_->Clear(rgb(0, 0));
    if (preview) {
        // The backdrop under a transparent taskbar varies with the wallpaper.
        c.fill(rect(0, 0, size.width, size.height), rgb(0x151C29));
        c.fill(rect(size.width * .39f, 0, size.width * .30f, size.height), rgb(0x263950));
        c.fill(rect(size.width * .69f, 0, size.width * .31f, size.height), rgb(0x495768));
    } else c.fill(plate, rgb(0, 1.f / 255), 7); // A transparent layered surface still needs a hit area.
    if (config.backdrop) {
        c.fill(plate, rgb(0x1C2737,.70f), 7);
        c.stroke(plate, rgb(0xFFFFFF,.17f), 7);
        c.line(9, 2, size.width - 9, 2, rgb(0xFFFFFF,.09f), 1);
    }
    if (hover) c.fill(plate, rgb(0xFFFFFF,.14f), 7);
    if (!layout.visible) {
        c.device(DeviceKind::Other, layout.compact ? 11.f : 8.f, mid - 10, 20, rgb(0xFFFFFF));
        if (!layout.compact) c.text(L"--%", rect(32, mid - 10, 30, 20), rgb(0xFFFFFF), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        return end();
    }
    float x = 0;
    for (int i = 0; i < layout.visible && static_cast<size_t>(i) < devices.size(); ++i, x += 118) {
        const auto& d = devices[i];
        const auto level = levelColor(d, true, config.lowBatteryThreshold);
        const bool low = d.percent < config.lowBatteryThreshold && !d.charging && validPercent(d.percent);
        auto barFill = level;
        barFill.a = low ? .90f : .78f;
        const auto ink = d.charging && !validPercent(d.percent) ? rgb(0x88BCD4, .92f) :
            low ? rgb(0xE88888, .95f) : rgb(0xFFFFFF, .90f);
        const float y = mid - 8;
        c.device(d.kind, x + 8.4f, y + .9f, 16, rgb(0, .55f));
        c.device(d.kind, x + 8, y, 16, rgb(0xFFFFFF, .88f));
        if (d.charging) c.lightning(x + 19, y + 7, barFill);
        c.fill(rect(x + 29.5f, mid - 3.5f, 33, 7), rgb(0, .28f), 3.5f);
        c.progress(d, rect(x + 30, mid - 3, 32, 6), rgb(0xFFFFFF, .16f), barFill);
        const auto p = percentLabel(d);
        c.text(p, rect(x + 66.8f, mid - 9.8f, 46, 21), rgb(0, .42f), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false);
        c.text(p, rect(x + 66.45f, mid - 9.2f, 46, 21), rgb(0, .62f), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false);
        c.text(p, rect(x + 65.8f, mid - 10.5f, 47, 21), ink, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false);
        if (i + 1 < layout.visible) c.circle(x + 114, mid, .75f, .75f, rgb(0xFFFFFF, .22f), true);
    }
    if (layout.hidden) {
        const auto badge = rect(x + 1, mid - 9, size.width - x - 5, 18);
        c.fill(badge, rgb(0xFFFFFF,.14f), 7);
        c.text(L"+" + std::to_wstring(layout.hidden), badge, rgb(0xFFFFFF), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    return end();
}

float Renderer::flyoutHeight(const FlyoutView& view, float max) {
    const auto online = std::ranges::count_if(view.devices, liveRow);
    const auto away = view.config.offline ? std::ranges::count_if(view.devices, offlineRow) : 0;
    const float body = online ? static_cast<float>(online) * 62 : 53;
    return std::min(max, 64 + body + (away ? 29 + static_cast<float>(away) * 37 : 0) + (view.settings ? 287 : 0));
}
bool Renderer::flyout(Surface& s, unsigned dpi, const FlyoutView& view, std::vector<Hit>& hits, bool preview) {
    if (!begin(s, dpi)) return false;
    hits.clear();
    Canvas c(target_.Get(), writing_.Get(), icons_);
    const auto p = colors(darkTheme(view.config.theme));
    const auto size = target_->GetSize();
    const float w = size.width, h = size.height;
    const auto online = std::ranges::count_if(view.devices, liveRow);
    target_->Clear(rgb(0, 0));
    target_->PushAxisAlignedClip(rect(0, 48, w, h - 48), D2D1_ANTIALIAS_MODE_ALIASED);
    auto action = [&](D2D1_RECT_F box, Action a, int value, std::wstring_view id, std::wstring_view name, bool header = false) {
        const auto top = header ? 0.f : 48.f;
        if (box.bottom <= top || box.top >= h) return false;
        const bool hover = contains(box, view.hoverX, view.hoverY) && view.hoverY >= top;
        const bool focused = view.focus == static_cast<int>(hits.size());
        auto hot = box;
        hot.top = std::max(top, hot.top); hot.bottom = std::min(h, hot.bottom);
        hits.push_back({hot, a, value, std::wstring(id), std::wstring(name)});
        if (hover) c.fill(box, p.hover, 6);
        if (focused) c.stroke(box, p.accent, 6, 1.2f);
        return hover || focused;
    };
    auto button = [&](D2D1_RECT_F box, Action a, int value, std::wstring_view label, bool selected = false) {
        c.fill(box, selected ? p.selected : p.fill, 5);
        action(box, a, value, {}, label);
        c.text(label, box, selected ? p.accent : p.ink, 12, selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD :
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    float y = 49 - view.scroll;
    if (online == 0) {
        c.fill(rect(12, y + 3, w - 24, 48), p.fill, 8);
        c.device(DeviceKind::Other, 23, y + 15, 22, p.icon);
        c.text(view.refreshing ? L"正在读取无线设备…" : L"没有在线的无线设备", rect(56, y + 3, w - 85, 48), p.muted, 13);
        y += 53;
    }
    for (const auto& d : view.devices) {
        if (!liveRow(d)) continue;
        const auto tile = rect(10, y + 2, w - 20, 58);
        c.fill(tile, contains(tile, view.hoverX, view.hoverY) ? p.hover : p.fill, 10);
        c.stroke(tile, p.border, 10, .7f);
        c.fill(rect(18, y + 15, 32, 32), p.track, 9);
        c.device(d.kind, 24, y + 21, 20, p.icon);
        const auto tag = deviceStatus(d);
        const auto layout = cardLayout(w, textWidth(tag, 11), d.chargingVoltageOnly);
        c.text(d.label(), rect(62, y + 5, w - 146, 22), p.ink, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        c.text(tag, rect(62, y + (d.chargingVoltageOnly ? 23 : 29), layout.tagWidth,
            d.chargingVoltageOnly ? 16.f : 20.f), p.muted, 11);
        c.progress(d, rect(layout.progressLeft, y + (d.chargingVoltageOnly ? 47 : 36), layout.progressRight - layout.progressLeft, 7),
            p.track, levelColor(d, p.dark, view.config.lowBatteryThreshold));
        auto number = p.ink;
        if (d.charging || (validPercent(d.percent) && d.percent < view.config.lowBatteryThreshold))
            number = levelColor(d, p.dark, view.config.lowBatteryThreshold);
        c.text(percentLabel(d), rect(layout.numberLeft, y + (d.chargingVoltageOnly ? 36 : 27), layout.numberRight - layout.numberLeft, 24),
            number, 15, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
        action(rect(w - 74, y + 17, 28, 28), Action::Alias, 0, d.id, L"修改设备名称");
        c.glyph(Action::Alias, w - 68.5f, y + 22.5f, p.muted);
        action(rect(w - 42, y + 17, 28, 28), Action::Pin, !d.pinned, d.id,
            d.pinned ? L"从任务栏隐藏" : L"固定到任务栏");
        c.glyph(Action::Pin, w - 36.5f, y + 22.5f, d.pinned ? p.accent : p.muted, d.pinned);
        // Register after buttons so rename/pin retain their own hit areas and tips.
        if (d.chargingVoltageOnly) {
            auto hot = tile;
            hot.top = std::max(48.f, hot.top); hot.bottom = std::min(h, hot.bottom);
            if (hot.top < hot.bottom) hits.push_back({hot, Action::Info, 0, d.id, chargingExplanation(d)});
        }
        y += 62;
    }
    if (view.config.offline && std::ranges::any_of(view.devices, offlineRow)) {
        c.text(L"上次电量", rect(16, y + 1, w - 32, 25), p.muted, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        y += 29;
        for (const auto& d : view.devices) {
            if (!offlineRow(d)) continue;
            const auto row = rect(12, y, w - 24, 34);
            c.fill(row, p.fill, 7);
            c.stroke(row, p.border, 7, .7f);
            c.device(d.kind, 22, y + 9, 16, p.muted);
            c.text(d.label(), rect(47, y, w - 221, 34), p.muted, 12.25f);
            const auto text = std::wstring(linkLabel(d.link)) + L" · " + percentLabel(d);
            c.text(text, rect(w - 170, y, 91, 34), p.muted, 12, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
            action(rect(w - 77, y + 1, 28, 32), Action::Alias, 0, d.id, L"修改设备名称");
            c.glyph(Action::Alias, w - 71, y + 9, p.muted);
            action(rect(w - 46, y + 1, 28, 32), Action::Pin, !d.pinned, d.id, d.pinned ? L"从任务栏隐藏" : L"固定到任务栏");
            c.glyph(Action::Pin, w - 40, y + 9, d.pinned ? p.accent : p.muted, d.pinned);
            y += 37;
        }
    }
    if (view.settings) {
        y += 5;
        c.fill(rect(12, y, w - 24, 273), p.fill, 8);
        c.stroke(rect(12, y, w - 24, 273), p.border, 8, .7f);
        auto label = [&](std::wstring_view value, float line) {
            c.text(value, rect(21, y + line, 88, 25), p.muted, 12);
        };
        label(L"低电量提醒", 10);
        for (int i = 0; i < 4; ++i) {
            const int value = (i + 1) * 5;
            button(rect(105 + 37.f * static_cast<float>(i), y + 10, 33, 25), Action::Threshold, value,
                std::to_wstring(value) + L"%", view.config.lowBatteryThreshold == value);
        }
        button(rect(258, y + 10, w - 280, 25), Action::Test, 0, L"测试弹窗");
        label(L"任务栏位置", 44);
        button(rect(105, y + 44, 67, 25), Action::Position, 0, L"天气旁", view.config.anchor == Anchor::TaskbarLeft);
        button(rect(177, y + 44, 72, 25), Action::Position, 1, L"托盘左侧", view.config.anchor == Anchor::TrayLeft);
        button(rect(258, y + 44, 25, 25), Action::Offset, -1, L"−");
        button(rect(287, y + 44, w - 343, 25), Action::Offset, 0, std::to_wstring(view.config.offsetX));
        button(rect(w - 52, y + 44, 30, 25), Action::Offset, 1, L"+");
        label(L"任务栏外观", 78);
        button(rect(105, y + 78, 86, 25), Action::Backdrop, 0, L"纯净透明", !view.config.backdrop);
        button(rect(196, y + 78, 96, 25), Action::Backdrop, 1, L"轻磨砂底板", view.config.backdrop);
        label(L"弹窗主题", 112);
        button(rect(105, y + 112, 86, 25), Action::Theme, 0, L"跟随系统", view.config.theme == Theme::System);
        button(rect(196, y + 112, 54, 25), Action::Theme, 1, L"浅色", view.config.theme == Theme::Light);
        button(rect(255, y + 112, 54, 25), Action::Theme, 2, L"深色", view.config.theme == Theme::Dark);
        auto toggle = [&](float x, float width, Action a, std::wstring_view title, bool checked) {
            auto box = rect(x, y + 183, width, 28);
            action(box, a, !checked, {}, title);
            const auto checkbox = rect(x + 6, y + 190, 14, 14);
            c.fill(checkbox, checked ? rgb(p.dark ? 0x0078D4 : 0x0069B4) : p.fill, 3);
            if (!checked) c.stroke(checkbox, p.muted, 3, .8f);
            if (checked) {
                c.line(x + 9, y + 197, x + 12, y + 200, rgb(0xFFFFFF), 1.7f);
                c.line(x + 12, y + 200, x + 17, y + 194, rgb(0xFFFFFF), 1.7f);
            }
            c.text(title, rect(x + 27, y + 183, width - 33, 28), p.ink, 12);
        };
        toggle(21, 88, Action::Startup, L"开机自启", view.config.startup);
        toggle(113, 111, Action::Offline, L"显示离线设备", view.config.offline);
        toggle(230, 136, Action::Phones, L"允许手机显示", view.config.phones);
        label(L"检测间隔", 146);
        const int intervals[]{15, 30, 60, 120};
        for (int i = 0; i < 4; ++i) button(rect(105 + 65.f * static_cast<float>(i), y + 146, 60, 25),
            Action::PollInterval, intervals[i], std::to_wstring(intervals[i]) + L"秒", view.config.pollIntervalSeconds == intervals[i]);
        c.text(L"插拔与小键盘事件实时更新", rect(21, y + 215, w - 42, 20), p.muted, 11);
        button(rect(21, y + 241, 81, 24), Action::Exit, 0, L"退出插件");
    }
    target_->PopAxisAlignedClip();

    c.icon(Icon::HeaderBattery, 14, 15, 20, p.icon);
    c.text(L"无线设备电量", rect(42, 5, 115, 43), p.ink, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const auto badge = rect(155, 17, online > 9 ? 74.f : 65.f, 20);
    c.fill(badge, p.track, 8);
    c.text(view.refreshing ? L"刷新中…" : view.refreshed ? L"已刷新" : std::to_wstring(online) + L" 台在线",
        badge, p.muted, 11, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    const auto refresh = rect(w - 79, 10, 30, 32);
    const auto settings = rect(w - 45, 10, 30, 32);
    if (view.settings) c.fill(settings, p.selected, 6);
    action(refresh, Action::Refresh, 0, {}, L"立即刷新电量", true);
    action(settings, Action::Settings, 0, {}, view.settings ? L"收起快捷设置" : L"展开快捷设置", true);
    c.glyph(Action::Refresh, w - 72, 18, view.refreshing ? p.accent : p.icon, false, view.refreshAngle);
    c.glyph(Action::Settings, w - 38, 18, view.settings ? p.accent : p.icon);
    const float total = flyoutHeight(view);
    if (total > h) {
        const float range = std::max(1.f, h - 52);
        const float thumb = std::max(18.f, range * h / total);
        c.fill(rect(w - 6, 49 + (range - thumb) * view.scroll / std::max(1.f, total - h), 2.5f, thumb), p.border, 1.2f);
    }
    if (!end()) return false;
    if (preview) {
        // Simulate the same AABBGGRR accent over softly varying blue wallpaper.
        // Live windows use compositor acrylic; these pixels are layout/color evidence only.
        const DWORD accent = p.dark ? 0xCC1E222Bu : 0xCCF4F6FAu;
        const std::array<unsigned, 3> tint{(accent >> 16) & 255, (accent >> 8) & 255, accent & 255};
        const float scale = static_cast<float>(dpi) / 96;
        for (int yy = 0; yy < s.height; ++yy) for (int xx = 0; xx < s.width; ++xx) {
            auto* pixel = s.pixels + (static_cast<size_t>(yy) * s.width + xx) * 4;
            const float r = 12 * scale;
            const auto dx = std::max(0.f, std::max(r - static_cast<float>(xx), static_cast<float>(xx - s.width + 1) + r));
            const auto dy = std::max(0.f, std::max(r - static_cast<float>(yy), static_cast<float>(yy - s.height + 1) + r));
            if (dx * dx + dy * dy > r * r) { memset(pixel, 0, 4); continue; }
            const float wave = .5f + .5f * std::sin(static_cast<float>(xx) / 260 + static_cast<float>(yy) / 370);
            const std::array<float, 3> wallpaper{65 + 75 * wave, 28 + 36 * wave, 17 + 25 * wave};
            for (size_t channel = 0; channel < tint.size(); ++channel) {
                const float background = static_cast<float>(tint[channel]) * .8f + wallpaper[channel] * .2f;
                pixel[channel] = static_cast<unsigned char>(pixel[channel] + background * (255 - pixel[3]) / 255);
            }
            pixel[3] = 255;
        }
    }
    return true;
}

bool exportPreviews(const std::filesystem::path& dir) {
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error) return false;
    std::vector<DeviceState> devices;
    auto add = [&](const wchar_t* name, DeviceKind kind, ConnectionKind conn, int level, bool charge = false, bool online = true) {
        devices.emplace_back(DeviceReading{name, name, kind, conn, online ? LinkState::Online : LinkState::Offline,
            level, charge, false, {}});
    };
    add(L"XPPEN小键盘", DeviceKind::Remote, ConnectionKind::Receiver, -1, true);
    devices.back().chargingVoltageOnly = true; devices.back().preChargePercent = 60;
    add(L"ATK蜻蜓A9", DeviceKind::Mouse, ConnectionKind::Receiver, 100);
    add(L"5.2 Qwerty", DeviceKind::Keyboard, ConnectionKind::Ble, 43, true);
    add(L"vivo TWS 2", DeviceKind::Earbuds, ConnectionKind::Bluetooth, 8);
    add(L"Xbox 无线手柄", DeviceKind::Gamepad, ConnectionKind::XInput, 64);
    add(L"Shortcut Remote", DeviceKind::Remote, ConnectionKind::Ble, 78, false, false);
    add(L"耳罩式耳机", DeviceKind::Headset, ConnectionKind::Ble, 100);
    add(L"手机", DeviceKind::Phone, ConnectionKind::Ble, 52);
    add(L"通用无线设备", DeviceKind::Other, ConnectionKind::Hid, 30);
    devices[2].percent = 100; devices[2].approximate = true;
    devices[3].pinned = false;
    Config config;
    constexpr unsigned dpi = 192;
    Surface surface;
    Renderer renderer;
    Placement layout{0, 0, 4, 0, false};
    const int bar = barWidth(4, 0, false) * 2;
    if (!surface.resize(bar, 64) || !renderer.bar(surface, dpi, devices, layout, config, false, true) ||
        !png(surface, dir / L"preview_taskbar_transparent.png", dpi)) return false;
    config.backdrop = true;
    if (!renderer.bar(surface, dpi, devices, layout, config, false, true) ||
        !png(surface, dir / L"preview_taskbar_backdrop.png", dpi)) return false;
    std::vector<Hit> hits;
    auto save = [&](const wchar_t* file, Theme theme, bool settings) {
        config.theme = theme;
        FlyoutView view{devices, config, settings};
        return surface.resize(Renderer::FlyoutWidth * 2, static_cast<int>(Renderer::flyoutHeight(view)) * 2) &&
            renderer.flyout(surface, dpi, view, hits, true) && png(surface, dir / file, dpi);
    };
    return save(L"preview_flyout_light.png", Theme::Light, false) &&
           save(L"preview_flyout_settings.png", Theme::Light, true) &&
           save(L"preview_flyout_dark.png", Theme::Dark, false);
}
}

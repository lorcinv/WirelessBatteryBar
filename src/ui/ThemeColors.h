#pragma once
#include "core/DeviceModel.h"
#include <windows.h>
#include <d2d1.h>
namespace wbb {
inline D2D1_COLOR_F rgb(UINT32 hex, float alpha = 1) { return D2D1::ColorF(hex, alpha); }
inline bool darkTheme(Theme theme) {
    if (theme != Theme::System) return theme == Theme::Dark;
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}
struct Palette {
    bool dark;
    D2D1_COLOR_F ink, muted, icon, fill, hover, track, border, selected, accent, popup;
};
inline Palette colors(bool dark) {
    return dark ? Palette{true, rgb(0xF4F6F8), rgb(0xB9C2CE), rgb(0xDDE4EE), rgb(0xFFFFFF,.085f),
        rgb(0xFFFFFF,.15f), rgb(0xFFFFFF,.16f), rgb(0xFFFFFF,.09f), rgb(0x87C8FE,.18f), rgb(0xA0D0FA), rgb(0x262A30)}
        : Palette{false, rgb(0x18202B), rgb(0x475569), rgb(0x354253), rgb(0xFFFFFF,.72f),
        rgb(0xFFFFFF,.90f), rgb(0x192941,.15f), rgb(0x0F172A,.07f), rgb(0x0069B4,.13f), rgb(0x005D9B), rgb(0xF4F6FA)};
}
inline D2D1_COLOR_F levelColor(const DeviceReading& d, bool dark, int threshold) {
    if (d.charging) return rgb(dark ? 0x74AAC4 : 0x3B7EA1);
    if (d.percent < threshold) return rgb(dark ? 0xDF7A7A : 0xC24A4A);
    if (d.percent >= 50) return rgb(dark ? 0x7CB594 : 0x478E6B);
    if (d.percent > 20) return rgb(dark ? 0xCFA96E : 0xB3833A);
    return rgb(dark ? 0xD18A67 : 0xBC6A41);
}
}

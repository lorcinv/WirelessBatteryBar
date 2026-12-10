#include "TrayAndToast.h"
#include <shellapi.h>

namespace wbb {
namespace {
HICON batteryIcon() {
    DWORD pixels[32 * 32]{};
    for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 32; ++x) {
        if (x >= 3 && x <= 27 && y >= 8 && y <= 23) {
            if (x <= 5 || x >= 25 || y <= 10 || y >= 21) {
                if (!((x == 3 || x == 27) && (y == 8 || y == 23))) pixels[y * 32 + x] = 0xFFECF9FF;
            } else if (x >= 8 && x <= 19 && y >= 13 && y <= 18) pixels[y * 32 + x] = 0xFF48C68A;
        } else if (x >= 28 && x <= 29 && y >= 13 && y <= 18) pixels[y * 32 + x] = 0xFFECF9FF;
    }
    auto color = CreateBitmap(32, 32, 1, 32, pixels);
    DWORD maskBits[32]{};
    for (unsigned y = 0; y < 32; ++y) {
        auto* row = reinterpret_cast<unsigned char*>(maskBits) + y * 4;
        for (unsigned x = 0; x < 32; ++x)
            if (!pixels[y * 32 + x]) row[x / 8] |= static_cast<unsigned char>(1 << (7 - x % 8));
    }
    auto mask = CreateBitmap(32, 32, 1, 1, maskBits);
    ICONINFO info{TRUE, 0, 0, mask, color};
    auto icon = color && mask ? CreateIconIndirect(&info) : nullptr;
    if (color) DeleteObject(color);
    if (mask) DeleteObject(mask);
    return icon;
}
NOTIFYICONDATAW data(HWND owner) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof(n);
    n.hWnd = owner;
    n.uID = 1;
    return n;
}
}
TrayAndToast::TrayAndToast(HWND owner, UINT callback) : owner_(owner), callback_(callback), icon_(batteryIcon()) {}
TrayAndToast::~TrayAndToast() {
    if (installed_) { auto n = data(owner_); Shell_NotifyIconW(NIM_DELETE, &n); }
    if (icon_) DestroyIcon(icon_);
}
void TrayAndToast::install() {
    auto n = data(owner_);
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = callback_;
    n.hIcon = icon_ ? icon_ : LoadIconW(nullptr, IDI_INFORMATION);
    wcscpy_s(n.szTip, L"WirelessBatteryBar · 无线设备电量");
    installed_ = Shell_NotifyIconW(NIM_ADD, &n) || Shell_NotifyIconW(NIM_MODIFY, &n);
    if (installed_) { n.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &n); }
    completed();
}
void TrayAndToast::notify(std::wstring message) {
    pending_.push_back(std::move(message));
    flush();
}
void TrayAndToast::completed() {
    KillTimer(owner_, 4);
    showing_ = false;
    flush();
}
bool TrayAndToast::flush() {
    if (!installed_ || showing_ || pending_.empty()) return false;
    auto n = data(owner_);
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_WARNING | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(n.szInfoTitle, L"无线设备电量不足");
    wcsncpy_s(n.szInfo, pending_.front().c_str(), _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_MODIFY, &n)) return false;
    pending_.pop_front();
    showing_ = true;
    SetTimer(owner_, 4, 12500, nullptr);
    return true;
}
UINT TrayAndToast::menu(POINT point, const Config& config) const {
    auto menu = CreatePopupMenu();
    if (!menu) return 0;
    AppendMenuW(menu, MF_STRING, MenuCommand::Open, L"无线设备电量");
    SetMenuDefaultItem(menu, MenuCommand::Open, FALSE);
    AppendMenuW(menu, MF_STRING, MenuCommand::Refresh, L"立即刷新");
    AppendMenuW(menu, MF_STRING, MenuCommand::Settings, L"快捷设置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (config.backdrop ? MF_CHECKED : MF_UNCHECKED), MenuCommand::Backdrop, L"轻磨砂底板");
    AppendMenuW(menu, MF_STRING | (config.anchor == Anchor::TrayLeft ? MF_CHECKED : MF_UNCHECKED),
                MenuCommand::Position, L"移到托盘左侧");
    AppendMenuW(menu, MF_STRING, MenuCommand::Test, L"测试低电量弹窗");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MenuCommand::Exit, L"退出插件");
    SetForegroundWindow(owner_);
    const auto result = static_cast<UINT>(TrackPopupMenuEx(menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, point.x, point.y, owner_, nullptr));
    PostMessageW(owner_, WM_NULL, 0, 0);
    DestroyMenu(menu);
    return result;
}
}

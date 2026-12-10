#pragma once
#include "core/ConfigStore.h"
#include <windows.h>
#include <deque>

namespace wbb {
enum MenuCommand : UINT { Open = 200, Refresh, Settings, Backdrop, Position, Test, Exit };
class TrayAndToast {
public:
    TrayAndToast(HWND owner, UINT callback);
    ~TrayAndToast();
    void install();
    void notify(std::wstring message);
    void completed();
    bool flush();
    UINT menu(POINT point, const Config& config) const;
private:
    HWND owner_;
    UINT callback_;
    HICON icon_{};
    bool installed_{}, showing_{};
    std::deque<std::wstring> pending_;
};
}

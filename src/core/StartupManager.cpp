#include "StartupManager.h"
#include <windows.h>
#include <string>

namespace wbb {
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t value[] = L"WirelessBatteryBar";
bool startupEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, runKey, value, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
bool setStartup(bool enabled) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS status = ERROR_FILE_NOT_FOUND;
    if (enabled) {
        std::wstring path(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length && length < path.size()) {
            path.resize(length);
            path = L"\"" + path + L"\"";
            status = RegSetValueExW(key, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(path.c_str()),
                                    static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)));
        } else status = ERROR_BAD_PATHNAME;
    } else status = RegDeleteValueW(key, value);
    RegCloseKey(key);
    return status == ERROR_SUCCESS || (!enabled && status == ERROR_FILE_NOT_FOUND);
}
}

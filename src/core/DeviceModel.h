#pragma once
#include <algorithm>
#include <string>
#include <vector>
#include <cstdint>

namespace wbb {
enum class DeviceKind { Other, Mouse, Keyboard, Headset, Earbuds, Gamepad, Remote, Phone };
enum class ConnectionKind { Receiver, Bluetooth, Ble, XInput, Hid };
enum class LinkState { Offline, Online, Sleeping };
enum class Anchor { TaskbarLeft, TrayLeft };
enum class Theme { System, Light, Dark };

struct DeviceReading {
    std::wstring id;
    std::wstring name;
    DeviceKind kind = DeviceKind::Other;
    ConnectionKind connection = ConnectionKind::Receiver;
    LinkState link = LinkState::Offline;
    int percent = -1;
    bool charging = false;
    bool approximate = false;
    std::wstring source;
    uint64_t observedAt = 0;
    // ACK05's ADC reports charging voltage, not remaining capacity, below 100%.
    bool chargingVoltageOnly = false;
    int preChargePercent = -1;
    bool operator==(const DeviceReading&) const = default;
};

struct DeviceState : DeviceReading {
    bool pinned = true;
    std::wstring alias;
    DeviceState() = default;
    DeviceState(DeviceReading reading) : DeviceReading(std::move(reading)) {}
    const std::wstring& label() const { return alias.empty() ? name : alias; }
    bool operator==(const DeviceState&) const = default;
};

inline bool validPercent(int percent) { return percent >= 0 && percent <= 100; }
inline const wchar_t* connectionLabel(ConnectionKind link) {
    switch (link) {
    case ConnectionKind::Receiver: return L"2.4G";
    case ConnectionKind::Bluetooth: return L"蓝牙";
    case ConnectionKind::Ble: return L"BLE";
    case ConnectionKind::XInput: return L"XInput";
    case ConnectionKind::Hid: return L"HID";
    }
    return L"";
}
inline const wchar_t* linkLabel(LinkState state) {
    switch (state) {
    case LinkState::Online: return L"在线";
    case LinkState::Sleeping: return L"休眠";
    case LinkState::Offline: return L"离线";
    }
    return L"";
}
inline std::wstring percentLabel(const DeviceReading& device) {
    return validPercent(device.percent) ?
        (device.approximate ? L"≈" : L"") + std::to_wstring(device.percent) + L"%" : device.charging ? L"充电中" : L"--%";
}
inline bool taskbarReading(const DeviceState& device) {
    return device.pinned && device.link == LinkState::Online && (validPercent(device.percent) || device.charging);
}
inline int progressPercent(const DeviceReading& device) {
    if (validPercent(device.percent)) return device.percent;
    return device.charging ? (validPercent(device.preChargePercent) ? device.preChargePercent : 50) : -1;
}
inline std::wstring deviceStatus(const DeviceReading& device) {
    std::wstring text = connectionLabel(device.connection);
    if (device.charging) text += L" · 充电中";
    if (device.chargingVoltageOnly && validPercent(device.preChargePercent))
        text += L"（充前 " + std::to_wstring(device.preChargePercent) + L"%）";
    return text;
}
inline std::wstring chargingExplanation(const DeviceReading& device) {
    if (!device.chargingVoltageOnly) return {};
    std::wstring text = L"充电时设备仅上报充电电压，拔线后自动显示真实电量";
    if (validPercent(device.preChargePercent)) text += L"；充电前 " + std::to_wstring(device.preChargePercent) + L"%";
    return text;
}
}

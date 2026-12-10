#include "BluetoothPnpProvider.h"
#include "HidUtil.h"
#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <bluetoothapis.h>
#include <map>

namespace wbb {
namespace {
const DEVPROPKEY Battery{{0x104ea319,0x6ee2,0x4701,{0xbd,0x47,0x8d,0xdb,0xf4,0x25,0xbb,0xe5}},2};
const DEVPROPKEY Charging{Battery.fmtid,3};
const DEVPROPKEY Connected{{0x83da6326,0x97a6,0x4088,{0x94,0x53,0xa1,0x92,0x3f,0x57,0x3b,0x29}},15};
const DEVPROPKEY ClassOfDevice{{0x2bd67d8b,0x8beb,0x48d5,{0x87,0xe0,0x6c,0xda,0x34,0x28,0x04,0x0a}},10};

struct Property {
    DEVPROPTYPE type{};
    DWORD size{};
    alignas(wchar_t) unsigned char buffer[2048]{};
    std::wstring string() const {
        if (type != DEVPROP_TYPE_STRING && type != DEVPROP_TYPE_STRING_LIST) return {};
        auto result = std::wstring(reinterpret_cast<const wchar_t*>(buffer), size / sizeof(wchar_t));
        for (auto& c : result) if (c == L'\0') c = L' ';
        while (!result.empty() && result.back() == L' ') result.pop_back();
        return result;
    }
    template<class T>
    T as(DEVPROPTYPE expected, T fallback = {}) const {
        if (type != expected || size != sizeof(T)) return fallback;
        T result{};
        memcpy(&result, buffer, sizeof(result));
        return result;
    }
    bool boolean() const { return as<DEVPROP_BOOLEAN>(DEVPROP_TYPE_BOOLEAN) == DEVPROP_TRUE; }
    int level() const {
        if (type == DEVPROP_TYPE_BYTE) return as<unsigned char>(DEVPROP_TYPE_BYTE);
        if (type == DEVPROP_TYPE_UINT16) return as<unsigned short>(DEVPROP_TYPE_UINT16);
        return static_cast<int>(as<unsigned long>(DEVPROP_TYPE_UINT32, 255));
    }
};
std::set<uint64_t> connectedClassic() {
    std::set<uint64_t> result;
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
    HANDLE radio{};
    auto find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) return result;
    do {
        BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
        search.dwSize = sizeof(search);
        search.hRadio = radio;
        search.fReturnConnected = TRUE;
        BLUETOOTH_DEVICE_INFO info{sizeof(info)};
        if (auto devices = BluetoothFindFirstDevice(&search, &info)) {
            do { if (info.fConnected) result.insert(info.Address.ullLong); }
            while (BluetoothFindNextDevice(devices, &info));
            BluetoothFindDeviceClose(devices);
        }
        CloseHandle(radio);
    } while (BluetoothFindNextRadio(find, &radio));
    BluetoothFindRadioClose(find);
    return result;
}
bool isAddress(std::wstring_view value) {
    return value.size() == 12 && value.find_first_not_of(L"0123456789abcdefABCDEF") == value.npos;
}
std::wstring getAddress(std::wstring_view id) {
    if (auto pos = id.find(L"\\dev_"); pos != id.npos && isAddress(id.substr(pos + 5, 12)))
        return std::wstring(id.substr(pos + 5, 12));
    if (auto pos = id.rfind(L'&'); pos != id.npos && isAddress(id.substr(pos + 1, 12)))
        return std::wstring(id.substr(pos + 1, 12));
    const auto last = id.rfind(L'\\');
    for (size_t i = last == id.npos ? 0 : last + 1; i + 12 <= id.size(); ++i) {
        if (i && id[i - 1] != L'&' && id[i - 1] != L'\\') continue;
        if (i + 12 < id.size() && id[i + 12] != L'_' && id[i + 12] != L'&') continue;
        if (isAddress(id.substr(i, 12)) && id.substr(i, 12) != L"000000000000") return std::wstring(id.substr(i, 12));
    }
    return {};
}
}

std::vector<BluetoothDevice> mergeBluetoothNodes(const std::vector<BluetoothNode>& nodes) {
    std::map<std::wstring, std::wstring> containers;
    for (const auto& n : nodes) {
        if (!n.address.empty() && !n.container.empty()) containers.try_emplace(lower(n.address), lower(n.container));
    }
    struct Group { BluetoothDevice device; int nameRank = -1; int batteryRank = -1; bool activeBle = false; bool hasClassic = false; bool primary = false; };
    std::map<std::wstring, Group> groups;
    for (const auto& n : nodes) {
        const auto address = lower(n.address);
        const auto container = containers.find(address);
        const auto key = container != containers.end() ? container->second : n.container.empty() ? address : lower(n.container);
        if (key.empty()) continue;
        auto& group = groups[key];
        auto& d = group.device.reading;
        d.id = L"bt:" + key;
        const auto name = trimBluetoothName(n.name);
        const int rank = n.primary ? 3 : name != n.name ? 2 : 1;
        if (!name.empty() && rank > group.nameRank) { d.name = name; group.nameRank = rank; }
        const auto kind = classify(name, n.category, n.classOfDevice);
        if (d.kind == DeviceKind::Other || kind == DeviceKind::Phone || kind == DeviceKind::Remote || kind == DeviceKind::Earbuds)
            d.kind = kind;
        if (n.connected) d.link = LinkState::Online;
        const int batteryRank = (n.connected ? 2 : 0) + (n.primary ? 1 : 0);
        if (validPercent(n.percent) && batteryRank > group.batteryRank) {
            group.batteryRank = batteryRank;
            d.percent = n.percent;
            d.charging = n.connected && n.charging;
            d.source = L"Bluetooth PnP";
        }
        if (n.ble && !address.empty()) {
            const auto mac = wcstoull(address.c_str(), nullptr, 16);
            auto& addresses = group.device.bleAddresses;
            if (mac && std::ranges::find(addresses, mac) == addresses.end()) addresses.push_back(mac);
            group.activeBle |= n.connected;
        }
        group.hasClassic |= !n.ble;
        group.primary |= n.primary;
    }
    std::vector<BluetoothDevice> result;
    for (auto& [key, group] : groups) {
        auto& d = group.device.reading;
        if (d.name.empty() || (!group.primary && !validPercent(d.percent))) continue;
        d.connection = group.activeBle || !group.hasClassic ? ConnectionKind::Ble : ConnectionKind::Bluetooth;
        if (d.source.empty()) d.source = L"Bluetooth PnP";
        result.push_back(std::move(group.device));
    }
    return result;
}

std::vector<BluetoothDevice> BluetoothPnpProvider::poll(const Diagnostics& diagnostics) const {
    std::vector<BluetoothNode> nodes;
    const auto classic = connectedClassic();
    for (const auto enumerator : {L"BTHENUM", L"BTHLE", L"BTHHFENUM"}) {
        auto info = SetupDiGetClassDevsW(nullptr, enumerator, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (info == INVALID_HANDLE_VALUE) continue;
        for (DWORD i = 0;; ++i) {
            SP_DEVINFO_DATA node{sizeof(node)};
            if (!SetupDiEnumDeviceInfo(info, i, &node)) break;
            wchar_t iid[MAX_DEVICE_ID_LEN]{};
            if (CM_Get_Device_IDW(node.DevInst, iid, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) continue;
            const auto instance = lower(iid);
            const bool primary = instance.starts_with(L"bthle\\dev_") || instance.starts_with(L"bthenum\\dev_");
            auto property = [&](const DEVPROPKEY& key) {
                Property result;
                if (!SetupDiGetDevicePropertyW(info, &node, &key, &result.type, result.buffer,
                                              sizeof(result.buffer), &result.size, 0)) return Property{};
                return result;
            };
            const auto battery = property(Battery).level();
            if (!primary && !validPercent(battery) && !instance.starts_with(L"bthenum\\{")) continue;
            BluetoothNode reading;
            reading.primary = primary;
            reading.ble = instance.starts_with(L"bthle\\");
            reading.address = getAddress(instance);
            const auto container = property(DEVPKEY_Device_ContainerId).as<GUID>(DEVPROP_TYPE_GUID);
            if (container != GUID{}) reading.container = guidText(container);
            reading.name = property(DEVPKEY_Device_FriendlyName).string();
            if (reading.name.empty() && primary) reading.name = property(DEVPKEY_Device_DeviceDesc).string();
            reading.category = property(DEVPKEY_DeviceContainer_Category).string();
            reading.classOfDevice = property(ClassOfDevice).as<unsigned long>(DEVPROP_TYPE_UINT32);
            reading.connected = property(Connected).boolean() ||
                (!reading.ble && !reading.address.empty() && classic.contains(wcstoull(reading.address.c_str(), nullptr, 16)));
            reading.percent = validPercent(battery) ? battery : -1;
            reading.charging = property(Charging).boolean();
            if (diagnostics && (reading.primary || validPercent(reading.percent)))
                diagnostics(L"Bluetooth node: " + reading.name + (reading.ble ? L" [BLE]" : L" [Classic]") +
                    (reading.connected ? L" connected" : L" disconnected") +
                    (reading.percent < 0 ? L"; no PnP battery" : L"; PnP battery " + std::to_wstring(reading.percent) + L"%"));
            if (!reading.name.empty()) nodes.push_back(std::move(reading));
        }
        SetupDiDestroyDeviceInfoList(info);
    }
    return mergeBluetoothNodes(nodes);
}
}

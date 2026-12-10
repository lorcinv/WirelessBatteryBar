#include "HidUtil.h"
#include <setupapi.h>
#include <devpkey.h>
extern "C" {
#include <hidsdi.h>
}
#include <winioctl.h>
#include <hidclass.h>
#include <cwchar>
#include <objbase.h>
#include <cfgmgr32.h>

namespace wbb {
std::wstring hex(unsigned value, int digits) {
    wchar_t buffer[18]{};
    swprintf_s(buffer, L"%0*X", digits, value);
    return buffer;
}
std::wstring guidText(const GUID& guid) {
    wchar_t text[40]{};
    StringFromGUID2(guid, text, static_cast<int>(std::size(text)));
    return text;
}
std::wstring lower(std::wstring_view value) {
    std::wstring text(value);
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}
DeviceKind classify(std::wstring_view name, std::wstring_view category, unsigned long cod) {
    const auto n = lower(name), c = lower(category);
    const auto has = [&](std::wstring_view word) { return n.find(word) != n.npos; };
    const auto cat = [&](std::wstring_view word) { return c.find(word) != c.npos; };
    const auto major = (cod >> 8) & 31, minor = (cod >> 2) & 63;
    if (cat(L"phone") || major == 2 || has(L"一加") || has(L"iphone") || has(L"smartphone")) return DeviceKind::Phone;
    if (has(L"remote") || has(L"ack05") || cat(L"remote")) return DeviceKind::Remote;
    if (has(L"tws") || has(L"earbuds") || has(L"airpods") || has(L"buds")) return DeviceKind::Earbuds;
    if (has(L"gamepad") || has(L"8bitdo") || has(L"xbox") || has(L"dualsense") || cat(L"gaming")) return DeviceKind::Gamepad;
    if (has(L"headset") || has(L"headphones") || cat(L"headset") || (major == 4 && minor >= 1 && minor <= 6))
        return DeviceKind::Headset;
    if (has(L"keyboard") || has(L"qwerty") || cat(L"keyboard") || (major == 5 && (minor & 16)))
        return DeviceKind::Keyboard;
    if (has(L"mouse") || cat(L"mouse") || (major == 5 && (minor & 32))) return DeviceKind::Mouse;
    if (major == 5 && (minor == 1 || minor == 2)) return DeviceKind::Gamepad;
    return DeviceKind::Other;
}
std::wstring trimBluetoothName(std::wstring name) {
    const auto lowered = lower(name);
    for (const std::wstring_view suffix : {L" hands-free ag audio", L" hands-free ag", L" hands-free",
                                          L" avrcp transport", L" avrcp", L" stereo"}) {
        if (lowered.ends_with(suffix) && name.size() > suffix.size()) {
            name.resize(name.size() - suffix.size());
            break;
        }
    }
    return name;
}

struct DeviceSet {
    HDEVINFO value = INVALID_HANDLE_VALUE;
    ~DeviceSet() { if (value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(value); }
};
bool usbPresent(unsigned vid, unsigned pid) {
    auto enumerator = L"USB";
    ULONG size{};
    constexpr ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    if (CM_Get_Device_ID_List_SizeW(&size, enumerator, flags) != CR_SUCCESS || !size) return false;
    std::vector<wchar_t> ids(size);
    if (CM_Get_Device_ID_ListW(enumerator, ids.data(), size, flags) != CR_SUCCESS) return false;
    const auto prefix = L"usb\\vid_" + lower(hex(vid)) + L"&pid_" + lower(hex(pid)) + L"\\";
    for (const auto* id = ids.data(); *id; id += wcslen(id) + 1)
        if (lower(id).starts_with(prefix)) return true;
    return false;
}
std::vector<HidCollection> enumerateHid(bool allDetails, bool* gamepad) {
    std::vector<HidCollection> output;
    GUID hid{};
    HidD_GetHidGuid(&hid);
    DeviceSet set{SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (set.value == INVALID_HANDLE_VALUE) return output;
    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA iface{sizeof(iface)};
        if (!SetupDiEnumDeviceInterfaces(set.value, nullptr, &hid, index, &iface)) break;
        DWORD needed{};
        SetupDiGetDeviceInterfaceDetailW(set.value, &iface, nullptr, 0, &needed, nullptr);
        if (needed < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        Bytes memory(needed);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(memory.data());
        detail->cbSize = sizeof(*detail);
        SP_DEVINFO_DATA node{sizeof(node)};
        if (!SetupDiGetDeviceInterfaceDetailW(set.value, &iface, detail, needed, nullptr, &node)) continue;
        HidCollection c;
        c.path = detail->DevicePath;
        auto path = lower(c.path);
        const auto vid = path.find(L"vid_"), pid = path.find(L"pid_");
        if (vid != path.npos && pid != path.npos) {
            c.vid = static_cast<unsigned short>(wcstoul(path.c_str() + vid + 4, nullptr, 16));
            c.pid = static_cast<unsigned short>(wcstoul(path.c_str() + pid + 4, nullptr, 16));
        }
        const auto mi = path.find(L"&mi_");
        if (mi != path.npos) c.interfaceNumber = static_cast<int>(wcstoul(path.c_str() + mi + 4, nullptr, 16));
        c.usb = path.starts_with(L"\\\\?\\hid#vid_");
        const bool supported = c.vid == 0x373B || c.vid == 0x3554 || c.vid == 0x3710 || c.vid == 0x046D ||
            c.vid == 0x1532 || c.vid == 0x3151 || c.vid == 0x41E4 || c.vid == 0x28BD;
        if (!allDetails && !supported && (!gamepad || *gamepad)) continue;
        const HANDLE h = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        PHIDP_PREPARSED_DATA data{};
        HIDP_CAPS caps{};
        if (HidD_GetPreparsedData(h, &data)) {
            HidP_GetCaps(data, &caps);
            HidD_FreePreparsedData(data);
        }
        c.page = caps.UsagePage;
        c.usage = caps.Usage;
        c.input = caps.InputReportByteLength;
        c.output = caps.OutputReportByteLength;
        c.feature = caps.FeatureReportByteLength;
        if (gamepad && c.page == 1 && (c.usage == 4 || c.usage == 5)) *gamepad = true;
        if ((!allDetails && !supported) || !c.vid) { CloseHandle(h); continue; }
        wchar_t name[256]{};
        if ((allDetails || c.page >= 0xFF00) && HidD_GetProductString(h, name, sizeof(name))) c.name = name;
        CloseHandle(h);
        GUID container{};
        DEVPROPTYPE type{};
        if (SetupDiGetDevicePropertyW(set.value, &node, &DEVPKEY_Device_ContainerId, &type,
                                      reinterpret_cast<PBYTE>(&container), sizeof(container), nullptr, 0)
            && type == DEVPROP_TYPE_GUID && container != GUID{} && container != GUID{0, 0, 0, {255, 255, 255, 255, 255, 255, 255, 255}})
            c.key = guidText(container);
        else c.key = path;
        c.key = L"hid:" + hex(c.vid) + L":" + hex(c.pid) + L":" + c.key;
        output.push_back(std::move(c));
    }
    return output;
}

HidDevice::HidDevice(const HidCollection& c) : collection_(c) {
    handle_ = CreateFileW(c.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle_ != INVALID_HANDLE_VALUE) event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}
HidDevice::~HidDevice() {
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    if (event_) CloseHandle(event_);
}
void HidDevice::flush() const { HidD_FlushQueue(handle_); }
bool HidDevice::finish(OVERLAPPED& op, BOOL completed, DWORD& bytes, Clock::time_point until) const {
    if (completed) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
    if (WaitForSingleObject(event_, static_cast<DWORD>(std::max(1LL, remaining))) == WAIT_OBJECT_0)
        return GetOverlappedResult(handle_, &op, &bytes, FALSE) != FALSE;
    CancelIoEx(handle_, &op);
    GetOverlappedResult(handle_, &op, &bytes, TRUE);
    return false;
}
bool HidDevice::write(std::span<const unsigned char> frame, Clock::time_point until) const {
    if (frame.size() > collection_.output) return false;
    Bytes buffer(collection_.output);
    std::copy(frame.begin(), frame.end(), buffer.begin());
    OVERLAPPED op{};
    op.hEvent = event_;
    ResetEvent(event_);
    DWORD bytes{};
    return finish(op, WriteFile(handle_, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, &op), bytes, until)
        && bytes == buffer.size();
}
Bytes HidDevice::read(Clock::time_point until) const {
    Bytes buffer(collection_.input);
    OVERLAPPED op{};
    op.hEvent = event_;
    ResetEvent(event_);
    DWORD bytes{};
    if (!finish(op, ReadFile(handle_, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, &op), bytes, until))
        return {};
    buffer.resize(bytes);
    return buffer;
}
Bytes HidDevice::feature(std::span<const unsigned char> frame, Clock::time_point until, unsigned settleMs) const {
    if (frame.empty() || frame.size() > collection_.feature) return {};
    Bytes buffer(collection_.feature);
    std::copy(frame.begin(), frame.end(), buffer.begin());
    const auto size = static_cast<DWORD>(buffer.size());
    OVERLAPPED op{};
    op.hEvent = event_;
    ResetEvent(event_);
    DWORD bytes{};
    if (!finish(op, DeviceIoControl(handle_, IOCTL_HID_SET_FEATURE, buffer.data(), size, nullptr, 0, &bytes, &op), bytes, until))
        return {};
    Sleep(settleMs);
    std::fill(buffer.begin() + 1, buffer.end(), static_cast<unsigned char>(0));
    op = {};
    op.hEvent = event_;
    ResetEvent(event_);
    if (!finish(op, DeviceIoControl(handle_, IOCTL_HID_GET_FEATURE, nullptr, 0, buffer.data(), size, &bytes, &op), bytes, until))
        return {};
    // HIDClass's direct IOCTL reports the returned payload length; report ID remains in the first byte.
    if (bytes && bytes < buffer.size()) buffer.resize(bytes);
    return buffer;
}
DeviceReading hidReading(const HidCollection& c, DeviceKind kind, std::wstring source, int level, bool charging, LinkState state) {
    return {c.key, c.name.empty() ? hex(c.vid) + L":" + hex(c.pid) : c.name, kind, ConnectionKind::Receiver,
            state, level, charging, false, std::move(source)};
}
}

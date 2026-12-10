#include "HidBatteryIoctlProvider.h"
#include "HidUtil.h"
#include <setupapi.h>
#include <winioctl.h>
#include <initguid.h>
#include <batclass.h>

namespace wbb {
namespace {
template<class In, class Out>
bool get(HANDLE h, DWORD code, In& in, Out& out) {
    OVERLAPPED op{};
    op.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!op.hEvent) return false;
    DWORD size{};
    BOOL ok = DeviceIoControl(h, code, &in, sizeof(in), &out, sizeof(out), &size, &op);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(op.hEvent, 500) != WAIT_OBJECT_0) CancelIoEx(h, &op);
        ok = GetOverlappedResult(h, &op, &size, TRUE);
    }
    CloseHandle(op.hEvent);
    return ok && size > 0;
}
}
void HidBatteryIoctlProvider::poll(PollContext& ctx) {
    const auto set = SetupDiGetClassDevsW(&GUID_DEVICE_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA iface{sizeof(iface)};
        if (!SetupDiEnumDeviceInterfaces(set, nullptr, &GUID_DEVICE_BATTERY, i, &iface)) break;
        DWORD size{};
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &size, nullptr);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        Bytes mem(size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(mem.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, size, nullptr, nullptr)) continue;
        const auto path = lower(detail->DevicePath);
        if (!path.starts_with(L"\\\\?\\hid#") || path.find(L"acpi") != path.npos || path.find(L"ups") != path.npos) continue;
        const auto h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        ULONG timeout{}, tag{};
        if (get(h, IOCTL_BATTERY_QUERY_TAG, timeout, tag) && tag) {
            BATTERY_QUERY_INFORMATION request{tag, BatteryInformation, 0};
            BATTERY_INFORMATION info{};
            wchar_t name[128]{};
            BATTERY_WAIT_STATUS wait{tag, 0, 0, 0, 0};
            BATTERY_STATUS status{};
            if (get(h, IOCTL_BATTERY_QUERY_INFORMATION, request, info) &&
                !(info.Capabilities & (BATTERY_IS_SHORT_TERM | BATTERY_SYSTEM_BATTERY)) &&
                info.FullChargedCapacity && info.FullChargedCapacity != BATTERY_UNKNOWN_CAPACITY &&
                get(h, IOCTL_BATTERY_QUERY_STATUS, wait, status) && status.Capacity != BATTERY_UNKNOWN_CAPACITY) {
                request.InformationLevel = BatteryDeviceName;
                if (!get(h, IOCTL_BATTERY_QUERY_INFORMATION, request, name)) wcscpy_s(name, L"无线 HID 设备");
                name[std::size(name) - 1] = L'\0';
                const auto n = lower(name);
                if (n.find(L"ups") == n.npos && n.find(L"uninterruptible") == n.npos) {
                    const int percent = static_cast<int>(std::min(100ULL,
                        (100ULL * status.Capacity + info.FullChargedCapacity / 2) / info.FullChargedCapacity));
                    ctx.readings.push_back({L"battery:" + path, name, classify(name), ConnectionKind::Hid, LinkState::Online,
                        percent, (status.PowerState & BATTERY_CHARGING) != 0, false, L"HID Battery IOCTL"});
                }
            }
        }
        CloseHandle(h);
    }
    SetupDiDestroyDeviceInfoList(set);
}
}

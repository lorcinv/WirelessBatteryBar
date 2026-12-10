#include "XInputProvider.h"
#include "HidUtil.h"
#include <xinput.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Devices.Power.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace wbb {
void XInputProvider::poll(PollContext& ctx, bool hidGamepad) {
    std::vector<DeviceReading> coarse;
    const auto lib = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (lib) {
        using Query = DWORD (WINAPI*)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);
        const auto address = GetProcAddress(lib, "XInputGetBatteryInformation");
        Query query{};
        static_assert(sizeof(query) == sizeof(address));
        memcpy(&query, &address, sizeof(query));
        if (query) for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
            XINPUT_BATTERY_INFORMATION info{};
            if (query(i, BATTERY_DEVTYPE_GAMEPAD, &info) != ERROR_SUCCESS ||
                info.BatteryType == BATTERY_TYPE_DISCONNECTED || info.BatteryType == BATTERY_TYPE_WIRED ||
                info.BatteryType == BATTERY_TYPE_UNKNOWN || info.BatteryLevel > BATTERY_LEVEL_FULL) continue;
            static constexpr int levels[]{0, 20, 60, 100};
            coarse.push_back({L"xinput:" + std::to_wstring(i), L"Xbox 无线手柄 " + std::to_wstring(i + 1),
                DeviceKind::Gamepad, ConnectionKind::XInput, LinkState::Online, levels[info.BatteryLevel],
                false, true, L"XInputGetBatteryInformation"});
        }
        FreeLibrary(lib);
    }
    const bool knownGamepad = std::ranges::any_of(ctx.readings, [](const auto& d) {
        return d.kind == DeviceKind::Gamepad && d.link == LinkState::Online;
    });
    unsigned microsoftReports = 0;
    try {
        using namespace winrt::Windows::Gaming::Input;
        using winrt::Windows::System::Power::BatteryStatus;
        if (hidGamepad || knownGamepad || !coarse.empty()) for (const auto raw : RawGameController::RawGameControllers()) {
            auto provider = raw.try_as<IGameControllerBatteryInfo>();
            if (!provider) continue;
            const auto report = provider.TryGetBatteryReport();
            if (!report || report.Status() == BatteryStatus::NotPresent) continue;
            const auto current = report.RemainingCapacityInMilliwattHours(), full = report.FullChargeCapacityInMilliwattHours();
            if (!current || !full || full.Value() <= 0 || current.Value() < 0) continue;
            const auto pct = static_cast<int>(std::clamp((100LL * current.Value() + full.Value() / 2) / full.Value(), 0LL, 100LL));
            DeviceReading d{L"wgi:" + std::wstring(raw.NonRoamableId()), std::wstring(raw.DisplayName()),
                            DeviceKind::Gamepad, ConnectionKind::XInput, LinkState::Online, pct,
                            report.Status() == BatteryStatus::Charging, false, L"Windows.Gaming.Input"};
            if (raw.HardwareVendorId() == 0x045E) ++microsoftReports;
            ctx.readings.push_back(std::move(d));
        }
    } catch (const winrt::hresult_error&) {
        ctx.log(L"Windows.Gaming.Input unavailable");
    }
    for (auto& reading : coarse) {
        if (microsoftReports) { --microsoftReports; continue; }
        ctx.readings.push_back(std::move(reading));
    }
}
}

#include "BleGattProvider.h"
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <chrono>

namespace wbb {
using namespace winrt;
using namespace Windows::Devices::Bluetooth;
using namespace Windows::Devices::Bluetooth::GenericAttributeProfile;
using namespace Windows::Storage::Streams;
namespace {
template<class T>
T wait(Windows::Foundation::IAsyncOperation<T> const& operation, std::chrono::steady_clock::time_point deadline) {
    const auto left = std::chrono::duration_cast<Windows::Foundation::TimeSpan>(deadline - std::chrono::steady_clock::now());
    if (left > decltype(left)::zero() && operation.wait_for(left) == Windows::Foundation::AsyncStatus::Completed)
        return operation.GetResults();
    operation.Cancel();
    return T{nullptr};
}
}
void BleGattProvider::enrich(std::vector<BluetoothDevice>& devices, const Diagnostics& log, bool refresh) const {
    for (auto& entry : devices) {
        auto& reading = entry.reading;
        if (reading.link != LinkState::Online || (validPercent(reading.percent) && !refresh)) continue;
        for (const auto address : entry.bleAddresses) {
            try {
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
                const auto device = wait(BluetoothLEDevice::FromBluetoothAddressAsync(address), end);
                if (!device || device.ConnectionStatus() != BluetoothConnectionStatus::Connected) continue;
                const auto services = wait(device.GetGattServicesForUuidAsync(GattServiceUuids::Battery(), BluetoothCacheMode::Cached), end);
                if (!services || services.Status() != GattCommunicationStatus::Success) continue;
                for (const auto service : services.Services()) {
                    const auto chars = wait(service.GetCharacteristicsForUuidAsync(GattCharacteristicUuids::BatteryLevel(), BluetoothCacheMode::Cached), end);
                    if (!chars || chars.Status() != GattCommunicationStatus::Success) continue;
                    for (const auto characteristic : chars.Characteristics()) {
                        const auto result = wait(characteristic.ReadValueAsync(BluetoothCacheMode::Uncached), end);
                        if (!result || result.Status() != GattCommunicationStatus::Success || !result.Value().Length()) continue;
                        const auto level = DataReader::FromBuffer(result.Value()).ReadByte();
                        if (!validPercent(level)) continue;
                        reading.percent = level;
                        reading.connection = ConnectionKind::Ble;
                        reading.source = L"BLE GATT 180F/2A19";
                        break;
                    }
                    if (reading.source.starts_with(L"BLE GATT")) break;
                }
                if (reading.source.starts_with(L"BLE GATT")) break;
            } catch (const hresult_error&) {
                if (log) log(L"BLE GATT unavailable: " + reading.name);
            }
        }
    }
}
}

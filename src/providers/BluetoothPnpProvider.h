#pragma once
#include "IBatteryProvider.h"
#include <cstdint>
namespace wbb {
struct BluetoothNode {
    std::wstring name, address, container, category;
    unsigned long classOfDevice{};
    bool ble{}, connected{}, charging{}, primary{};
    int percent = -1;
};
struct BluetoothDevice {
    DeviceReading reading;
    std::vector<uint64_t> bleAddresses;
};
std::vector<BluetoothDevice> mergeBluetoothNodes(const std::vector<BluetoothNode>& nodes);
class BluetoothPnpProvider {
public:
    std::vector<BluetoothDevice> poll(const Diagnostics& diagnostics) const;
};
}

#pragma once
#include "BluetoothPnpProvider.h"
namespace wbb {
class BleGattProvider {
public:
    void enrich(std::vector<BluetoothDevice>& devices, const Diagnostics& diagnostics, bool refresh) const;
};
}

#pragma once
#include "DeviceModel.h"
#include <map>

namespace wbb {
class AlertManager {
public:
    std::vector<DeviceState> update(const std::vector<DeviceState>& devices, int threshold);
private:
    std::map<std::wstring, bool> alerted_;
};
}

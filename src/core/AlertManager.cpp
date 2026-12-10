#include "AlertManager.h"
#include <set>

namespace wbb {
std::vector<DeviceState> AlertManager::update(const std::vector<DeviceState>& devices, int threshold) {
    std::vector<DeviceState> alerts;
    std::set<std::wstring> online;
    for (const auto& device : devices) {
        if (device.link != LinkState::Online) continue;
        online.insert(device.id);
        if (device.charging || device.percent >= threshold + 5) {
            alerted_.erase(device.id);
        } else if (device.pinned && validPercent(device.percent) && device.percent < threshold
                   && !alerted_.contains(device.id)) {
            alerted_.emplace(device.id, true);
            alerts.push_back(device);
        }
    }
    std::erase_if(alerted_, [&](const auto& item) { return !online.contains(item.first); });
    return alerts;
}
}

#pragma once
#include "DeviceModel.h"
#include <filesystem>
#include <map>

namespace wbb {
struct DevicePreference {
    int pin = -1;
    std::wstring alias;
    bool operator==(const DevicePreference&) const = default;
};
struct Config {
    int lowBatteryThreshold = 10;
    int maxTaskbarDevices = 4;
    int offsetX = 0;
    int pollIntervalSeconds = 30;
    Anchor anchor = Anchor::TaskbarLeft;
    Theme theme = Theme::System;
    bool backdrop = false;
    bool offline = true;
    bool phones = false;
    bool startup = false;
    std::map<std::wstring, DevicePreference> preferences;
    std::map<std::wstring, DeviceReading> history;
    bool operator==(const Config&) const = default;
};
inline bool validPollInterval(int value) { return value == 15 || value == 30 || value == 60 || value == 120; }
class ConfigStore {
public:
    explicit ConfigStore(std::filesystem::path path = defaultPath());
    Config load() const;
    bool save(const Config& config) const;
    static std::filesystem::path defaultPath();
private:
    std::filesystem::path path_;
};
std::string utf8(std::wstring_view text);
std::wstring wide(std::string_view text);
void applyPreferences(DeviceState& device, const Config& config);
}

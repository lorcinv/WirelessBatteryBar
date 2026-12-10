#pragma once
#include "ConfigStore.h"
#include "providers/AtkBitmouseProvider.h"
#include "providers/XpPenAck05Provider.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace wbb {
class BatteryPoller {
public:
    explicit BatteryPoller(XpPenAck05Provider* listener = nullptr) : listener_(listener) {}
    std::vector<DeviceReading> poll(const Diagnostics& log = {}, bool force = false);
private:
    AtkBitmouseProvider bitmouse_;
    XpPenAck05Provider ownedAck_;
    XpPenAck05Provider* listener_{};
};
class BatteryService {
public:
    explicit BatteryService(std::function<void()> ready, std::function<std::vector<DeviceReading>(bool)> poll = {});
    ~BatteryService();
    void start();
    void refresh(bool deviceChange = false);
    void setPollInterval(int seconds);
    std::vector<DeviceReading> snapshot() const;
    bool busy() const;
private:
    void run();
    void realtimeUpdate();
    std::function<void()> ready_;
    std::function<std::vector<DeviceReading>(bool)> poll_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<DeviceReading> result_;
    Clock::time_point next_ = Clock::now();
    bool stopping_ = false;
    bool force_ = false;
    bool polling_ = false;
    int interval_ = 30;
    XpPenAck05Provider ack05_;
    std::thread thread_;
};
std::vector<DeviceState> updateDevices(const std::vector<DeviceReading>& readings, Config& config);
}

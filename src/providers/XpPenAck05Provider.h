#pragma once
#include "HidUtil.h"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace wbb {
struct Ack05Event {
    std::optional<int> percent;
    std::optional<bool> charging;
    LinkState link = LinkState::Online;
};
std::optional<Ack05Event> parseAck05(std::span<const unsigned char> packet);
class Ack05BatteryState {
public:
    void apply(DeviceReading& reading, const Ack05Event& event);
private:
    int lastUnpluggedPercent_ = -1;
};
class XpPenAck05Provider {
public:
    explicit XpPenAck05Provider(std::function<void()> changed = {});
    ~XpPenAck05Provider();
    static bool matches(const HidCollection& c);
    void sync(const std::vector<HidCollection>& collections);
    std::vector<DeviceReading> readings(unsigned waitMs = 0, const Diagnostics& log = {});
private:
    void run();
    void receive(std::span<const unsigned char> bytes, const HidCollection& c);
    void disconnected();
    std::function<void()> changed_;
    std::mutex mutex_;
    std::condition_variable received_;
    HidCollection collection_;
    DeviceReading latest_;
    Ack05BatteryState battery_;
    Bytes packet_;
    HANDLE stop_{}, reconfigure_{};
    std::thread thread_;
};
}

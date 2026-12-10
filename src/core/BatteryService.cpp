#include "BatteryService.h"
#include "providers/AulaByHidProvider.h"
#include "providers/BleGattProvider.h"
#include "providers/CompxAtkProvider.h"
#include "providers/HidBatteryIoctlProvider.h"
#include "providers/LogitechHidppProvider.h"
#include "providers/RazerHidProvider.h"
#include "providers/RongyuanHidProvider.h"
#include "providers/XInputProvider.h"
#include <roapi.h>

namespace wbb {
std::vector<DeviceReading> BatteryPoller::poll(const Diagnostics& log, bool force) {
    HidContext ctx;
    ctx.diagnostics = log;
    bool gamepad = false;
    ctx.collections = enumerateHid(static_cast<bool>(log), &gamepad);
    auto& ack = listener_ ? *listener_ : ownedAck_;
    ack.sync(ctx.collections);
    for (auto& d : ack.readings((force || log) ? 450 : 0, log)) {
        ctx.claimed.insert(d.id);
        ctx.readings.push_back(std::move(d));
    }
    if (force) bitmouse_.retryNow();
    bitmouse_.poll(ctx);
    AulaByHidProvider{}.poll(ctx);
    CompxAtkProvider{}.poll(ctx);
    LogitechHidppProvider{}.poll(ctx);
    RazerHidProvider{}.poll(ctx);
    RongyuanHidProvider{}.poll(ctx);
    auto bluetooth = BluetoothPnpProvider{}.poll(log);
    BleGattProvider{}.enrich(bluetooth, log, force);
    for (auto& entry : bluetooth) ctx.readings.push_back(std::move(entry.reading));
    XInputProvider{}.poll(ctx, gamepad);
    HidBatteryIoctlProvider{}.poll(ctx);
    if (log && usbPresent(0x045E, 0x02FE)) {
        const bool active = std::ranges::any_of(ctx.readings, [](const auto& d) {
            return d.link == LinkState::Online && d.connection == ConnectionKind::XInput;
        });
        log(active ? L"USB 045E:02FE Xbox Wireless Adapter for Windows | receiver present, see controller readings"
                   : L"USB 045E:02FE Xbox Wireless Adapter for Windows | receiver present, no controller battery report");
    }
    if (log) for (const auto& c : ctx.collections) {
        const bool unknown = (c.vid == 0x3151 && c.pid == 0x3020) || (c.vid == 0x056D && c.pid == 0x00B9);
        if (c.page < 0xFF00 && !unknown && c.vid != 0x045E && c.vid != 0x28BD) continue;
        std::wstring note;
        if (unknown) note = L" | no published battery protocol; no query sent";
        else if (AtkBitmouseProvider::matches(c)) note = L" | ATK BITMOUSE collection";
        else if (ctx.claimed.contains(c.key)) note = L" | another collection on this receiver supplied the reading";
        else note = L" | no battery reading from this collection";
        log(L"HID " + hex(c.vid) + L":" + hex(c.pid) + L" " + c.name + L" | usage " + hex(c.page) + L":" +
            hex(c.usage) + L" | in=" + std::to_wstring(c.input) + L" out=" + std::to_wstring(c.output) +
            L" feature=" + std::to_wstring(c.feature) + note);
    }
    return std::move(ctx.readings);
}
BatteryService::BatteryService(std::function<void()> ready, std::function<std::vector<DeviceReading>(bool)> poll)
    : ready_(std::move(ready)), poll_(std::move(poll)), ack05_([this] { realtimeUpdate(); }) {}
void BatteryService::start() { thread_ = std::thread(&BatteryService::run, this); }
BatteryService::~BatteryService() {
    { std::scoped_lock lock(mutex_); stopping_ = true; }
    changed_.notify_one();
    if (thread_.joinable()) thread_.join();
}
void BatteryService::refresh(bool deviceChange) {
    {
        std::scoped_lock lock(mutex_);
        const auto when = Clock::now() + std::chrono::milliseconds(deviceChange ? 120 : 0);
        if (!force_ || next_ > when || deviceChange) next_ = when;
        force_ = true;
    }
    changed_.notify_one();
}
void BatteryService::setPollInterval(int seconds) {
    if (!validPollInterval(seconds)) return;
    {
        std::scoped_lock lock(mutex_);
        if (interval_ == seconds) return;
        interval_ = seconds;
        if (!force_ && thread_.joinable()) next_ = Clock::now() + std::chrono::seconds(interval_);
    }
    changed_.notify_one();
}
namespace {
void replaceAck(std::vector<DeviceReading>& readings, std::vector<DeviceReading> latest) {
    std::erase_if(readings, [](const auto& d) { return d.source == L"XP-Pen ACK05 passive HID"; });
    for (auto& d : latest) readings.push_back(std::move(d));
}
}
void BatteryService::realtimeUpdate() {
    auto latest = ack05_.readings();
    {
        std::scoped_lock lock(mutex_);
        if (stopping_) return;
        replaceAck(result_, std::move(latest));
    }
    ready_();
}
std::vector<DeviceReading> BatteryService::snapshot() const {
    std::scoped_lock lock(mutex_);
    return result_;
}
bool BatteryService::busy() const { std::scoped_lock lock(mutex_); return force_ || polling_; }
void BatteryService::run() {
    const auto init = RoInitialize(RO_INIT_MULTITHREADED);
    BatteryPoller poller(&ack05_);
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        if (Clock::now() < next_) { changed_.wait_until(lock, next_); continue; }
        const bool force = force_;
        force_ = false;
        polling_ = true;
        next_ = Clock::now() + std::chrono::seconds(interval_);
        lock.unlock();
        auto output = poll_ ? poll_(force) : poller.poll({}, force);
        lock.lock();
        // Snapshot under the service lock so a real-time callback cannot be
        // overwritten by the older snapshot of a concurrent ordinary poll.
        replaceAck(output, ack05_.readings());
        polling_ = false;
        if (stopping_) break;
        if (force || result_ != output) {
            result_ = std::move(output);
            lock.unlock(); ready_(); lock.lock();
        }
    }
    lock.unlock();
    if (SUCCEEDED(init)) RoUninitialize();
}
std::vector<DeviceState> updateDevices(const std::vector<DeviceReading>& readings, Config& config) {
    std::map<std::wstring, DeviceReading> current;
    for (const auto& reading : readings) {
        if (reading.id.empty()) continue;
        auto [pos, created] = current.try_emplace(reading.id, reading);
        if (!created) {
            auto score = [](const auto& d) {
                return static_cast<int>(d.link) * 4 + (validPercent(d.percent) ? 2 : 0) + (!d.approximate ? 1 : 0);
            };
            const auto status = [](LinkState state) { return state == LinkState::Online ? 2 : state == LinkState::Sleeping ? 1 : 0; };
            const auto rank = [&](const auto& d) { return status(d.link) * 16 + score(d); };
            if (rank(reading) > rank(pos->second)) pos->second = reading;
        }
    }
    for (auto& [id, reading] : current) {
        auto previous = config.history.find(id);
        if (validPercent(reading.percent) && (reading.link == LinkState::Online || previous == config.history.end())) {
            auto saved = reading;
            saved.link = LinkState::Offline;
            saved.charging = false;
            saved.chargingVoltageOnly = false;
            saved.preChargePercent = -1;
            saved.observedAt = previous == config.history.end() ? 0 : previous->second.observedAt;
            if (previous == config.history.end() || saved != previous->second)
                saved.observedAt = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count());
            config.history[id] = std::move(saved);
        } else if (previous != config.history.end() && reading.link != LinkState::Online) {
            // Previously verified readings take precedence over stale Windows cache.
            reading.percent = previous->second.percent;
            reading.approximate = previous->second.approximate;
            reading.observedAt = previous->second.observedAt;
        }
    }
    for (const auto& [id, cached] : config.history) current.try_emplace(id, cached);
    // Keep online devices independent. Only presentation records for away Bluetooth
    // devices with the same original name are folded; stored identities/preferences survive.
    std::map<std::wstring, std::wstring> awayNames;
    std::set<std::wstring> suppressed;
    const auto bluetooth = [](const auto& d) {
        return d.connection == ConnectionKind::Bluetooth || d.connection == ConnectionKind::Ble;
    };
    for (const auto& [id, reading] : current) {
        if (!bluetooth(reading) || reading.link == LinkState::Online) continue;
        if (!validPercent(reading.percent) && std::ranges::any_of(current, [&](const auto& entry) {
            return entry.second.link == LinkState::Online && entry.second.connection == ConnectionKind::Receiver &&
                entry.second.name == reading.name;
        })) { suppressed.insert(id); continue; }
        auto [it, inserted] = awayNames.try_emplace(reading.name, id);
        if (inserted) continue;
        const auto rank = [](const auto& d) { return std::pair{validPercent(d.percent), d.observedAt}; };
        if (rank(reading) > rank(current.at(it->second))) {
            suppressed.insert(it->second); it->second = id;
        } else suppressed.insert(id);
    }
    std::vector<DeviceState> result;
    result.reserve(current.size());
    for (auto& [id, reading] : current) {
        if (suppressed.contains(id)) continue;
        DeviceState state(std::move(reading));
        applyPreferences(state, config);
        result.push_back(std::move(state));
    }
    std::stable_sort(result.begin(), result.end(), [](const DeviceState& a, const DeviceState& b) {
        const auto order = [](const auto& d) {
            return std::pair{d.link != LinkState::Online, d.connection != ConnectionKind::Receiver};
        };
        return order(a) < order(b);
    });
    return result;
}
}

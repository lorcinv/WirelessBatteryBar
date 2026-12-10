#include "XpPenAck05Provider.h"

namespace wbb {
std::optional<Ack05Event> parseAck05(std::span<const unsigned char> p) {
    if (p.size() < 4 || p[0] != 2) return {};
    if (p[1] == 0xF2 && p[2] == 1 && p.size() >= 5 && p[3] <= 100 && p[4] <= 1)
        return Ack05Event{p[3], p[4] == 1, LinkState::Online};
    if (p[1] == 0xF8 && p[2] == 2 && p[3] <= 1)
        return Ack05Event{{}, {}, p[3] ? LinkState::Online : LinkState::Sleeping};
    return {};
}
void Ack05BatteryState::apply(DeviceReading& reading, const Ack05Event& event) {
    reading.link = event.link;
    if (event.percent && event.charging) {
        reading.charging = *event.charging;
        reading.approximate = false;
        // ACK05 measures terminal voltage while charging; CV phase reaches 4.20V (reports 100 while charging=1)
        // around ~80% real SoC, so keep "充电中" until charging=0 (charge cutoff or unplug).
        reading.chargingVoltageOnly = reading.charging;
        reading.preChargePercent = reading.charging ? lastUnpluggedPercent_ : -1;
        reading.percent = reading.chargingVoltageOnly ? -1 : *event.percent;
        if (!reading.charging) lastUnpluggedPercent_ = *event.percent;
    }
    if (event.link != LinkState::Online) {
        if (reading.chargingVoltageOnly) reading.percent = lastUnpluggedPercent_;
        reading.charging = false;
        reading.chargingVoltageOnly = false;
        reading.preChargePercent = -1;
    }
}
XpPenAck05Provider::XpPenAck05Provider(std::function<void()> changed) : changed_(std::move(changed)) {
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    reconfigure_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}
XpPenAck05Provider::~XpPenAck05Provider() {
    if (stop_) SetEvent(stop_);
    if (thread_.joinable()) thread_.join();
    if (stop_) CloseHandle(stop_);
    if (reconfigure_) CloseHandle(reconfigure_);
}
bool XpPenAck05Provider::matches(const HidCollection& c) {
    return c.vid == 0x28BD && c.pid == 0x0202 && c.page == 0xFF0A && c.usage == 1 && c.input >= 5;
}
void XpPenAck05Provider::sync(const std::vector<HidCollection>& collections) {
    const auto found = std::ranges::find_if(collections, matches);
    bool change = false;
    {
        std::scoped_lock lock(mutex_);
        const HidCollection next = found == collections.end() ? HidCollection{} : *found;
        change = collection_.path != next.path;
        collection_ = next;
    }
    if (stop_ && reconfigure_ && !thread_.joinable()) thread_ = std::thread(&XpPenAck05Provider::run, this);
    // Also retries an earlier sharing/open failure after a device notification or polling cycle.
    if (change || found != collections.end()) SetEvent(reconfigure_);
}
std::vector<DeviceReading> XpPenAck05Provider::readings(unsigned waitMs, const Diagnostics& log) {
    std::unique_lock lock(mutex_);
    if (waitMs && !collection_.path.empty() && !validPercent(latest_.percent) && !latest_.charging)
        received_.wait_for(lock, std::chrono::milliseconds(waitMs), [&] { return validPercent(latest_.percent) || latest_.charging; });
    if (log && !collection_.path.empty()) {
        std::wstring line = L"XP-Pen ACK05 28BD:0202 FF0A:0001 | read-only shared OVERLAPPED | ";
        if (packet_.empty()) line += L"no passive packet in capture window (no write sent)";
        else {
            line += L"packet=";
            for (const auto byte : packet_) line += hex(byte, 2) + L" ";
            line += L"| " + percentLabel(latest_) + L" | " + linkLabel(latest_.link);
        }
        log(line);
    }
    return latest_.id.empty() ? std::vector<DeviceReading>{} : std::vector{latest_};
}
void XpPenAck05Provider::receive(std::span<const unsigned char> bytes, const HidCollection& c) {
    const auto event = parseAck05(bytes);
    if (!event) return;
    {
        std::scoped_lock lock(mutex_);
        if (collection_.path != c.path) return;
        if (latest_.id != c.key) {
            latest_ = {c.key, L"Shortcut Remote", DeviceKind::Remote,
                ConnectionKind::Receiver, LinkState::Online, -1, false, false, L"XP-Pen ACK05 passive HID"};
            battery_ = {};
        }
        battery_.apply(latest_, *event);
        packet_.assign(bytes.begin(), bytes.end());
    }
    received_.notify_all();
    if (changed_) changed_();
}
void XpPenAck05Provider::disconnected() {
    bool changed = false;
    {
        std::scoped_lock lock(mutex_);
        if (!latest_.id.empty() && latest_.link != LinkState::Offline) {
            battery_.apply(latest_, Ack05Event{{}, {}, LinkState::Offline}); changed = true;
        }
    }
    if (changed && changed_) changed_();
}
void XpPenAck05Provider::run() {
    HANDLE device = INVALID_HANDLE_VALUE;
    const HANDLE complete = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!complete) return;
    OVERLAPPED operation{};
    operation.hEvent = complete;
    bool pending = false;
    HidCollection active;
    Bytes buffer;
    const auto cancel = [&] {
        if (device != INVALID_HANDLE_VALUE) {
            if (pending) { CancelIoEx(device, &operation); DWORD ignored{}; GetOverlappedResult(device, &operation, &ignored, TRUE); }
            CloseHandle(device); device = INVALID_HANDLE_VALUE;
        }
        pending = false;
    };
    while (true) {
        if (device != INVALID_HANDLE_VALUE && !pending) {
            ResetEvent(complete);
            DWORD size{};
            if (ReadFile(device, buffer.data(), static_cast<DWORD>(buffer.size()), &size, &operation)) {
                if (size) receive(std::span(buffer).first(size), active);
                continue;
            }
            if (GetLastError() == ERROR_IO_PENDING) pending = true;
            else { cancel(); disconnected(); }
        }
        const HANDLE waits[]{stop_, reconfigure_, complete};
        const DWORD status = WaitForMultipleObjects(pending ? 3 : 2, waits, FALSE, INFINITE);
        if (status == WAIT_OBJECT_0 || status == WAIT_FAILED) break;
        if (status == WAIT_OBJECT_0 + 1) {
            HidCollection next;
            { std::scoped_lock lock(mutex_); next = collection_; }
            if (next.path == active.path && device != INVALID_HANDLE_VALUE) continue;
            cancel();
            if (next.path != active.path) disconnected();
            active = next;
            if (!active.path.empty()) {
                // Intentionally never use HidDevice: that generic helper opens READ | WRITE.
                device = CreateFileW(active.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
                buffer.resize(active.input);
            }
        } else if (status == WAIT_OBJECT_0 + 2) {
            DWORD size{};
            const BOOL ok = GetOverlappedResult(device, &operation, &size, FALSE);
            pending = false;
            if (ok && size) receive(std::span(buffer).first(size), active);
            else if (!ok) { cancel(); disconnected(); }
        }
    }
    cancel(); CloseHandle(complete);
}
}

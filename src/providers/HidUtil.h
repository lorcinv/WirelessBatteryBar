#pragma once
#include "IBatteryProvider.h"
#include <windows.h>
#include <chrono>
#include <optional>
#include <set>
#include <span>

namespace wbb {
using Bytes = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;
struct HidCollection {
    std::wstring path, key, name;
    unsigned short vid{}, pid{}, page{}, usage{}, input{}, output{}, feature{};
    int interfaceNumber = -1;
    bool usb = false;
};
std::vector<HidCollection> enumerateHid(bool allDetails, bool* gamepad = nullptr);
bool usbPresent(unsigned vid, unsigned pid);
std::wstring hex(unsigned value, int digits = 4);
std::wstring guidText(const GUID& id);
std::wstring lower(std::wstring_view value);
DeviceKind classify(std::wstring_view name, std::wstring_view category = {}, unsigned long classOfDevice = 0);
std::wstring trimBluetoothName(std::wstring name);
struct HidContext : PollContext {
    std::vector<HidCollection> collections;
    std::set<std::wstring> claimed;
};
class IHidProvider {
public:
    virtual ~IHidProvider() = default;
    virtual void poll(HidContext& context) = 0;
};
class HidDevice {
public:
    explicit HidDevice(const HidCollection& collection);
    ~HidDevice();
    HidDevice(const HidDevice&) = delete;
    HidDevice& operator=(const HidDevice&) = delete;
    explicit operator bool() const { return handle_ != INVALID_HANDLE_VALUE && event_; }
    void flush() const;
    bool write(std::span<const unsigned char> frame, Clock::time_point until) const;
    Bytes read(Clock::time_point until) const;
    Bytes feature(std::span<const unsigned char> frame, Clock::time_point until, unsigned settleMs = 15) const;
private:
    bool finish(OVERLAPPED& operation, BOOL completed, DWORD& bytes, Clock::time_point until) const;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    HANDLE event_ = nullptr;
    const HidCollection& collection_;
};
template<class Match>
Bytes transact(const HidDevice& device, std::span<const unsigned char> frame, int timeoutMs, Match match) {
    const auto until = Clock::now() + std::chrono::milliseconds(timeoutMs);
    device.flush();
    if (!device.write(frame, until)) return {};
    while (Clock::now() < until) {
        auto response = device.read(until);
        if (response.empty()) break;
        if (match(response)) return response;
    }
    return {};
}
DeviceReading hidReading(const HidCollection& c, DeviceKind kind, std::wstring source,
                         int level = -1, bool charging = false, LinkState state = LinkState::Online);
}

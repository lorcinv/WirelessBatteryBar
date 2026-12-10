#pragma once
#include "core/DeviceModel.h"
#include <functional>
#include <string_view>

namespace wbb {
using Diagnostics = std::function<void(std::wstring_view)>;
struct PollContext {
    std::vector<DeviceReading> readings;
    Diagnostics diagnostics;
    void log(std::wstring_view message) const { if (diagnostics) diagnostics(message); }
};
class IBatteryProvider {
public:
    virtual ~IBatteryProvider() = default;
    virtual void poll(PollContext& context) = 0;
};
}

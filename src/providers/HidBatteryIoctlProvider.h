#pragma once
#include "IBatteryProvider.h"
namespace wbb {
class HidBatteryIoctlProvider final : public IBatteryProvider {
public:
    void poll(PollContext& context) override;
};
}

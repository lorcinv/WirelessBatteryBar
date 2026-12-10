#pragma once
#include "IBatteryProvider.h"
namespace wbb {
class XInputProvider {
public:
    void poll(PollContext& context, bool hidGamepad);
};
}

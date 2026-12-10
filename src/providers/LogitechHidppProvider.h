#pragma once
#include "HidUtil.h"
namespace wbb {
class LogitechHidppProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
};
}

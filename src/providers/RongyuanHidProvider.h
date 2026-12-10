#pragma once
#include "HidUtil.h"
namespace wbb {
class RongyuanHidProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
};
}

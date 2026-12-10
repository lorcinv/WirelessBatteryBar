#pragma once
#include "HidUtil.h"
namespace wbb {
class RazerHidProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
};
}

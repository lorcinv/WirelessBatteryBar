#pragma once
#include "HidUtil.h"
namespace wbb {
class CompxAtkProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
};
}

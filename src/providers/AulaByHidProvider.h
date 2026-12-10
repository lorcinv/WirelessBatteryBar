#pragma once
#include "HidUtil.h"
namespace wbb {
class AulaByHidProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
};
}

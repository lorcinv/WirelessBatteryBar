#pragma once
#include "HidUtil.h"
#include <map>
namespace wbb {
class AtkBitmouseProvider final : public IHidProvider {
public:
    void poll(HidContext& context) override;
    void retryNow() { retry_.clear(); }
    static bool matches(const HidCollection& c);
private:
    std::map<std::wstring, Clock::time_point> retry_;
};
}

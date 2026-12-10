#include "AulaByHidProvider.h"
#include "HidProtocols.h"

namespace wbb {
void AulaByHidProvider::poll(HidContext& ctx) {
    for (const auto& c : ctx.collections) {
        const bool known = (c.vid == 0x3554 && (c.pid == 0xFA09 || c.pid == 0xFB40)) ||
                           (c.vid == 0x41E4 && c.pid == 0x2001);
        if (!known || (c.page != 0xFF02 && c.page != 0xFF04) || c.usage != 2 ||
            c.input != 20 || c.output != 20 || ctx.claimed.contains(c.key)) continue;
        HidDevice device(c);
        if (!device) continue;
        const auto matches = [](auto& data) { return protocol::byLevel(data).has_value(); };
        auto data = transact(device, protocol::byRequest(false), 1300, matches);
        if (data.empty()) data = transact(device, protocol::byRequest(true), 1300, matches);
        if (auto battery = protocol::byLevel(data)) {
            ctx.readings.push_back(hidReading(c, DeviceKind::Keyboard, L"AULA BY", battery->first, battery->second));
            ctx.claimed.insert(c.key);
        }
    }
}
}

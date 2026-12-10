#include "CompxAtkProvider.h"
#include "HidProtocols.h"

namespace wbb {
void CompxAtkProvider::poll(HidContext& ctx) {
    for (const auto& c : ctx.collections) {
        if ((c.vid != 0x373B && c.vid != 0x3554 && c.vid != 0x3710) || c.page != 0xFF02 || c.usage != 2 ||
            c.input != 17 || c.output != 17 || ctx.claimed.contains(c.key) ||
            (c.vid == 0x3554 && c.pid == 0xFA09)) continue;
        HidDevice device(c);
        if (!device) continue;
        const auto state = transact(device, protocol::compxRequest(3), 350,
            [](auto& packet) { return protocol::compxLink(packet).has_value(); });
        const auto linked = protocol::compxLink(state);
        if (linked == false) {
            ctx.readings.push_back(hidReading(c, DeviceKind::Mouse, L"CompX Report-8", -1, false, LinkState::Sleeping));
            ctx.claimed.insert(c.key);
            continue;
        }
        const auto reply = transact(device, protocol::compxRequest(4), 550,
            [](auto& packet) { return protocol::compxLevel(packet).has_value(); });
        if (auto battery = protocol::compxLevel(reply)) {
            ctx.readings.push_back(hidReading(c, DeviceKind::Mouse, L"CompX Report-8", battery->first, battery->second));
            ctx.claimed.insert(c.key);
        }
    }
}
}

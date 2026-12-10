#include "AtkBitmouseProvider.h"
#include "HidProtocols.h"

namespace wbb {
bool AtkBitmouseProvider::matches(const HidCollection& c) {
    constexpr unsigned short ids[]{0x1216, 0x1263, 0x1264, 0x12DC, 0x133F};
    return c.vid == 0x373B && std::ranges::find(ids, c.pid) != std::end(ids) &&
           c.page == 0xFF05 && c.usage == 1 && c.output >= 64 && c.input >= 8;
}
void AtkBitmouseProvider::poll(HidContext& ctx) {
    std::set<std::wstring> present;
    for (const auto& c : ctx.collections) {
        if (!matches(c) || !present.insert(c.key).second) continue;
        ctx.claimed.insert(c.key);
        std::optional<int> level, charging;
        const auto retry = retry_.find(c.key);
        if (retry == retry_.end() || Clock::now() >= retry->second) {
            HidDevice device(c);
            if (device) {
                const auto query = [&](unsigned char cmd) {
                    auto r = transact(device, protocol::bitmouseRequest(cmd), 700,
                        [cmd](auto& data) { return protocol::bitmouseMatches(data, cmd); });
                    return protocol::bitmouseReply(r, cmd);
                };
                level = query(7);
                if (level) charging = query(0x0F);
            }
            if (level) retry_.erase(c.key);
            else retry_[c.key] = Clock::now() + std::chrono::seconds(60);
        }
        auto entry = hidReading(c, DeviceKind::Mouse, L"ATK BITMOUSE " + hex(c.vid) + L":" + hex(c.pid),
                                level.value_or(-1), charging == 1, level ? LinkState::Online : LinkState::Sleeping);
        if (c.name.empty() && c.pid == 0x1216) entry.name = L"NK mouse NANO dongle";
        ctx.log(entry.source + (level ? L": reply " + std::to_wstring(*level) + L"%" : L": no battery reply; asleep/backoff"));
        ctx.readings.push_back(std::move(entry));
    }
    std::erase_if(retry_, [&](const auto& item) { return !present.contains(item.first); });
}
}

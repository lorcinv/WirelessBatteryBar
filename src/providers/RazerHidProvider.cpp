#include "RazerHidProvider.h"
#include "HidProtocols.h"

namespace wbb {
void RazerHidProvider::poll(HidContext& ctx) {
    for (const auto& c : ctx.collections) {
        if (c.vid != 0x1532 || c.feature != 91 || ctx.claimed.contains(c.key)) continue;
        HidDevice device(c);
        if (!device) continue;
        const auto get = [&](unsigned char tid, unsigned char command) {
            const auto request = protocol::razerRequest(tid, command);
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto result = device.feature(request, Clock::now() + std::chrono::milliseconds(300), attempt ? 40 : 15);
                if (auto value = protocol::razerValue(result, tid, command)) return value;
                if (result.empty()) break;
            }
            return std::optional<unsigned char>{};
        };
        constexpr unsigned char transactions[]{0x1F, 0x3F, 0xFF, 0x08, 0x9F};
        for (const auto tid : transactions) {
            const auto value = get(tid, 0x80);
            if (!value) continue;
            const auto kind = classify(c.name);
            ctx.readings.push_back(hidReading(c, kind, L"Razer feature 07:80", (*value * 100 + 127) / 255, get(tid, 0x84) == 1));
            ctx.claimed.insert(c.key);
            break;
        }
    }
}
}

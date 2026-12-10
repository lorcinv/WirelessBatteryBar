#include "RongyuanHidProvider.h"
#include "HidProtocols.h"

namespace wbb {
void RongyuanHidProvider::poll(HidContext& ctx) {
    constexpr unsigned short receivers[]{
        0x4011, 0x4014, 0x4017, 0x4021, 0x4027, 0x402D, 0x4038, 0x5006, 0x5007, 0x5008, 0x5020,
        0x5026, 0x502B, 0x5031, 0x5037, 0x5038, 0x503D, 0x503F, 0x5040, 0x5042, 0x5045, 0x504B,
        0x504E, 0x5050, 0x5052, 0x5055, 0x505A
    };
    for (const auto& c : ctx.collections) {
        if (c.vid != 0x3151 || c.pid == 0x3020 || std::ranges::find(receivers, c.pid) == std::end(receivers) ||
            c.interfaceNumber != 2 || c.page != 0xFFFF || c.usage != 2 || c.feature < 7 || ctx.claimed.contains(c.key))
            continue;
        HidDevice device(c);
        if (!device) continue;
        constexpr std::array<unsigned char, 2> request{0, 0xF7};
        for (int attempt = 0; attempt < 3; ++attempt) {
            auto data = device.feature(request, Clock::now() + std::chrono::milliseconds(300), 30);
            auto levels = protocol::rongyuanLevels(data);
            if (!levels) continue;
            for (size_t slot = 0; slot < levels->size(); ++slot) {
                const int percent = (*levels)[slot];
                const bool keyboard = slot == 0;
                auto reading = hidReading(c, keyboard ? DeviceKind::Keyboard : DeviceKind::Mouse,
                    L"Rongyuan F7", percent, false, percent < 0 ? LinkState::Sleeping : LinkState::Online);
                reading.id += keyboard ? L":keyboard" : L":mouse";
                reading.name += keyboard ? L" · 键盘" : L" · 鼠标";
                ctx.readings.push_back(std::move(reading));
            }
            ctx.claimed.insert(c.key);
            break;
        }
    }
}
}

#include "LogitechHidppProvider.h"
#include "HidProtocols.h"

namespace wbb {
namespace {
int voltageLevel(int mv) {
    constexpr std::pair<int, int> reference[]{{3500,0},{3579,2},{3646,5},{3671,10},{3717,20},{3751,30},
        {3778,40},{3811,50},{3859,60},{3922,70},{3989,80},{4067,90},{4186,100}};
    for (size_t i = 1; i < std::size(reference); ++i) {
        const auto [high, pct] = reference[i];
        const auto [low, prior] = reference[i - 1];
        if (mv <= high) return prior + (pct - prior) * (std::max(low, mv) - low) / (high - low);
    }
    return 100;
}
}
void LogitechHidppProvider::poll(HidContext& ctx) {
    for (const auto& c : ctx.collections) {
        if (c.vid != 0x046D || c.input < 7 || (c.output != 7 && c.output != 20) ||
            !(c.page == 0xFF00 || c.page == 0xFF43) || (c.output == 7 &&
              c.usage != 1 && c.usage != 0x0301) ||
            (c.output == 20 && c.usage != 2 && c.usage != 0x0202 && c.usage != 0x0302)) continue;
        const bool receiver = (c.pid >= 0xC500 && c.pid <= 0xC5FF) || lower(c.name).find(L"receiver") != std::wstring::npos;
        const auto better = std::find_if(ctx.collections.begin(), ctx.collections.end(), [&](const HidCollection& other) {
            return other.key == c.key && other.output == 20 &&
                   ((other.page == 0xFF00 && other.usage == 2) ||
                    (other.page == 0xFF43 && (other.usage == 0x0202 || other.usage == 0x0302)));
        });
        if (c.output == 7 && better != ctx.collections.end()) continue;
        HidDevice device(c);
        if (!device) continue;
        constexpr unsigned char receivers[]{1, 2, 3, 4, 5, 6};
        constexpr unsigned char direct[]{0xFF};
        const auto slots = receiver ? std::span<const unsigned char>(receivers) : std::span<const unsigned char>(direct);
        unsigned char softwareId = 9;
        for (const auto slot : slots) {
            const auto id = c.key + L":" + std::to_wstring(slot);
            if (ctx.claimed.contains(id)) continue;
            const auto request = [&](unsigned char feature, unsigned char fn, unsigned char hi = 0, unsigned char lo = 0) {
                softwareId = softwareId == 15 ? 9 : static_cast<unsigned char>(softwareId + 1);
                const auto command = static_cast<unsigned char>((fn << 4) | softwareId);
                const unsigned char report = c.output == 20 ? 0x11 : 0x10;
                const std::array<unsigned char, 7> frame{report, slot, feature, command, hi, lo, 0};
                return transact(device, frame, 140, [&](auto& r) {
                    if (r.size() < 7 || (r[0] != 0x10 && r[0] != 0x11) || r[1] != slot) return false;
                    return (r[2] == feature && r[3] == command) ||
                           ((r[2] == 0xFF || r[2] == 0x8F) && r[3] == feature && r[4] == command);
                });
            };
            auto reading = hidReading(c, classify(c.name), L"Logitech HID++ 2.0");
            reading.id = id;
            if (receiver) reading.name += L" · " + std::to_wstring(slot);
            if (!c.usb) reading.connection = ConnectionKind::Bluetooth;
            struct Feature { unsigned char low, function; };
            for (const auto f : {Feature{4, 1}, Feature{0, 0}, Feature{1, 0}}) {
                const auto index = request(0, 0, 0x10, f.low);
                if (index.empty()) break;
                if (index[2] != 0 || !index[4]) continue;
                const auto value = request(index[4], f.function);
                if (value.size() < 7 || value[2] != index[4]) continue;
                if (f.low == 1) {
                    const int mv = value[4] * 256 + value[5];
                    if (mv < 2500 || mv > 5000) continue;
                    reading.percent = voltageLevel(mv);
                    reading.approximate = true;
                    reading.charging = (value[6] & 0x80) != 0;
                } else {
                    reading.percent = value[4];
                    reading.charging = value[6] >= 1 && value[6] <= (f.low ? 3 : 4);
                    if (f.low && value[4] == 0 && value[5]) {
                        const auto flags = value[5];
                        reading.percent = flags & 8 ? 100 : flags & 4 ? 60 : flags & 2 ? 20 : 5;
                        reading.approximate = true;
                    }
                }
                if (validPercent(reading.percent)) {
                    ctx.readings.push_back(std::move(reading));
                    ctx.claimed.insert(c.key);
                    ctx.claimed.insert(id);
                    break;
                }
            }
        }
    }
}
}

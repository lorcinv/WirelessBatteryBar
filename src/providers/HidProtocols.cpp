#include "HidProtocols.h"
#include <algorithm>
#include <numeric>

namespace wbb::protocol {
namespace {
Byte sum(Packet data) { return static_cast<Byte>(std::accumulate(data.begin(), data.end(), 0u)); }
Byte razerCrc(Packet data) {
    return std::accumulate(data.begin() + 3, data.begin() + 89, Byte{}, [](Byte crc, Byte b) {
        return static_cast<Byte>(crc ^ b);
    });
}
bool compxValid(Packet data, Byte command) {
    return data.size() >= 17 && data[0] == 8 && data[1] == command && data[16] == compxChecksum(data);
}
}
std::array<Byte, 64> bitmouseRequest(Byte command) {
    std::array<Byte, 64> frame{8, 0, 0x72, 2, 0, 1, command, 1};
    frame[1] = sum(Packet(frame).subspan(2));
    return frame;
}
bool bitmouseMatches(Packet r, Byte command) { return r.size() >= 8 && r[0] == 8 && r[1] == 0x72 && r[5] == command; }
std::optional<int> bitmouseReply(Packet r, Byte command) {
    if (!bitmouseMatches(r, command) || r[2] == 0xFF || r[7] > (command == 0x0F ? 1 : 100)) return {};
    return r[7];
}
Byte compxChecksum(Packet data) { return data.size() >= 16 ? static_cast<Byte>(0x55 - sum(data.first(16))) : 0; }
std::array<Byte, 17> compxRequest(Byte command) {
    std::array<Byte, 17> packet{8, command};
    packet[16] = compxChecksum(packet);
    return packet;
}
std::optional<bool> compxLink(Packet data) {
    if (!compxValid(data, 3) || data[6] > 1) return {};
    return data[6] == 1;
}
std::optional<Level> compxLevel(Packet data) {
    if (!compxValid(data, 4) || data[6] > 100 || data[7] > 1) return {};
    return Level(data[6], data[7] == 1);
}
std::array<Byte, 20> byRequest(bool retry) {
    std::array<Byte, 20> packet{0x13, 0x4A, static_cast<Byte>(retry)};
    packet[19] = sum(Packet(packet).first(19));
    return packet;
}
std::optional<Level> byLevel(Packet data) {
    if (data.size() < 20 || data[0] != 0x13 || (data[1] & 0x7F) != 0x4A) return {};
    const bool alternate = data[19] == 0 && data[2] == 1 && data[3] == 0;
    if (!alternate && data[19] != sum(data.first(19))) return {};
    if (data[5] > 100 || std::all_of(data.begin() + 4, data.begin() + 19, [](Byte b) { return b == 0; })) return {};
    return Level(data[5], (data[6] >> 4) == 1);
}
std::array<Byte, 91> razerRequest(Byte transaction, Byte command) {
    std::array<Byte, 91> data{0, 0, transaction, 0, 0, 0, 2, 7, command};
    data[89] = razerCrc(data);
    return data;
}
std::optional<Byte> razerValue(Packet data, Byte transaction, Byte command) {
    if (data.size() < 91 || data[0] != 0 || data[1] != 2 || data[2] != transaction || data[3] ||
        data[4] || data[5] || data[6] != 2 || data[7] != 7 || data[8] != command || data[89] != razerCrc(data)) return {};
    return data[10];
}
std::optional<std::array<int, 2>> rongyuanLevels(Packet data) {
    if (data.size() < 7 || data[0] || !(data[2] | data[3] | data[4] | data[5] | data[6])) return {};
    const auto read = [&](size_t i) -> int { return data[i + 2] == 0 && data[i] >= 1 && data[i] <= 100 ? data[i] : -1; };
    return std::array{read(2), read(3)};
}
}

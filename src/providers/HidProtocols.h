#pragma once
#include <array>
#include <optional>
#include <span>
#include <utility>

namespace wbb::protocol {
using Byte = unsigned char;
using Packet = std::span<const Byte>;
using Level = std::pair<int, bool>;
std::array<Byte, 64> bitmouseRequest(Byte command);
std::optional<int> bitmouseReply(Packet response, Byte command);
bool bitmouseMatches(Packet response, Byte command);
std::array<Byte, 17> compxRequest(Byte command);
Byte compxChecksum(Packet packet);
std::optional<bool> compxLink(Packet packet);
std::optional<Level> compxLevel(Packet packet);
std::array<Byte, 20> byRequest(bool retry);
std::optional<Level> byLevel(Packet packet);
std::array<Byte, 91> razerRequest(Byte transaction, Byte command);
std::optional<Byte> razerValue(Packet packet, Byte transaction, Byte command);
std::optional<std::array<int, 2>> rongyuanLevels(Packet packet);
}

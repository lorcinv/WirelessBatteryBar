#include "ConfigStore.h"
#include <windows.h>
#include <shlobj.h>
#include <charconv>
#include <fstream>
#include <iterator>
#include <optional>

namespace wbb {
std::string utf8(std::wstring_view input) {
    if (input.empty()) return {};
    const int length = static_cast<int>(input.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), length, nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), length, result.data(), size, nullptr, nullptr);
    return result;
}
std::wstring wide(std::string_view input) {
    if (input.empty()) return {};
    const int length = static_cast<int>(input.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, nullptr, 0);
    if (!size) return {};
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, result.data(), size);
    return result;
}
namespace {
using Fields = std::map<std::string, std::string, std::less<>>;
std::string quote(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string output = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') { output += '\\'; output += static_cast<char>(c); }
        else if (c < 32) {
            output += "\\u00";
            output += hex[c >> 4];
            output += hex[c & 15];
        } else output += static_cast<char>(c);
    }
    return output + '"';
}
class Json {
public:
    explicit Json(std::string_view input) : input_(input) {}
    Fields read() {
        Fields result;
        if (!take('{')) return {};
        if (!take('}')) {
            do {
                auto key = string();
                if (!key || !take(':')) return {};
                space();
                if (peek() == '"') {
                    auto value = string();
                    if (!value) return {};
                    result.emplace(std::move(*key), std::move(*value));
                } else {
                    const size_t start = pos_;
                    while (peek() && peek() != ',' && peek() != '}' && !whitespace(peek())) ++pos_;
                    if (start == pos_) return {};
                    result.emplace(std::move(*key), input_.substr(start, pos_ - start));
                }
            } while (take(','));
            if (!take('}')) return {};
        }
        space();
        return pos_ == input_.size() ? result : Fields{};
    }
private:
    static bool whitespace(char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t'; }
    char peek() const { return pos_ < input_.size() ? input_[pos_] : '\0'; }
    void space() { while (whitespace(peek())) ++pos_; }
    bool take(char c) {
        space();
        if (peek() != c) return false;
        ++pos_;
        return true;
    }
    std::optional<wchar_t> codepoint() {
        if (input_.size() - pos_ < 4) return {};
        unsigned code{};
        auto end = input_.data() + pos_ + 4;
        auto result = std::from_chars(input_.data() + pos_, end, code, 16);
        if (result.ec != std::errc{} || result.ptr != end) return {};
        pos_ += 4;
        return static_cast<wchar_t>(code);
    }
    std::optional<std::string> string() {
        if (!take('"')) return {};
        std::string output;
        while (peek() && peek() != '"') {
            auto c = input_[pos_++];
            if (c != '\\') { if (static_cast<unsigned char>(c) < 32) return {}; output += c; continue; }
            c = peek();
            if (!c) return {};
            ++pos_;
            switch (c) {
            case '"': case '\\': case '/': output += c; break;
            case 'b': output += '\b'; break;
            case 'f': output += '\f'; break;
            case 'n': output += '\n'; break;
            case 'r': output += '\r'; break;
            case 't': output += '\t'; break;
            case 'u': {
                const auto first = codepoint();
                if (!first) return {};
                std::wstring units(1, *first);
                if (*first >= 0xD800 && *first <= 0xDBFF) {
                    if (input_.substr(pos_, 2) != "\\u") return {};
                    pos_ += 2;
                    const auto second = codepoint();
                    if (!second || *second < 0xDC00 || *second > 0xDFFF) return {};
                    units += *second;
                } else if (*first >= 0xDC00 && *first <= 0xDFFF) return {};
                output += utf8(units);
                break;
            }
            default: return {};
            }
        }
        if (!take('"')) return {};
        return output;
    }
    std::string_view input_;
    size_t pos_ = 0;
};
int number(const Fields& fields, std::string_view key, int fallback, int min, int max) {
    const auto it = fields.find(key);
    if (it == fields.end()) return fallback;
    int value{};
    const auto end = it->second.data() + it->second.size();
    const auto parsed = std::from_chars(it->second.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end && value >= min && value <= max ? value : fallback;
}
bool flag(const Fields& fields, std::string_view key, bool fallback) {
    const auto it = fields.find(key);
    if (it == fields.end()) return fallback;
    return it->second == "true" ? true : it->second == "false" ? false : fallback;
}
std::wstring string(const Fields& fields, const std::string& key) {
    auto it = fields.find(key);
    return it == fields.end() ? std::wstring{} : wide(it->second);
}
}
ConfigStore::ConfigStore(std::filesystem::path path) : path_(std::move(path)) {}
std::filesystem::path ConfigStore::defaultPath() {
    PWSTR local{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return {};
    auto path = std::filesystem::path(local) / L"WirelessBatteryBar" / L"config.json";
    CoTaskMemFree(local);
    return path;
}
Config ConfigStore::load() const {
    Config c;
    std::error_code error;
    if (std::filesystem::file_size(path_, error) > 1024 * 1024 || error) return c;
    std::ifstream file(path_, std::ios::binary);
    std::string data{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (data.starts_with("\xEF\xBB\xBF")) data.erase(0, 3);
    const auto fields = Json(data).read();
    const int threshold = number(fields, "lowBatteryThreshold", 10, 5, 20);
    c.lowBatteryThreshold = threshold % 5 == 0 ? threshold : 10;
    c.maxTaskbarDevices = number(fields, "maxTaskbarDevices", 4, 1, 12);
    c.offsetX = number(fields, "offsetX", 0, -1000, 1000);
    const int interval = number(fields, "pollIntervalSeconds", 30, 15, 120);
    c.pollIntervalSeconds = validPollInterval(interval) ? interval : 30;
    c.anchor = static_cast<Anchor>(number(fields, "anchor", 0, 0, 1));
    c.theme = static_cast<Theme>(number(fields, "theme", 0, 0, 2));
    c.backdrop = flag(fields, "backdrop", false);
    c.offline = flag(fields, "offline", true);
    c.phones = flag(fields, "phones", false);
    c.startup = flag(fields, "startup", false);
    for (const auto& [key, value] : fields) {
        if (key.starts_with("pin.")) c.preferences[wide(key.substr(4))].pin = number(fields, key, -1, -1, 1);
        if (key.starts_with("alias.")) c.preferences[wide(key.substr(6))].alias = wide(value);
        if (!key.starts_with("history.name.")) continue;
        const auto id = key.substr(13);
        DeviceReading reading;
        reading.id = wide(id);
        reading.name = wide(value);
        reading.kind = static_cast<DeviceKind>(number(fields, "history.kind." + id, 0, 0, 7));
        reading.connection = static_cast<ConnectionKind>(number(fields, "history.link." + id, 0, 0, 4));
        reading.percent = number(fields, "history.level." + id, -1, -1, 100);
        reading.approximate = flag(fields, "history.estimated." + id, false);
        reading.source = string(fields, "history.source." + id);
        reading.observedAt = static_cast<uint64_t>(number(fields, "history.observedAt." + id, 0, 0, INT_MAX));
        if (!reading.id.empty() && !reading.name.empty() && validPercent(reading.percent))
            c.history.emplace(reading.id, std::move(reading));
    }
    return c;
}
bool ConfigStore::save(const Config& c) const {
    if (path_.empty()) return false;
    std::error_code error;
    if (path_.has_parent_path()) std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return false;
    auto temp = path_;
    temp += L".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const auto emit = [&](std::string_view key, const auto& value) { out << "  " << quote(key) << ": " << value << ",\n"; };
    out << std::boolalpha << "{\n";
    emit("lowBatteryThreshold", c.lowBatteryThreshold);
    emit("maxTaskbarDevices", c.maxTaskbarDevices);
    emit("offsetX", c.offsetX);
    emit("pollIntervalSeconds", validPollInterval(c.pollIntervalSeconds) ? c.pollIntervalSeconds : 30);
    emit("anchor", static_cast<int>(c.anchor));
    emit("theme", static_cast<int>(c.theme));
    emit("backdrop", c.backdrop);
    emit("offline", c.offline);
    emit("phones", c.phones);
    emit("startup", c.startup);
    for (const auto& [id, pref] : c.preferences) {
        const auto key = utf8(id);
        emit("pin." + key, pref.pin);
        emit("alias." + key, quote(utf8(pref.alias)));
    }
    for (const auto& [id, entry] : c.history) {
        const auto key = utf8(id);
        emit("history.name." + key, quote(utf8(entry.name)));
        emit("history.kind." + key, static_cast<int>(entry.kind));
        emit("history.link." + key, static_cast<int>(entry.connection));
        emit("history.level." + key, entry.percent);
        emit("history.estimated." + key, entry.approximate);
        emit("history.source." + key, quote(utf8(entry.source)));
        emit("history.observedAt." + key, entry.observedAt);
    }
    out << "  \"schema\": 1\n}\n";
    out.close();
    const bool saved = out && MoveFileExW(temp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!saved) std::filesystem::remove(temp, error);
    return saved;
}
void applyPreferences(DeviceState& device, const Config& config) {
    const auto pref = config.preferences.find(device.id);
    device.alias = pref == config.preferences.end() ? std::wstring{} : pref->second.alias;
    device.pinned = device.kind != DeviceKind::Phone || config.phones;
    if (device.pinned && pref != config.preferences.end() && pref->second.pin >= 0) device.pinned = pref->second.pin != 0;
}
}

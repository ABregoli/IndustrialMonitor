#include "communication/SchneiderClient.h"

#include <algorithm>

namespace im {
namespace {
enum Area { Bits, Words };
constexpr int kLast = 65535;
}  // namespace

std::optional<SchneiderClient::Target> SchneiderClient::target(const std::string& url) {
    const auto u = parseUrl(url, "modbus://", 502);
    if (!u) return {};
    int unit = 255;  // il PLC stesso; un altro valore serve per i dispositivi dietro un gateway
    std::string_view path = u->path;
    if (!path.empty() && (!parseNumber(path, 255, unit) || !path.empty())) return {};
    return Target{u->host, static_cast<std::uint16_t>(u->port), static_cast<std::uint8_t>(unit)};
}

bool SchneiderClient::validEndpoint(const std::string& url) { return target(url).has_value(); }

SchneiderClient::SchneiderClient(const std::string& url, int timeoutMs)
    : MemoryClient("Modbus TCP", "schneider", true), url_(url), unit_(target(url).value().unit), modbus_(target(url)->host, target(url)->port, timeoutMs) {}

std::optional<MemoryClient::Address> SchneiderClient::address(const std::string& node) {
    std::string_view s = node;
    Address a;
    const bool word = s.starts_with("%MW");
    if (!word && !s.starts_with("%M")) return {};
    s.remove_prefix(word ? 3 : 2);
    if (!parseNumber(s, kLast, a.start)) return {};
    if (!word) {
        a.area = Bits;
        a.type = Type::U8;
        if (s.empty()) return a;
        if (!s.starts_with(':') || s.size() < 2 || s[1] < '0' || s[1] > '9') return {};  // un bit non ha tipo
    } else {
        a.area = Words;
        if (s.starts_with('.')) {
            s.remove_prefix(1);
            if (!parseNumber(s, 15, a.bit)) return {};
        }
    }
    if (!parseSuffix(s, a)) return {};
    const int units = word ? bytesOf(a.type) * a.count / 2 : a.count;
    return a.start + units - 1 <= kLast ? std::optional(a) : std::nullopt;
}

MemoryClient::Layout SchneiderClient::layout(int area) const { return area == Words ? Layout{2, 125, 20} : Layout{1, 1000, 200}; }

std::string SchneiderClient::fetch(int area, int, int start, int units) {
    try {
        std::string out;
        const auto at = static_cast<std::uint16_t>(start), count = static_cast<std::uint16_t>(units);
        if (area == Bits) {
            for (const bool b : modbus_.readCoils(unit_, at, count)) out += static_cast<char>(b);
        } else {
            for (const auto r : modbus_.readHoldingRegisters(unit_, at, count)) { out += static_cast<char>(r >> 8); out += static_cast<char>(r & 0xFF); }
        }
        return out;
    } catch (const ModbusError& e) {
        switch (e.code) {
            case 1: throw Denied("il PLC non permette di leggere quest'area", false);
            case 2: case 3: throw Denied("indirizzo inesistente nel PLC", true);
            case 6: throw Denied("PLC occupato", false);
            case 10: case 11: throw Denied("il dispositivo dietro il gateway non risponde: controllare l'unità", false);
            default: throw Denied(e.what(), false);
        }
    }
}

std::vector<PlcClient::Node> SchneiderClient::children(const std::string& parent) {
    if (parent.empty())
        return {{"MW|", "Parole %MW", false, {}}, {"DINT|", "Interi a 32 bit %MW:DINT", false, {}}, {"REAL|", "Numeri con virgola %MW:REAL", false, {}}, {"M|", "Bit %M", false, {}}};
    const auto bar = parent.find('|');
    const std::string key = parent.substr(0, bar);
    int from = -1;
    std::string_view rest = std::string_view(parent).substr(std::min(bar, parent.size() - 1) + 1);
    if (!rest.empty() && !parseNumber(rest, kLast, from)) return {};
    if (key == "MW") return pages(key, from, kLast + 1, [](int i) { return "%MW" + std::to_string(i); });
    if (key == "M") return pages(key, from, kLast + 1, [](int i) { return "%M" + std::to_string(i); });
    if (key == "DINT" || key == "REAL") return pages(key, from, (kLast + 1) / 2, [&](int i) { return "%MW" + std::to_string(i * 2) + ":" + key; });
    return {};
}

}  // namespace im

#include "communication/SiemensClient.h"

#include <snap7.h>

#include <algorithm>
#include <array>

#include "communication/TcpConnect.h"

namespace im {
namespace {
constexpr int kLastByte = 65535;
constexpr int kProbedBlocks = 999;   // DB cercati quando il PLC non ne fornisce l'elenco (S7-1200/1500)
constexpr int kProbesPerRequest = 16;  // entra in una PDU da 240 byte

bool linkError(int code) { return (code & 0x000FFFFF) != 0 || code == errCliJobTimeout; }
}  // namespace

std::optional<SiemensClient::Target> SiemensClient::target(const std::string& url) {
    const auto u = parseUrl(url, "s7://", 102);
    if (!u) return {};
    Target t{u->host, static_cast<std::uint16_t>(u->port)};
    std::string_view path = u->path;
    if (path.empty()) return t;
    if (!parseNumber(path, 7, t.rack) || !path.starts_with(',')) return {};
    path.remove_prefix(1);
    if (!parseNumber(path, 31, t.slot) || !path.empty()) return {};
    return t;
}

bool SiemensClient::validEndpoint(const std::string& url) { return target(url).has_value(); }

SiemensClient::SiemensClient(const std::string& url, int timeoutMs)
    : MemoryClient("Siemens S7", "s7", false), url_(url), target_(target(url).value()), timeoutMs_(timeoutMs), client_(Cli_Create()) {
    // snap7 copia quanto dichiara il PLC, al massimo 64 KB, senza confrontarlo con il richiesto.
    buffer_.resize(2 * 65536);
}

SiemensClient::~SiemensClient() { Cli_Destroy(&client_); }

std::optional<MemoryClient::Address> SiemensClient::address(const std::string& node) {
    std::string_view s = node;
    Address a;
    char size = 0;
    const auto take = [&] { const char c = s.empty() ? '\0' : s[0]; if (c) s.remove_prefix(1); return c; };
    if (s.starts_with("DB")) {
        s.remove_prefix(2);
        a.area = S7AreaDB;
        if (!parseNumber(s, 65535, a.block) || a.block == 0 || !s.starts_with(".DB")) return {};
        s.remove_prefix(3);
        size = take();
    } else {
        switch (take()) {
            case 'M': a.area = S7AreaMK; break;
            case 'I': case 'E': a.area = S7AreaPE; break;
            case 'Q': case 'A': a.area = S7AreaPA; break;
            default: return {};
        }
        size = !s.empty() && (s[0] < '0' || s[0] > '9') ? take() : 'X';  // "M0.1" sottintende il bit
        if (size == 'X' && node.find('X') != std::string::npos) return {};
    }
    if (!parseNumber(s, kLastByte, a.start)) return {};
    switch (size) {
        case 'X':
            a.type = Type::U8;
            if (!s.starts_with('.')) return {};
            s.remove_prefix(1);
            return parseNumber(s, 7, a.bit) && s.empty() ? std::optional(a) : std::nullopt;
        case 'B': a.type = Type::U8; break;
        case 'W': a.type = Type::U16; break;
        case 'D': a.type = Type::U32; break;
        default: return {};
    }
    const int width = bytesOf(a.type);
    if (!parseSuffix(s, a) || bytesOf(a.type) != width) return {};  // DBW:REAL leggerebbe piu' di una parola
    return a.start + width * a.count - 1 <= kLastByte ? std::optional(a) : std::nullopt;
}

void SiemensClient::check(int code) {
    if (code == 0) return;
    if (linkError(code)) throw std::runtime_error("Siemens S7: collegamento interrotto con " + url_);
    switch (code) {
        case errCliAddressOutOfRange: throw Denied("indirizzo oltre la fine del blocco", true);
        case errCliItemNotAvailable: throw Denied("blocco inesistente, oppure con accesso ottimizzato attivo", true);
        case errCliNeedPassword: throw Denied("il PLC richiede una password", false);
        case errCliFunctionRefused: case errCliFunNotAvailable: throw Denied("lettura rifiutata: nel PLC va permesso l'accesso PUT/GET", false);
        default: throw Denied("lettura rifiutata dal PLC", false);
    }
}

void SiemensClient::openLink() {
    // snap7 vuole un indirizzo numerico e, per non restare bloccato su un PLC spento, un
    // ping, che molte reti filtrano: si prova prima la porta e il ping si disattiva.
    std::string ip;
    try {
        closeTcp(connectTcp(target_.host, target_.port, timeoutMs_, &ip));
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Siemens S7: ") + e.what());
    }
    std::uint16_t port = target_.port;
    int timeout = timeoutMs_, noPing = 0;
    Cli_SetParam(client_, p_u16_RemotePort, &port);
    Cli_SetParam(client_, p_i32_PingTimeout, &noPing);
    for (const int p : {p_i32_SendTimeout, p_i32_RecvTimeout}) Cli_SetParam(client_, p, &timeout);
    Cli_SetConnectionType(client_, CONNTYPE_BASIC);  // lascia liberi i posti riservati a TIA Portal e ai pannelli
    for (const int slot : target_.slot >= 0 ? std::vector{target_.slot} : std::vector{1, 2, 0}) {
        if (Cli_ConnectTo(client_, ip.c_str(), target_.rack, slot) == 0) return;
        Cli_Disconnect(client_);
    }
    throw std::runtime_error("Siemens S7: collegamento rifiutato, controllare rack e slot di " + url_);
}

void SiemensClient::closeLink() { Cli_Disconnect(client_); }

std::string SiemensClient::fetch(int area, int block, int start, int units) {
    check(Cli_ReadArea(client_, area, block, start, units, S7WLByte, buffer_.data()));
    return buffer_.substr(0, static_cast<std::size_t>(units));
}

// ---- Consultazione ------------------------------------------------------------------

std::vector<int> SiemensClient::dataBlocks() {
    std::vector<int> candidates;
    std::vector<word> list(sizeof(TS7BlocksOfType) / sizeof(word));
    int count = static_cast<int>(list.size());
    const int code = Cli_ListBlocksOfType(client_, Block_DB, reinterpret_cast<TS7BlocksOfType*>(list.data()), &count);
    if (linkError(code)) check(code);
    if (code == 0) candidates.assign(list.begin(), list.begin() + count);
    if (candidates.empty()) for (int i = 1; i <= kProbedBlocks; ++i) candidates.push_back(i);
    std::sort(candidates.begin(), candidates.end());

    // Si mostrano solo i blocchi davvero leggibili.
    std::vector<int> out;
    for (std::size_t at = 0; at < candidates.size() && out.size() < kMaxChildren; at += kProbesPerRequest) {
        std::array<TS7DataItem, kProbesPerRequest> items{};
        const std::size_t n = std::min(candidates.size() - at, items.size());
        for (std::size_t i = 0; i < n; ++i) items[i] = {S7AreaDB, S7WLByte, 0, candidates[at + i], 0, 1, buffer_.data() + i * 4096};
        check(Cli_ReadMultiVars(client_, items.data(), static_cast<int>(n)));
        for (std::size_t i = 0; i < n; ++i) if (items[i].Result == 0) out.push_back(candidates[at + i]);
    }
    return out;
}

int SiemensClient::areaSize(int area, int block) {
    const auto readable = [&](int byte) {
        try { fetch(area, block, byte, 1); return true; }
        catch (const Denied& d) { if (!d.address) throw; return false; }
    };
    if (!readable(0)) return 0;
    int low = 0, high = kLastByte + 1;  // low leggibile, high no
    while (high - low > 1) { const int mid = (low + high) / 2; (readable(mid) ? low : high) = mid; }
    return high;
}

std::vector<PlcClient::Node> SiemensClient::children(const std::string& parent) {
    if (parent.empty()) {
        std::vector<Node> out;
        for (const int n : dataBlocks()) out.push_back({"DB" + std::to_string(n) + "|", "DB" + std::to_string(n), false, {}});
        out.push_back({"M|", "Merker M", false, {}});
        return out;
    }
    // "DB1|", poi "DB1|W|" e, se l'elenco e' lungo, "DB1|W|200".
    const auto bar = parent.find('|');
    const std::string place = parent.substr(0, bar), rest = bar == std::string::npos ? "" : parent.substr(bar + 1);
    const bool db = place.starts_with("DB");
    if (rest.empty()) {
        const std::string p = db ? "DB" : "M";
        return {{place + "|W|", "Parole " + p + "W", false, {}}, {place + "|DINT|", "Interi a 32 bit " + p + "D:DINT", false, {}}, {place + "|REAL|", "Numeri con virgola " + p + "D:REAL", false, {}},
                {place + "|B|", "Byte " + p + "B", false, {}}, {place + "|X|", "Bit " + p + (db ? "X" : ""), false, {}}};
    }
    const auto second = rest.find('|');
    const std::string kind = rest.substr(0, second);
    std::string_view tail = second == std::string::npos ? std::string_view{} : std::string_view(rest).substr(second + 1);
    int from = -1, block = 0;
    std::string_view number = std::string_view(place).substr(db ? 2 : 1);
    if ((!tail.empty() && !parseNumber(tail, 8 * kLastByte, from)) || (db && !parseNumber(number, 65535, block))) return {};
    const int size = areaSize(db ? S7AreaDB : S7AreaMK, block);
    const std::string prefix = db ? place + ".DB" : "M", key = place + "|" + kind;
    if (kind == "X") return pages(key, from, size * 8, [&](int i) { return prefix + (db ? "X" : "") + std::to_string(i / 8) + "." + std::to_string(i % 8); });
    if (kind == "B") return pages(key, from, size, [&](int i) { return prefix + "B" + std::to_string(i); });
    if (kind == "W") return pages(key, from, size / 2, [&](int i) { return prefix + "W" + std::to_string(i * 2); });
    // Un valore a 32 bit puo' iniziare a qualunque indirizzo pari.
    if (kind == "DINT" || kind == "REAL") return pages(key, from, size < 4 ? 0 : (size - 2) / 2, [&](int i) { return prefix + "D" + std::to_string(i * 2) + ":" + kind; });
    return {};
}

}  // namespace im

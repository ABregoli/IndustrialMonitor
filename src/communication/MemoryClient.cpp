#include "communication/MemoryClient.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <tuple>

#include "logging/Log.h"

namespace im {

// ---- Scrittura degli indirizzi -------------------------------------------------

int MemoryClient::bytesOf(Type t) { return t == Type::U8 ? 1 : t == Type::U16 || t == Type::S16 ? 2 : 4; }

bool MemoryClient::parseNumber(std::string_view& s, int max, int& out) {
    if (s.empty() || s[0] < '0' || s[0] > '9') return false;  // niente segni ne' spazi
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out);
    if (error != std::errc() || out > max) return false;
    s.remove_prefix(static_cast<std::size_t>(end - s.data()));
    return true;
}

bool MemoryClient::parseSuffix(std::string_view s, Address& a) {
    static constexpr std::pair<std::string_view, Type> types[] = {{"INT", Type::S16}, {"UINT", Type::U16}, {"WORD", Type::U16}, {"DINT", Type::S32}, {"UDINT", Type::U32}, {"DWORD", Type::U32}, {"REAL", Type::F32}};
    bool typed = false;
    while (!s.empty()) {
        if (s[0] != ':' || a.count != 1) return false;  // il numero di valori chiude l'indirizzo
        s.remove_prefix(1);
        if (parseNumber(s, 64, a.count)) {
            if (a.count < 2 || a.bit >= 0 || !s.empty()) return false;
            return true;
        }
        const auto part = s.substr(0, s.find(':'));
        const auto it = std::find_if(std::begin(types), std::end(types), [&](const auto& t) { return t.first == part; });
        if (it == std::end(types) || typed || a.bit >= 0) return false;
        typed = true;
        a.type = it->second;
        s.remove_prefix(part.size());
    }
    return true;
}

std::optional<MemoryClient::Url> MemoryClient::parseUrl(const std::string& url, std::string_view scheme, int defaultPort) {
    if (!url.starts_with(scheme)) return {};
    std::string_view rest = std::string_view(url).substr(scheme.size());
    Url out;
    out.port = defaultPort;
    const auto end = std::min(rest.find_first_of(":/"), rest.size());
    out.host = rest.substr(0, end);
    rest.remove_prefix(end);
    if (out.host.empty() || !std::all_of(out.host.begin(), out.host.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '_'; })) return {};
    if (rest.starts_with(':')) {
        rest.remove_prefix(1);
        if (!parseNumber(rest, 65535, out.port) || out.port == 0) return {};
    }
    if (rest.empty()) return out;
    if (rest[0] != '/' || rest.size() == 1) return {};
    out.path = rest.substr(1);
    return out;
}

// ---- Letture ---------------------------------------------------------------------

int MemoryClient::unitsOf(const Address& a) const { return std::max(1, bytesOf(a.type) * a.count / layout(a.area).unitBytes); }

MemoryClient::Plan MemoryClient::plan(const std::vector<std::string>& nodes) const {
    Plan p;
    p.nodes = nodes;
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        p.addresses.push_back(parse(nodes[i]));
        if (p.addresses.back()) order.push_back(i);
    }
    const auto key = [&](std::size_t i) { const auto& a = *p.addresses[i]; return std::tuple(a.area, a.block, a.start); };
    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return key(a) < key(b); });
    int area = -1, block = -1, first = 0, last = 0;
    for (const auto i : order) {
        const auto& a = *p.addresses[i];
        const auto limits = layout(a.area);
        const int end = a.start + unitsOf(a);
        if (a.area != area || a.block != block || a.start > last + limits.maxGap || std::max(end, last) - first > limits.maxUnits) {
            p.ranges.emplace_back();
            area = a.area; block = a.block; first = a.start; last = end;
        }
        p.ranges.back().items.push_back(i);
        last = std::max(last, end);
    }
    return p;
}

void MemoryClient::load(const Plan& p, const std::size_t* items, std::size_t n, std::vector<Value>& out) {
    if (n == 0) return;
    const auto& first = *p.addresses[items[0]];
    int end = 0;
    for (std::size_t i = 0; i < n; ++i) end = std::max(end, p.addresses[items[i]]->start + unitsOf(*p.addresses[items[i]]));
    const int unit = layout(first.area).unitBytes;
    try {
        const std::string data = fetch(first.area, first.block, first.start, end - first.start);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& a = *p.addresses[items[i]];
            out[items[i]] = decode(a, std::string_view(data).substr(static_cast<std::size_t>((a.start - first.start) * unit)));
        }
    } catch (const Denied& d) {
        for (std::size_t i = 0; i < n; ++i) out[items[i]] = {{}, d.what()};
        if (!d.address || n == 1) return;
        // Una sola variabile fuori dalla memoria fa rifiutare tutto il gruppo: si isola dimezzando.
        // Se non si leggono ne' la prima ne' l'ultima, l'intera zona manca.
        load(p, items, 1, out);
        load(p, items + n - 1, 1, out);
        if (!out[items[0]].error.empty() && !out[items[n - 1]].error.empty()) return;
        const std::size_t inner = n - 2, half = inner / 2;
        load(p, items + 1, half, out);
        load(p, items + 1 + half, inner - half, out);
    }
}

std::vector<PlcClient::Value> MemoryClient::run(const Plan& p) {
    if (!open_) throw std::runtime_error(std::string(name_) + ": non connesso");
    std::vector<Value> out(p.nodes.size());
    for (std::size_t i = 0; i < out.size(); ++i) if (!p.addresses[i]) out[i].error = "indirizzo non valido";
    try {
        for (const auto& r : p.ranges) load(p, r.items.data(), r.items.size(), out);
    } catch (...) {
        close();
        throw;
    }
    return out;
}

PlcClient::Value MemoryClient::decode(const Address& a, std::string_view bytes) const {
    const int size = bytesOf(a.type);
    if (bytes.size() < static_cast<std::size_t>(size * a.count)) return {{}, "risposta incompleta"};
    Value v;
    for (int i = 0; i < a.count; ++i) {
        std::uint32_t raw = 0;
        for (int b = 0; b < size; ++b) raw = raw << 8 | static_cast<std::uint8_t>(bytes[static_cast<std::size_t>(i * size + b)]);
        if (size == 4 && lowWordFirst_) raw = raw << 16 | raw >> 16;
        double n = raw;
        if (a.bit >= 0) n = raw >> a.bit & 1;
        else if (a.type == Type::S16) n = static_cast<std::int16_t>(raw);
        else if (a.type == Type::S32) n = static_cast<std::int32_t>(raw);
        else if (a.type == Type::F32) n = std::bit_cast<float>(raw);
        if (!std::isfinite(n)) return {{}, "il contenuto non è un numero REAL"};
        v.numbers.push_back(n);
    }
    return v;
}

// ---- Collegamento -----------------------------------------------------------------

void MemoryClient::connect(const std::vector<std::string>& nodes) {
    close();
    scan_ = plan(nodes);
    openLink();
    open_ = true;
    log::info(category_, "connesso indirizzo={} variabili={}", where(), std::count_if(nodes.begin(), nodes.end(), [](const auto& n) { return !n.empty(); }));
}

void MemoryClient::close() {
    if (open_) closeLink();
    open_ = false;
}

std::vector<PlcClient::Value> MemoryClient::read() { return run(scan_); }

std::vector<PlcClient::Value> MemoryClient::read(const std::vector<std::string>& nodes) {
    if (occasional_.nodes != nodes) occasional_ = plan(nodes);  // la pagina rilegge sempre le stesse variabili
    return run(occasional_);
}

// ---- Consultazione ------------------------------------------------------------------

std::vector<PlcClient::Node> MemoryClient::pages(const std::string& key, int from, int total, const std::function<std::string(int)>& id) {
    std::vector<Node> out;
    if (from < 0 && total > kPage) {
        for (int i = 0; i < total && out.size() < kMaxChildren; i += kPage) out.push_back({key + "|" + std::to_string(i), id(i) + "  ...  " + id(std::min(i + kPage, total) - 1), false, {}});
        return out;
    }
    const int first = std::max(from, 0);
    for (int i = first; i < std::min(first + kPage, total); ++i) out.push_back({id(i), id(i), true, {}});
    return out;
}

std::vector<PlcClient::Node> MemoryClient::browse(const std::string& parent) {
    if (!open_) throw std::runtime_error(std::string(name_) + ": non connesso");
    std::vector<Node> out;
    try {
        out = children(parent);
    } catch (const Denied&) {
        throw;
    } catch (...) {
        close();
        throw;
    }
    std::vector<std::string> wanted;
    for (const auto& n : out) if (n.variable) wanted.push_back(n.id);
    if (wanted.empty()) return out;
    const auto values = read(wanted);
    std::size_t next = 0;
    for (auto& n : out) if (n.variable) n.value = values[next++];
    return out;
}

}  // namespace im

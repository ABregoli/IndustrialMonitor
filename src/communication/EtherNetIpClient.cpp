#include "communication/EtherNetIpClient.h"

#include <libplctag/lib/libplctag.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <thread>

#include "logging/Log.h"

namespace im {
namespace {
using nlohmann::json;
constexpr std::string_view kScheme = "eip://";
constexpr std::size_t kMaxWholeArray = 64;  // oltre, un vettore si apre ma non si legge intero
constexpr int kRockwell = 1, kOmron = 47;   // codici produttore ODVA
constexpr int kBool = 0xC1, kDword = 0xD3;  // tipi CIP; Logix espone i vettori di BOOL come DWORD

bool alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

// Un tag di libplctag, chiuso quando esce di scena.
class Tag {
public:
    Tag(const std::string& attributes) : handle_(plc_tag_create(attributes.c_str(), 0)) {}
    Tag(Tag&& o) noexcept : handle_(std::exchange(o.handle_, PLCTAG_ERR_NOT_FOUND)) {}
    Tag& operator=(Tag&&) = delete;
    ~Tag() { if (handle_ >= 0) plc_tag_destroy(handle_); }
    std::int32_t id() const { return handle_; }
    int status() const { return handle_ < 0 ? handle_ : plc_tag_status(handle_); }

private:
    std::int32_t handle_;
};

// Errori della rete o del collegamento, non del singolo tag.
bool linkError(int code) {
    switch (code) {
        case PLCTAG_ERR_TIMEOUT: case PLCTAG_ERR_BAD_CONNECTION: case PLCTAG_ERR_BAD_GATEWAY: case PLCTAG_ERR_CLOSE:
        case PLCTAG_ERR_OPEN: case PLCTAG_ERR_WINSOCK: case PLCTAG_ERR_ABORT: case PLCTAG_ERR_READ: case PLCTAG_ERR_WRITE: return true;
        default: return false;
    }
}

std::string describe(int code) {
    switch (code) {
        case PLCTAG_ERR_TIMEOUT: return "nessuna risposta";
        case PLCTAG_ERR_NOT_FOUND: case PLCTAG_ERR_BAD_PARAM: return "tag inesistente o non accessibile";
        case PLCTAG_ERR_NOT_ALLOWED: return "lettura non consentita dal PLC";
        case PLCTAG_ERR_BAD_CONNECTION: case PLCTAG_ERR_BAD_GATEWAY: case PLCTAG_ERR_OPEN: case PLCTAG_ERR_CLOSE: case PLCTAG_ERR_WINSOCK: return "collegamento non riuscito";
        case PLCTAG_ERR_BAD_DATA: case PLCTAG_ERR_BAD_REPLY: return "risposta del PLC non valida";
        case PLCTAG_ERR_NO_RESOURCES: return "il PLC non ha connessioni libere";
        case PLCTAG_ERR_UNSUPPORTED: return "funzione non disponibile su questo PLC";
        default: return plc_tag_decode_error(code);
    }
}

struct Name {
    std::string tag;
    int count = 1;     // da "Codici{8}"
    bool bit = false;  // "Parola.5"
};

std::optional<Name> parseName(const std::string& node) {
    Name n;
    n.tag = node;
    if (node.ends_with('}')) {
        const auto open = node.find('{');
        if (open == std::string::npos) return {};
        const char *first = node.data() + open + 1, *last = node.data() + node.size() - 1;
        const auto [end, error] = std::from_chars(first, last, n.count);
        if (error != std::errc() || end != last || n.count < 1 || n.count > 10000) return {};
        n.tag.resize(open);
    }
    if (n.tag.empty() || n.tag.size() > 400 || !(alnum(n.tag[0]) || n.tag[0] == '_') || (n.tag[0] >= '0' && n.tag[0] <= '9')) return {};
    // Solo caratteri dei nomi: "&" e "=" cambierebbero gli altri parametri del collegamento.
    if (!std::all_of(n.tag.begin(), n.tag.end(), [](char c) { return alnum(c) || c == '_' || c == '.' || c == ':' || c == '[' || c == ']' || c == ','; })) return {};
    if (std::count(n.tag.begin(), n.tag.end(), '[') != std::count(n.tag.begin(), n.tag.end(), ']') || n.tag.back() == '.' || n.tag.find("..") != std::string::npos) return {};
    const auto dot = n.tag.rfind('.');
    if (dot != std::string::npos) n.bit = std::all_of(n.tag.begin() + static_cast<std::ptrdiff_t>(dot) + 1, n.tag.end(), [](char c) { return c >= '0' && c <= '9'; });
    if (n.bit && n.count != 1) return {};
    return n;
}

int width(int type) {
    switch (type) {
        case kBool: case 0xC2: case 0xC6: case 0xD1: return 1;
        case 0xC3: case 0xC7: case 0xD2: return 2;
        case 0xC4: case 0xC8: case 0xCA: case kDword: return 4;
        case 0xC5: case 0xC9: case 0xCB: case 0xD4: return 8;
        default: return 0;  // testi, date e strutture
    }
}

double number(std::int32_t id, int type, int at) {
    switch (type) {
        case kBool: return plc_tag_get_uint8(id, at) != 0 ? 1 : 0;
        case 0xC2: return plc_tag_get_int8(id, at);
        case 0xC3: return plc_tag_get_int16(id, at);
        case 0xC4: return plc_tag_get_int32(id, at);
        case 0xC5: return static_cast<double>(plc_tag_get_int64(id, at));
        case 0xC6: case 0xD1: return plc_tag_get_uint8(id, at);
        case 0xC7: case 0xD2: return plc_tag_get_uint16(id, at);
        case 0xCA: return plc_tag_get_float32(id, at);
        case 0xCB: return plc_tag_get_float64(id, at);
        case 0xC9: case 0xD4: return static_cast<double>(plc_tag_get_uint64(id, at));
        default: return plc_tag_get_uint32(id, at);
    }
}

PlcClient::Value decode(std::int32_t id, const Name& name) {
    if (name.bit) {
        const int bit = plc_tag_get_bit(id, 0);
        if (bit < 0) return {{}, describe(bit)};
        return {{static_cast<double>(bit)}, {}};
    }
    std::uint8_t type[8]{};
    const int typeSize = plc_tag_get_attribute_size(id, "raw_tag_type_bytes");
    if (typeSize < 1 || typeSize > static_cast<int>(sizeof(type)) || plc_tag_get_byte_array_attribute(id, "raw_tag_type_bytes", type, typeSize) < 0) return {{}, "tipo sconosciuto"};
    const int size = plc_tag_get_size(id), each = width(type[0]);
    if (each == 0) return {{}, PlcClient::kNotNumeric};
    PlcClient::Value v;
    for (int i = 0; i < name.count && (i + 1) * each <= size; ++i) v.numbers.push_back(number(id, type[0], i * each));
    if (v.numbers.empty()) v.error = "nessun valore";
    return v;
}

// Tipo di un tag o di un campo, dall'elenco del PLC.
struct Type {
    int code = 0;  // tipo CIP elementare
    int udt = -1;  // struttura
    std::vector<std::uint32_t> dims;
};
using Fields = std::vector<std::pair<std::string, Type>>;

std::optional<Type> parseType(const json& x) {
    Type t;
    const auto& type = x.at("type");
    const std::string kind = type.value("kind", "");
    if (kind == "atomic") t.code = type.at("code");
    else if (kind == "udt") t.udt = type.at("udt_id");
    else return {};  // oggetti di sistema
    if (t.udt < 0 && width(t.code) == 0) return {};
    if (const auto d = x.find("dims"); d != x.end()) t.dims = d->get<std::vector<std::uint32_t>>();
    else if (const auto a = x.find("array"); a != x.end()) t.dims = {a->get<std::uint32_t>()};
    return t;
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

constexpr std::string_view kProgram = "Program:";
using Tags = std::map<std::string, Type>;  // nomi completi, "Program:Main.Stato"

// "Program:Main" per "Program:Main.Stato", vuoto per i tag del controllore.
std::string programOf(const std::string& name) { return name.starts_with(kProgram) ? name.substr(0, name.find('.')) : ""; }
}  // namespace

struct EtherNetIpClient::Impl {
    struct Item { Name name; std::optional<Tag> tag; bool fresh = true; std::string error; };
    struct Set { std::vector<std::string> nodes; std::vector<Item> items; };

    std::string url, gateway, host, path;
    bool explicitPath = false;
    int timeoutMs;
    bool open = false;
    Set scan, occasional;
    std::map<std::string, Tags> tags;  // per programma; "" = tag del controllore
    std::vector<std::string> programs;
    std::map<int, Fields> udts;

    std::string attributes(const std::string& p) const { return "protocol=ab-eip&gateway=" + gateway + (p.empty() ? "" : "&path=" + p); }

    [[noreturn]] void lost(const std::string& why) {
        shut();
        throw std::runtime_error("EtherNet/IP " + url + ": " + why);
    }

    void shut() {
        open = false;
        scan = {};
        occasional = {};
        tags.clear();
        programs.clear();
        udts.clear();
    }

    template <typename Pending>
    static void waitWhile(Pending pending, int ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (pending() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    // Lettura unica e completa, per identita' ed elenchi.
    int fetch(const std::string& attr, int ms, std::string& data) const {
        const Tag tag(attr);
        waitWhile([&] { return tag.status() == PLCTAG_STATUS_PENDING; }, ms);
        int status = tag.status();
        if (status == PLCTAG_STATUS_PENDING) return PLCTAG_ERR_TIMEOUT;
        if (status == PLCTAG_STATUS_OK && plc_tag_get_size(tag.id()) <= 0) status = plc_tag_read(tag.id(), ms);  // gli elenchi non hanno una prima lettura automatica
        if (status != PLCTAG_STATUS_OK) return status;
        data.resize(static_cast<std::size_t>(std::max(0, plc_tag_get_size(tag.id()))));
        return data.empty() ? PLCTAG_ERR_NO_DATA : plc_tag_get_raw_bytes(tag.id(), 0, reinterpret_cast<std::uint8_t*>(data.data()), static_cast<int>(data.size()));
    }

    // Il percorso verso la CPU dipende dal costruttore: si chiede al dispositivo chi e'.
    void identify() {
        std::string id;
        if (const int code = fetch(attributes("") + "&plc=generic&name=@identity", timeoutMs, id); code != PLCTAG_STATUS_OK) lost(describe(code));
        const auto byte = [&](std::size_t i) { return i < id.size() ? static_cast<std::uint8_t>(id[i]) : 0; };
        const int vendor = byte(0) | byte(1) << 8;
        const std::string product = id.size() > 15 ? id.substr(15, byte(14)) : "";
        if (!explicitPath) path = vendor == kOmron ? "18," + host : vendor == kRockwell && !product.starts_with("2080-") ? "1,0" : "";
        log::info("ethernetip", "dispositivo={} produttore={} indirizzo={} percorso={}", product, vendor, gateway, path);
    }

    void create(Set& set, const std::vector<std::string>& nodes) const {
        set = {};
        set.nodes = nodes;
        set.items.reserve(nodes.size());
        for (const auto& n : nodes) {
            Item item;
            if (n.empty()) item.error = "non configurato";
            else if (auto name = parseName(n)) {
                item.name = *name;
                item.tag.emplace(attributes(path) + "&elem_count=" + std::to_string(name->count) + "&name=" + name->tag);
            } else item.error = "nome di tag non valido";
            set.items.push_back(std::move(item));
        }
    }

    std::vector<Value> readSet(Set& set) {
        // La creazione comprende gia' la prima lettura. Le richieste partono insieme
        // e la libreria le raggruppa in pochi pacchetti.
        for (auto& i : set.items)
            if (i.tag && i.tag->id() >= 0 && !i.fresh) plc_tag_read(i.tag->id(), 0);
        const auto count = static_cast<int>(set.items.size());
        waitWhile([&] { return std::any_of(set.items.begin(), set.items.end(), [](const Item& i) { return i.tag && i.tag->status() == PLCTAG_STATUS_PENDING; }); },
                  timeoutMs + count * 5);
        std::vector<Value> out;
        bool alive = false;
        int failure = PLCTAG_STATUS_OK;
        for (auto& i : set.items) {
            i.fresh = false;
            if (!i.tag) { out.push_back({{}, i.error}); continue; }
            int status = i.tag->status();
            if (status == PLCTAG_STATUS_PENDING) {
                plc_tag_abort(i.tag->id());
                status = PLCTAG_ERR_TIMEOUT;
            }
            if (status == PLCTAG_STATUS_OK) {
                alive = true;
                out.push_back(decode(i.tag->id(), i.name));
                continue;
            }
            // Un tag rifiutato con la connessione attiva riguarda solo quel tag.
            if (!linkError(status) && plc_tag_get_int_attribute(i.tag->id(), "connection_status", PLCTAG_CONN_STATUS_DOWN) == PLCTAG_CONN_STATUS_UP) alive = true;
            if (failure == PLCTAG_STATUS_OK || linkError(status)) failure = status;
            out.push_back({{}, describe(status)});
        }
        if (!alive && failure != PLCTAG_STATUS_OK) lost(unreachable(failure));
        return out;
    }

    std::string unreachable(int code) const {
        if (linkError(code) || code == PLCTAG_ERR_BAD_DATA || code == PLCTAG_ERR_BAD_REPLY) return describe(code);
        return "la CPU non risponde" + (path.empty() ? std::string() : " al percorso " + path) + " (" + std::string(plc_tag_decode_error(code)) +
               "); se non e' nello slot 0 indicarlo nell'indirizzo, es. " + std::string(kScheme) + gateway + "/1,3";
    }

    std::string list(const std::string& name) {
        std::string data;
        // Un programma grande ha migliaia di tag, trasferiti a blocchi.
        const int code = fetch(attributes(path) + "&name=" + name, std::max(timeoutMs, 1000) * 10, data);
        if (code == PLCTAG_ERR_UNSUPPORTED) throw std::runtime_error("questo PLC non fornisce l'elenco dei tag: scrivere i nomi a mano");
        if (code != PLCTAG_STATUS_OK) lost(unreachable(code));
        return data;
    }

    static bool hidden(const std::string& n) { return n.empty() || n.starts_with("__") || n.starts_with("ZZZZZZZZZZ"); }

    // Voce dell'elenco: istanza (4 byte), tipo (2), dimensione (2), tre lunghezze (4 l'una), nome.
    const Tags& tagsOf(const std::string& program) {
        if (const auto it = tags.find(program); it != tags.end()) return it->second;
        const std::string data = list(program.empty() ? "@tags" : program + ".@tags");
        const auto number = [&](std::size_t at, int bytes) {
            std::uint32_t v = 0;
            for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(data[at + static_cast<std::size_t>(i)])) << 8 * i;
            return v;
        };
        constexpr std::size_t kHeader = 22;
        Tags found;
        std::vector<std::string> folders;
        for (std::size_t at = 0; at < data.size();) {
            const std::size_t length = at + kHeader <= data.size() ? number(at + 20, 2) : 0;
            if (at + kHeader + length > data.size()) lost("elenco dei tag non valido");
            const std::string name = data.substr(at + kHeader, length);
            const std::uint32_t type = number(at + 4, 2);
            Type t;
            for (std::uint32_t d = 0; d < (type >> 13 & 3); ++d) t.dims.push_back(number(at + 8 + 4 * d, 4));
            at += kHeader + length;
            if (program.empty() && name.starts_with(kProgram)) { folders.push_back(name); continue; }
            const std::string full = program.empty() ? name : program + "." + name;
            if (type & 0x1000 || hidden(name) || !parseName(full)) continue;  // oggetti di sistema
            if (type & 0x8000) t.udt = static_cast<int>(type & 0x0FFF);
            else t.code = static_cast<int>(type & 0xFF);
            if (t.udt >= 0 || width(t.code) != 0) found.emplace(full, std::move(t));
        }
        if (program.empty()) programs = std::move(folders);
        return tags[program] = std::move(found);
    }

    const Fields& fields(int udt) {
        if (const auto it = udts.find(udt); it != udts.end()) return it->second;
        Fields out;
        const json j = json::parse(list("@udt/" + std::to_string(udt) + "&data_format=json").c_str());
        for (const auto& x : j.at("fields")) {
            if (!x.at("name").is_string() || hidden(x.at("name"))) continue;
            if (auto t = parseType(x)) out.push_back({x.at("name"), std::move(*t)});
        }
        return udts[udt] = std::move(out);
    }

    // Segue "Pressa.Zone[2].Temperatura" a partire dall'elenco dei tag.
    std::optional<Type> typeOf(const std::string& name) {
        const std::size_t start = name.starts_with(kProgram) ? name.find('.') + 1 : 0;
        std::size_t at = std::min(name.find_first_of(".[", start), name.size());
        const Tags& all = tagsOf(programOf(name));
        const auto tag = all.find(name.substr(0, at));
        if (tag == all.end()) return {};
        Type t = tag->second;
        while (at < name.size()) {
            if (name[at] == '[') {
                at = name.find(']', at);
                if (at == std::string::npos || t.dims.empty()) return {};
                t.dims.clear();
                ++at;
                continue;
            }
            const std::size_t end = std::min(name.find_first_of(".[", at + 1), name.size());
            const std::string field = name.substr(at + 1, end - at - 1);
            if (t.udt < 0 || !t.dims.empty()) return {};
            const auto& members = fields(t.udt);
            const auto it = std::find_if(members.begin(), members.end(), [&](const auto& f) { return f.first == field; });
            if (it == members.end()) return {};
            t = it->second;
            at = end;
        }
        return t;
    }

    static Node node(std::string id, std::string name, const Type& t) {
        Node n{std::move(id), std::move(name), t.udt < 0 && t.dims.empty(), {}};
        // Un vettore corto si puo' leggere intero, per i codici di allarme.
        if (t.udt < 0 && t.dims.size() == 1 && t.code != kDword && t.dims[0] > 0 && t.dims[0] <= kMaxWholeArray) {
            n.variable = true;
            n.id += "{" + std::to_string(t.dims[0]) + "}";
        }
        return n;
    }

    static std::vector<Node> elements(const std::string& parent, const Type& t) {
        std::vector<Node> out;
        Type each = t;
        each.dims.clear();
        std::uint64_t total = 1;
        for (const auto d : t.dims) total = std::min<std::uint64_t>(total * d, 1'000'000);
        if (t.code == kDword && t.udt < 0 && t.dims.size() == 1) {
            for (std::uint64_t i = 0; i < total * 32 && out.size() < kMaxChildren; ++i)
                out.push_back(node(parent + "[" + std::to_string(i / 32) + "]." + std::to_string(i % 32), "[" + std::to_string(i) + "]", Type{kBool, -1, {}}));
            return out;
        }
        for (std::uint64_t i = 0; i < total && out.size() < kMaxChildren; ++i) {
            std::string index;
            std::uint64_t rest = i;
            for (std::size_t d = t.dims.size(); d-- > 0; rest /= t.dims[d]) index = std::to_string(rest % t.dims[d]) + (index.empty() ? "" : "," + index);
            out.push_back(node(parent + "[" + index + "]", "[" + index + "]", each));
        }
        return out;
    }

    std::vector<Node> children(std::string parent) {
        std::vector<Node> out;
        if (const auto brace = parent.find('{'); brace != std::string::npos) parent.resize(brace);
        const bool program = parent.starts_with(kProgram) && parent.find('.') == std::string::npos;
        if (parent.empty() || program) {
            const Tags& all = tagsOf(parent);
            if (!program) for (const auto& p : programs) out.push_back({p, "Programma " + p.substr(kProgram.size()), false, {}});
            const std::string prefix = program ? parent + "." : "";
            const std::size_t folders = out.size();
            for (const auto& [name, type] : all) out.push_back(node(name, name.substr(prefix.size()), type));
            std::sort(out.begin() + static_cast<std::ptrdiff_t>(folders), out.end(), [](const Node& a, const Node& b) { return lower(a.name) < lower(b.name); });
        } else {
            const auto type = typeOf(parent);
            if (!type) throw std::runtime_error("EtherNet/IP: '" + parent + "' non esiste nel PLC");
            if (!type->dims.empty()) out = elements(parent, *type);
            else if (type->udt >= 0) for (const auto& [name, t] : fields(type->udt)) out.push_back(node(parent + "." + name, name, t));
        }
        if (out.size() > kMaxChildren) out.resize(kMaxChildren);
        return out;
    }
};

EtherNetIpClient::EtherNetIpClient(const std::string& url, int timeoutMs) : impl_(std::make_unique<Impl>()) {
    if (!validEndpoint(url)) throw std::runtime_error("indirizzo EtherNet/IP non valido: " + url);
    auto& i = *impl_;
    i.url = url;
    i.timeoutMs = timeoutMs;
    const std::string rest = url.substr(kScheme.size());
    const auto slash = rest.find('/');
    i.gateway = rest.substr(0, slash);
    i.host = i.gateway.substr(0, i.gateway.find(':'));
    i.explicitPath = slash != std::string::npos && slash + 1 < rest.size();
    if (i.explicitPath) i.path = rest.substr(slash + 1);
}

EtherNetIpClient::~EtherNetIpClient() = default;

bool EtherNetIpClient::validEndpoint(const std::string& url) {
    if (!url.starts_with(kScheme)) return false;
    const std::string rest = url.substr(kScheme.size());
    const auto slash = rest.find('/');
    const std::string gateway = rest.substr(0, slash), path = slash == std::string::npos ? "" : rest.substr(slash + 1);
    const auto colon = gateway.find(':');
    const std::string host = gateway.substr(0, colon);
    if (host.empty() || !std::all_of(host.begin(), host.end(), [](char c) { return alnum(c) || c == '.' || c == '-' || c == '_'; })) return false;
    if (colon != std::string::npos) {
        int port = 0;
        const char *first = gateway.data() + colon + 1, *last = gateway.data() + gateway.size();
        const auto [end, error] = std::from_chars(first, last, port);
        if (error != std::errc() || end != last || port < 1 || port > 65535) return false;
    }
    return std::all_of(path.begin(), path.end(), [](char c) { return alnum(c) || c == ',' || c == '.'; });
}

bool EtherNetIpClient::validNode(const std::string& node) { return parseName(node).has_value(); }

void EtherNetIpClient::connect(const std::vector<std::string>& nodes) {
    close();
    auto& i = *impl_;
    i.identify();
    i.create(i.scan, nodes);
    i.open = true;
    log::info("ethernetip", "connesso indirizzo={} variabili={}", i.url, std::count_if(nodes.begin(), nodes.end(), [](const auto& n) { return !n.empty(); }));
}

void EtherNetIpClient::close() { impl_->shut(); }
bool EtherNetIpClient::connected() const { return impl_->open; }

std::vector<PlcClient::Value> EtherNetIpClient::read() {
    if (!impl_->open) throw std::runtime_error("EtherNet/IP: non connesso");
    return impl_->readSet(impl_->scan);
}

std::vector<PlcClient::Value> EtherNetIpClient::read(const std::vector<std::string>& nodes) {
    auto& i = *impl_;
    if (!i.open) throw std::runtime_error("EtherNet/IP: non connesso");
    if (i.occasional.nodes != nodes) i.create(i.occasional, nodes);  // la pagina rilegge sempre le stesse variabili
    return i.readSet(i.occasional);
}

std::vector<PlcClient::Node> EtherNetIpClient::browse(const std::string& parent) {
    auto& i = *impl_;
    if (!i.open) throw std::runtime_error("EtherNet/IP: non connesso");
    std::vector<Node> out;
    try {
        out = i.children(parent);
    } catch (const json::exception& e) {
        throw std::runtime_error(std::string("EtherNet/IP: elenco dei tag non leggibile: ") + e.what());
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

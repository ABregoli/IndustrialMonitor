#pragma once
// PLC Logix simulato: risponde via EtherNet/IP a chi elenca e legge i tag.
// Comprende strutture annidate, vettori, bit e tag di programma, che il
// simulatore di libplctag non offre.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace im::test {

class EipServer {
public:
    enum Type : std::uint16_t { Bool = 0xC1, Sint = 0xC2, Int = 0xC3, Dint = 0xC4, Real = 0xCA, Dword = 0xD3 };
    struct Field { std::string name; std::uint16_t type; std::uint16_t count = 0; int udt = 0; std::uint32_t offset = 0; };
    struct Options {
        std::uint16_t port = 0;  // 0 = una libera
        int slot = 0;
        std::uint16_t vendor = 1;
        std::string product = "1756-L83E/B";
        bool lists = true;       // false = l'elenco dei tag non e' disponibile
        bool brokenLists = false;  // elenco con un byte di troppo in fondo
    };

    EipServer() : EipServer(Options{}) {}
    explicit EipServer(Options options) : options_(std::move(options)) {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("WSAStartup");
        listener_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(options_.port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(a);
        if (bind(listener_, reinterpret_cast<sockaddr*>(&a), size) != 0 || listen(listener_, 16) != 0) throw std::runtime_error("porta occupata: " + std::to_string(options_.port));
        getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &size);
        port_ = ntohs(a.sin_port);
        acceptor_ = std::thread([this] {
            for (SOCKET s; (s = accept(listener_, nullptr, nullptr)) != INVALID_SOCKET;) {
                std::lock_guard lock(clientsMutex_);
                clients_.push_back(s);
                threads_.emplace_back([this, s] { serve(s); });
            }
        });
    }
    ~EipServer() {
        stop();
        WSACleanup();
    }
    void stop() {
        if (listener_ == INVALID_SOCKET) return;
        closesocket(listener_);
        listener_ = INVALID_SOCKET;
        acceptor_.join();
        {
            std::lock_guard lock(clientsMutex_);
            for (const SOCKET s : clients_) shutdown(s, SD_BOTH);
        }
        for (auto& t : threads_) t.join();
        for (const SOCKET s : clients_) closesocket(s);
    }
    EipServer(const EipServer&) = delete;
    EipServer& operator=(const EipServer&) = delete;

    std::uint16_t port() const { return port_; }
    std::string url(const std::string& path = "") const { return "eip://127.0.0.1:" + std::to_string(port_) + (path.empty() ? "" : "/" + path); }
    int connectionsOpened() const { return opened_; }

    // Le strutture vanno definite prima dei tag che le usano; `id` da 1 a 4095.
    void addUdt(int id, const std::string& name, std::vector<Field> fields) {
        std::uint32_t offset = 0;
        for (auto& f : fields) {
            f.offset = offset;
            offset += (elementSize(f.type, f.udt) * std::max<std::uint32_t>(1, f.count) + 3) / 4 * 4;
        }
        udts_[id] = {name, std::move(fields), offset};
    }
    void addTag(const std::string& name, std::uint16_t type, int udt = 0, std::vector<std::uint32_t> dims = {}) {
        std::size_t total = elementSize(type, udt);
        for (const auto d : dims) total *= d;
        std::lock_guard lock(mutex_);
        tags_.push_back({name, type, udt, std::move(dims), std::string(total, '\0')});
    }
    // "Pressa.Stato", "Codici[2]", "Program:Main.Stato"
    void set(const std::string& name, double value) {
        std::lock_guard lock(mutex_);
        std::vector<Segment> path;
        const std::size_t start = name.starts_with("Program:") ? name.find('.') : 0;
        if (start) path.push_back({name.substr(0, start)});
        for (std::size_t at = start ? start + 1 : 0; at < name.size();) {
            if (name[at] == '[') {
                const auto end = name.find(']', at);
                path.push_back({"", static_cast<std::uint32_t>(std::stoul(name.substr(at + 1, end - at - 1)))});
                at = end + 1;
            } else {
                if (name[at] == '.') ++at;
                const auto end = std::min(name.find_first_of(".[", at), name.size());
                path.push_back({name.substr(at, end - at)});
                at = end;
            }
        }
        const auto t = find(path);
        if (!t.data) throw std::runtime_error("tag inesistente: " + name);
        const auto put = [&](auto v) { std::memcpy(t.data, &v, sizeof(v)); };
        if (t.type == Real) put(static_cast<float>(value));
        else if (t.type == Dint || t.type == Dword) put(static_cast<std::int32_t>(static_cast<std::int64_t>(value)));
        else if (t.type == Int) put(static_cast<std::int16_t>(value));
        else put(static_cast<std::int8_t>(value));
    }

private:
    struct Udt { std::string name; std::vector<Field> fields; std::uint32_t size = 0; };
    struct TagData { std::string name; std::uint16_t type; int udt; std::vector<std::uint32_t> dims; std::string data; };
    struct Segment { std::string name; std::uint32_t index = 0; };  // nome vuoto = indice
    struct Target { char* data = nullptr; std::uint16_t type = 0; int udt = 0; std::size_t available = 0; };
    struct Path { int cls = 0; std::uint32_t instance = 0; std::vector<Segment> symbols; };
    struct Connection { std::uint32_t client = 0; };
    static constexpr std::size_t kChunk = 440;  // dati in una risposta: obbliga il client a chiedere i blocchi successivi

    std::uint32_t elementSize(std::uint16_t type, int udt) const {
        if (udt) return udts_.at(udt).size;
        return type == Dint || type == Real || type == Dword ? 4 : type == Int ? 2 : 1;
    }
    template <typename T> static void add(std::string& out, T v) { out.append(reinterpret_cast<const char*>(&v), sizeof(v)); }
    template <typename T> static T get(const std::string& s, std::size_t at) {
        if (at + sizeof(T) > s.size()) throw std::runtime_error("pacchetto troncato");
        T v;
        std::memcpy(&v, s.data() + at, sizeof(v));
        return v;
    }
    static void u8(std::string& o, int v) { add(o, static_cast<std::uint8_t>(v)); }
    static void u16(std::string& o, std::size_t v) { add(o, static_cast<std::uint16_t>(v)); }
    static void u32(std::string& o, std::size_t v) { add(o, static_cast<std::uint32_t>(v)); }

    static bool receive(SOCKET s, std::string& out, std::size_t n) {
        out.resize(n);
        for (std::size_t got = 0; got < n;) {
            const int r = recv(s, out.data() + got, static_cast<int>(n - got), 0);
            if (r <= 0) return false;
            got += static_cast<std::size_t>(r);
        }
        return true;
    }

    void serve(SOCKET s) {
        Connection c;
        std::string header, body;
        try {
            while (receive(s, header, 24) && receive(s, body, get<std::uint16_t>(header, 2))) {
                const int command = get<std::uint16_t>(header, 0);
                std::string reply;
                if (command == 0x65) { reply = body; header.replace(4, 4, std::string("\x11\x22\x33\x44", 4)); }  // apertura della sessione
                else if (command == 0x66) break;
                else if (command == 0x6F) {
                    const auto length = get<std::uint16_t>(body, 14);
                    const std::string answer = request(body.substr(16, length), c);
                    reply = body.substr(0, 14);
                    u16(reply, answer.size());
                    reply += answer;
                } else if (command == 0x70) {
                    const auto length = get<std::uint16_t>(body, 18);
                    const std::string answer = request(body.substr(22, length - 2u), c);
                    reply = body.substr(0, 12);
                    u32(reply, c.client);
                    u16(reply, 0xB1);
                    u16(reply, answer.size() + 2);
                    reply += body.substr(20, 2) + answer;
                } else break;
                std::string packet = header;
                const auto size = static_cast<std::uint16_t>(reply.size());
                std::memcpy(packet.data() + 2, &size, 2);
                packet += reply;
                if (send(s, packet.data(), static_cast<int>(packet.size()), 0) <= 0) break;
            }
        } catch (const std::exception&) {}  // richiesta malformata: si chiude il collegamento
        shutdown(s, SD_BOTH);
    }

    static std::string header(int service, int status, int extended = -1) {
        std::string o;
        u8(o, service | 0x80); u8(o, 0); u8(o, status); u8(o, extended < 0 ? 0 : 1);
        if (extended >= 0) u16(o, static_cast<std::size_t>(extended));
        return o;
    }

    static Path parsePath(const std::string& p) {
        Path out;
        for (std::size_t at = 0; at < p.size();) {
            const int type = get<std::uint8_t>(p, at);
            if (type == 0x91) {
                const std::size_t n = get<std::uint8_t>(p, at + 1);
                out.symbols.push_back({p.substr(at + 2, n)});
                at += 2 + n + n % 2;
                continue;
            }
            const int form = type & 3;
            const std::uint32_t v = form == 0 ? get<std::uint8_t>(p, at + 1) : form == 1 ? get<std::uint16_t>(p, at + 2) : get<std::uint32_t>(p, at + 2);
            at += form == 0 ? 2 : form == 1 ? 4 : 6;
            if ((type & 0xFC) == 0x20) out.cls = static_cast<int>(v);
            else if ((type & 0xFC) == 0x24) out.instance = v;
            else if ((type & 0xFC) == 0x28) out.symbols.push_back({"", v});
            else throw std::runtime_error("segmento sconosciuto");
        }
        return out;
    }

    Target find(const std::vector<Segment>& path) {
        std::size_t i = 0;
        std::string name = path.empty() ? "" : path[i++].name;
        if (name.starts_with("Program:") && i < path.size()) name += "." + path[i++].name;
        for (auto& t : tags_) {
            if (t.name != name) continue;
            Target out{t.data.data(), t.type, t.udt, t.data.size()};
            std::vector<std::uint32_t> dims = t.dims;
            std::size_t offset = 0, span = t.data.size();
            while (i < path.size()) {
                if (path[i].name.empty()) {
                    for (const auto d : dims) {
                        if (i >= path.size() || !path[i].name.empty() || path[i].index >= d) return {};
                        span /= d;
                        offset += path[i++].index * span;
                    }
                    if (dims.empty()) return {};
                    dims.clear();
                    out.available = t.data.size() - offset;
                } else {
                    if (!out.udt || !dims.empty()) return {};
                    const Field* field = nullptr;
                    for (const auto& f : udts_.at(out.udt).fields) if (f.name == path[i].name) field = &f;
                    if (!field) return {};
                    ++i;
                    offset += field->offset;
                    out.type = field->type;
                    out.udt = field->udt;
                    span = out.available = elementSize(field->type, field->udt) * std::max<std::size_t>(1, field->count);
                    dims = field->count ? std::vector<std::uint32_t>{field->count} : std::vector<std::uint32_t>{};
                }
            }
            out.data = t.data.data() + offset;
            return out;
        }
        return {};
    }

    std::string request(const std::string& m, Connection& c) {
        const int service = get<std::uint8_t>(m, 0);
        const std::size_t words = get<std::uint8_t>(m, 1);
        const Path path = parsePath(m.substr(2, words * 2));
        const std::string in = m.substr(2 + words * 2);
        std::lock_guard lock(mutex_);
        return dispatch(service, path, in, c);
    }

    std::string dispatch(int service, const Path& path, const std::string& in, Connection& c) {
        if (path.cls == 6) {
            if (service == 0x52) {  // Unconnected Send: la richiesta vera e' all'interno
                const std::size_t n = get<std::uint16_t>(in, 2);
                const std::string m = in.substr(4, n);
                const std::size_t route = 4 + n + n % 2;
                if (!rightSlot(in.substr(route + 2))) return header(service, 1, 0x0312);
                const std::size_t words = get<std::uint8_t>(m, 1);
                return dispatch(get<std::uint8_t>(m, 0), parsePath(m.substr(2, words * 2)), m.substr(2 + words * 2), c);
            }
            if (service == 0x54 || service == 0x5B) {
                const std::size_t params = service == 0x5B ? 4 : 2;
                if (!rightSlot(in.substr(2 + 4 + 4 + 2 + 2 + 4 + 4 + 2 * (4 + params) + 1 + 1))) return header(service, 1, 0x0312);
                c.client = get<std::uint32_t>(in, 6);
                ++opened_;
                std::string o = header(service, 0);
                u32(o, 0x1000u + static_cast<unsigned>(opened_));
                u32(o, c.client);
                o += in.substr(10, 8) + in.substr(22, 4) + in.substr(26 + params, 4);
                u16(o, 0);
                return o;
            }
            if (service == 0x4E) { std::string o = header(service, 0) + in.substr(2, 8); u16(o, 0); return o; }
        }
        if (path.cls == 2 && service == 0x0A) {
            const std::size_t count = get<std::uint16_t>(in, 0);
            std::string offsets, data;
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t from = get<std::uint16_t>(in, 2 + 2 * i), to = i + 1 < count ? get<std::uint16_t>(in, 4 + 2 * i) : in.size();
                const std::string m = in.substr(from, to - from);
                const std::size_t words = get<std::uint8_t>(m, 1);
                u16(offsets, 2 + 2 * count + data.size());
                data += dispatch(get<std::uint8_t>(m, 0), parsePath(m.substr(2, words * 2)), m.substr(2 + words * 2), c);
            }
            std::string o = header(service, 0);
            u16(o, count);
            return o + offsets + data;
        }
        if (path.cls == 1 && service == 1) {
            std::string o = header(service, 0);
            u16(o, options_.vendor); u16(o, 14); u16(o, 166); u8(o, 33); u8(o, 11); u16(o, 0x60); u32(o, 0x12345678);
            u8(o, static_cast<int>(options_.product.size()));
            return o + options_.product;
        }
        if (path.cls == 0x6B && service == 0x55) return listTags(service, path, in);
        if (path.cls == 0x6C) return describeUdt(service, path, in);
        if (!path.symbols.empty() && (service == 0x4C || service == 0x52)) {
            const Target t = find(path.symbols);
            if (!t.data) return header(service, 5, 0);
            const std::size_t size = elementSize(t.type, t.udt) * get<std::uint16_t>(in, 0), offset = service == 0x52 ? get<std::uint32_t>(in, 2) : 0;
            if (size > t.available || offset > size) return header(service, 0xFF, 0x2105);
            const std::size_t n = std::min(kChunk, size - offset);
            std::string o = header(service, offset + n < size ? 6 : 0);
            if (t.udt) { u16(o, 0x02A0); u16(o, 0x4000u + static_cast<unsigned>(t.udt)); }
            else u16(o, t.type);
            return o.append(t.data + offset, n);
        }
        return header(service, 8);
    }

    // Percorso "porta 1, slot n" all'inizio della rotta.
    bool rightSlot(const std::string& route) const { return route.size() >= 2 && route[0] == 1 && route[1] == options_.slot; }

    std::string listTags(int service, const Path& path, const std::string& in) const {
        if (!options_.lists) return header(service, 8);
        const std::string program = path.symbols.empty() ? "" : path.symbols[0].name + ".";
        std::string data;
        bool more = false;
        // Istanze: i programmi prima dei tag, come voci dell'elenco generale.
        std::vector<std::pair<std::string, const TagData*>> entries;
        for (const auto& t : tags_) {
            const bool scoped = t.name.starts_with("Program:");
            if (program.empty() && scoped) {
                const std::string name = t.name.substr(0, t.name.find('.'));
                bool known = false;
                for (const auto& e : entries) known = known || e.first == name;
                if (!known) entries.push_back({name, nullptr});
            } else if (program.empty()) entries.push_back({t.name, &t});
            else if (t.name.starts_with(program)) entries.push_back({t.name.substr(program.size()), &t});
        }
        for (std::uint32_t i = 0; i < entries.size(); ++i) {
            if (i + 1 < path.instance) continue;
            const auto& [name, t] = entries[i];
            std::string e;
            u32(e, i + 1);
            for (std::size_t a = 0; a < get<std::uint16_t>(in, 0); ++a) {
                switch (get<std::uint16_t>(in, 2 + 2 * a)) {
                    case 1: u16(e, name.size()); e += name; break;
                    case 2: u16(e, t ? (t->udt ? 0x8000u | static_cast<unsigned>(t->udt) : t->type) | t->dims.size() << 13 : 0x1068); break;
                    case 7: u16(e, t ? elementSize(t->type, t->udt) : 0); break;
                    case 8: for (std::size_t d = 0; d < 3; ++d) u32(e, t && d < t->dims.size() ? t->dims[d] : 0); break;
                    default: return header(service, 0x14);
                }
            }
            if (data.size() + e.size() > kChunk) { more = true; break; }
            data += e;
        }
        if (options_.brokenLists && !more) data += '\0';
        return header(service, more ? 6 : 0) + data;
    }

    std::string describeUdt(int service, const Path& path, const std::string& in) const {
        const auto it = udts_.find(static_cast<int>(path.instance));
        if (it == udts_.end()) return header(service, 5, 0);
        const Udt& u = it->second;
        std::string def;
        for (const auto& f : u.fields) {
            u16(def, f.count);
            u16(def, (f.udt ? 0x8000u | static_cast<unsigned>(f.udt) : f.type) | (f.count ? 0x2000u : 0u));
            u32(def, f.offset);
        }
        def += u.name + ";n" + '\0';
        for (const auto& f : u.fields) def += f.name + '\0';
        if (service == 3) {
            const std::size_t count = get<std::uint16_t>(in, 0);
            std::string o = header(service, 0);
            u16(o, count);
            for (std::size_t i = 0; i < count; ++i) {
                const int a = get<std::uint16_t>(in, 2 + 2 * i);
                u16(o, static_cast<std::size_t>(a));
                u16(o, 0);
                if (a == 1) u16(o, 0x4000u + path.instance);
                else if (a == 2) u16(o, u.fields.size());
                else if (a == 4) u32(o, (def.size() + 23 + 3) / 4);
                else if (a == 5) u32(o, u.size);
                else return header(service, 0x14);
            }
            return o;
        }
        if (service == 0x4C) {
            const std::size_t offset = get<std::uint32_t>(in, 0), n = std::min({static_cast<std::size_t>(get<std::uint16_t>(in, 4)), kChunk, def.size() - std::min(offset, def.size())});
            return header(service, offset + n < def.size() ? 6 : 0) + def.substr(std::min(offset, def.size()), n);
        }
        return header(service, 8);
    }

    Options options_;
    SOCKET listener_ = INVALID_SOCKET;
    std::uint16_t port_ = 0;
    std::map<int, Udt> udts_;
    std::list<TagData> tags_;
    std::mutex mutex_, clientsMutex_;
    std::vector<SOCKET> clients_;
    std::vector<std::thread> threads_;
    std::atomic<int> opened_{0};
    std::thread acceptor_;
};

}  // namespace im::test

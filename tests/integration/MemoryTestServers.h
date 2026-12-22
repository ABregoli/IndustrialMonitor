#pragma once
// PLC simulati su localhost letti per indirizzo di memoria: Schneider (Modbus TCP) e
// Siemens (il server di snap7).
#include <winsock2.h>
#include <ws2tcpip.h>

#include <snap7.h>

#include <atomic>
#include <bit>
#include <cstdint>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace im::test {

inline std::uint16_t freeLocalPort() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    int len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    closesocket(s);
    WSACleanup();
    return ntohs(a.sin_port);
}

// Come un PLC Schneider: fuori dalla memoria configurata risponde con l'eccezione 2.
class SchneiderServer {
public:
    explicit SchneiderServer(std::uint16_t port = 0, std::size_t words = 1000, std::size_t bits = 256) : words_(words), bits_(bits) {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        if (bind(listener_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) throw std::runtime_error("bind");
        listen(listener_, 4);
        int len = sizeof a;
        getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] { serve(); });
    }
    ~SchneiderServer() {
        stop_ = true;
        closesocket(listener_);
        drop();
        thread_.join();
        WSACleanup();
    }
    std::string url() const { return "modbus://127.0.0.1:" + std::to_string(port_); }
    std::uint16_t port() const { return port_; }
    void word(std::size_t i, std::uint16_t v) { std::lock_guard lock(mutex_); words_.at(i) = v; }
    void dword(std::size_t i, std::uint32_t v) { word(i, static_cast<std::uint16_t>(v & 0xFFFF)); word(i + 1, static_cast<std::uint16_t>(v >> 16)); }
    void real(std::size_t i, float v) { dword(i, std::bit_cast<std::uint32_t>(v)); }
    void bit(std::size_t i, bool v) { std::lock_guard lock(mutex_); bits_.at(i) = v; }
    std::atomic<int> requests{0}, unit{-1}, failure{0};  // failure = codice di eccezione da restituire sempre

private:
    // Chiude il socket una volta sola, da qualunque thread: e' cio' che interrompe recv().
    void drop() { if (const SOCKET c = client_.exchange(INVALID_SOCKET); c != INVALID_SOCKET) closesocket(c); }
    void serve() {
        while (!stop_) {
            const SOCKET c = accept(listener_, nullptr, nullptr);
            if (c == INVALID_SOCKET) return;
            client_ = c;
            unsigned char q[12];
            while (recv(c, reinterpret_cast<char*>(q), 12, MSG_WAITALL) == 12) {
                ++requests;
                unit = q[6];
                const std::size_t at = q[8] << 8 | q[9], n = q[10] << 8 | q[11];
                std::vector<unsigned char> r{q[0], q[1], 0, 0, 0, 0, q[6]};
                std::lock_guard lock(mutex_);
                const std::size_t size = q[7] == 1 ? bits_.size() : q[7] == 3 ? words_.size() : 0;
                const int error = failure ? failure.load() : size == 0 ? 1 : at + n > size ? 2 : 0;
                if (error) {
                    r.insert(r.end(), {static_cast<unsigned char>(q[7] | 0x80), static_cast<unsigned char>(error)});
                } else if (q[7] == 1) {
                    std::vector<unsigned char> packed((n + 7) / 8);
                    for (std::size_t i = 0; i < n; ++i) if (bits_[at + i]) packed[i / 8] |= static_cast<unsigned char>(1 << i % 8);
                    r.insert(r.end(), {1, static_cast<unsigned char>(packed.size())});
                    r.insert(r.end(), packed.begin(), packed.end());
                } else {
                    r.insert(r.end(), {3, static_cast<unsigned char>(n * 2)});
                    for (std::size_t i = 0; i < n; ++i) { r.push_back(static_cast<unsigned char>(words_[at + i] >> 8)); r.push_back(static_cast<unsigned char>(words_[at + i] & 0xFF)); }
                }
                r[5] = static_cast<unsigned char>(r.size() - 6);
                send(c, reinterpret_cast<const char*>(r.data()), static_cast<int>(r.size()), 0);
            }
            drop();
        }
    }
    std::mutex mutex_;
    std::vector<std::uint16_t> words_;
    std::vector<bool> bits_;
    SOCKET listener_;
    std::atomic<SOCKET> client_{INVALID_SOCKET};
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

class SiemensServer {
public:
    explicit SiemensServer(std::uint16_t port = 0) : port_(port ? port : freeLocalPort()), merker_(64), server_(Srv_Create()) {
        Srv_SetParam(server_, p_u16_LocalPort, &port_);
        Srv_RegisterArea(server_, srvAreaMK, 0, merker_.data(), static_cast<int>(merker_.size()));
    }
    ~SiemensServer() {
        Srv_Stop(server_);
        Srv_Destroy(&server_);
    }
    void addBlock(int number, std::size_t bytes) {
        auto& b = blocks_[number];
        b.resize(bytes);
        Srv_RegisterArea(server_, srvAreaDB, static_cast<word>(number), b.data(), static_cast<int>(bytes));
    }
    void start() { if (const int e = Srv_StartTo(server_, "127.0.0.1")) throw std::runtime_error("server S7: errore " + std::to_string(e)); }
    std::string url() const { return "s7://127.0.0.1:" + std::to_string(port_); }
    std::uint16_t port() const { return port_; }
    // Scrive `bytes` byte, prima il piu' significativo, come nella memoria di un S7.
    void set(int block, std::size_t at, std::uint32_t v, int bytes = 2) {
        auto& b = block ? blocks_.at(block) : merker_;
        Srv_LockArea(server_, block ? srvAreaDB : srvAreaMK, static_cast<word>(block));
        for (int i = 0; i < bytes; ++i) b.at(at + static_cast<std::size_t>(i)) = static_cast<std::uint8_t>(v >> 8 * (bytes - 1 - i));
        Srv_UnlockArea(server_, block ? srvAreaDB : srvAreaMK, static_cast<word>(block));
    }
    void real(int block, std::size_t at, float v) { set(block, at, std::bit_cast<std::uint32_t>(v), 4); }

private:
    std::uint16_t port_;
    std::vector<std::uint8_t> merker_;
    std::map<int, std::vector<std::uint8_t>> blocks_;
    S7Object server_;
};

}  // namespace im::test

#include "communication/ModbusTcpClient.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <memory>
#include <stdexcept>

namespace im {
namespace {
struct WinsockSession {
    WinsockSession() {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("Winsock non disponibile");
    }
    ~WinsockSession() { WSACleanup(); }
};
void ensureWinsock() { static WinsockSession session; }
}  // namespace

ModbusTcpClient::ModbusTcpClient(std::string host, std::uint16_t port, int timeoutMs)
    : host_(std::move(host)), port_(port), timeoutMs_(timeoutMs) { ensureWinsock(); }

ModbusTcpClient::~ModbusTcpClient() { close(); }

void ModbusTcpClient::close() {
    if (socket_ != kInvalid) closesocket(static_cast<SOCKET>(socket_));
    socket_ = kInvalid;
}

void ModbusTcpClient::connect() {
    close();
    const std::string where = host_ + ":" + std::to_string(port_);
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* raw = nullptr;
    if (getaddrinfo(host_.c_str(), std::to_string(port_).c_str(), &hints, &raw) != 0)
        throw std::runtime_error("Modbus: host non risolto " + where);
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> list(raw, &freeaddrinfo);
    for (const addrinfo* a = list.get(); a; a = a->ai_next) {
        const SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        bool ok = ::connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0;
        if (!ok && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set writable, failed;
            FD_ZERO(&writable);
            FD_ZERO(&failed);
            FD_SET(s, &writable);
            FD_SET(s, &failed);
            timeval tv{timeoutMs_ / 1000, (timeoutMs_ % 1000) * 1000};
            ok = select(0, nullptr, &writable, &failed, &tv) > 0 && FD_ISSET(s, &writable);
        }
        if (!ok) { closesocket(s); continue; }
        nonBlocking = 0;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        const DWORD timeout = static_cast<DWORD>(timeoutMs_);
        const BOOL noDelay = TRUE;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof noDelay);
        socket_ = s;
        return;
    }
    throw std::runtime_error("Modbus: connessione non riuscita a " + where);
}

void ModbusTcpClient::sendAll(const std::uint8_t* data, int size) {
    while (size > 0) {
        const int n = send(static_cast<SOCKET>(socket_), reinterpret_cast<const char*>(data), size, 0);
        if (n <= 0) { close(); throw std::runtime_error("Modbus: invio interrotto"); }
        data += n;
        size -= n;
    }
}

void ModbusTcpClient::receiveAll(std::uint8_t* data, int size) {
    while (size > 0) {
        const int n = recv(static_cast<SOCKET>(socket_), reinterpret_cast<char*>(data), size, 0);
        if (n <= 0) { close(); throw std::runtime_error("Modbus: nessuna risposta"); }
        data += n;
        size -= n;
    }
}

std::vector<std::uint16_t> ModbusTcpClient::readHoldingRegisters(std::uint8_t unit, std::uint16_t address, std::uint16_t count) {
    if (count == 0 || count > 125) throw std::invalid_argument("Modbus: numero di registri non valido");
    if (!connected()) throw std::runtime_error("Modbus: non connesso");
    const std::uint16_t id = ++transaction_;
    const auto hi = [](std::uint16_t v) { return static_cast<std::uint8_t>(v >> 8); };
    const auto lo = [](std::uint16_t v) { return static_cast<std::uint8_t>(v & 0xFF); };
    const std::uint8_t request[12] = {hi(id), lo(id), 0, 0, 0, 6, unit, 0x03, hi(address), lo(address), hi(count), lo(count)};
    sendAll(request, sizeof request);

    std::uint8_t header[8];
    receiveAll(header, sizeof header);
    const int length = header[4] << 8 | header[5];
    const bool coherent = header[0] == hi(id) && header[1] == lo(id) && header[2] == 0 && header[3] == 0 && header[6] == unit;
    if (!coherent || length < 3 || length > 253) { close(); throw std::runtime_error("Modbus: risposta incoerente"); }
    std::vector<std::uint8_t> body(static_cast<std::size_t>(length) - 2);
    receiveAll(body.data(), static_cast<int>(body.size()));
    // Un'eccezione Modbus e' una risposta valida: la connessione resta utilizzabile.
    if (header[7] == 0x83) throw std::runtime_error("Modbus: eccezione codice " + std::to_string(body[0]));
    if (header[7] != 0x03 || body.size() != 1u + count * 2u || body[0] != count * 2) {
        close();
        throw std::runtime_error("Modbus: risposta incoerente");
    }
    std::vector<std::uint16_t> out(count);
    for (std::size_t i = 0; i < count; ++i) out[i] = static_cast<std::uint16_t>(body[1 + i * 2] << 8 | body[2 + i * 2]);
    return out;
}

}  // namespace im

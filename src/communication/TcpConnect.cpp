#include "communication/TcpConnect.h"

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
}  // namespace

std::uintptr_t connectTcp(const std::string& host, std::uint16_t port, int timeoutMs, std::string* ipv4) {
    static WinsockSession session;
    const std::string where = host + ":" + std::to_string(port);
    addrinfo hints{};
    hints.ai_family = ipv4 ? AF_INET : AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* raw = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &raw) != 0)
        throw std::runtime_error("host non risolto " + where);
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
            timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
            ok = select(0, nullptr, &writable, &failed, &tv) > 0 && FD_ISSET(s, &writable);
        }
        if (!ok) { closesocket(s); continue; }
        nonBlocking = 0;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        const DWORD timeout = static_cast<DWORD>(timeoutMs);
        const BOOL noDelay = TRUE;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof timeout);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof noDelay);
        if (ipv4) {
            char text[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(a->ai_addr)->sin_addr, text, sizeof text);
            *ipv4 = text;
        }
        return s;
    }
    throw std::runtime_error("connessione non riuscita a " + where);
}

void closeTcp(std::uintptr_t socket) { closesocket(static_cast<SOCKET>(socket)); }

}  // namespace im

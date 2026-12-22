#include "network/SecureChannel.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>

#include <mbedtls/ecp.h>
#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <iterator>
#include <vector>

#include "core/Path.h"

namespace im {
namespace {
using Clock = std::chrono::steady_clock;

void startWinsock() {
    static const int rc = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }();
    if (rc != 0) throw NetworkError("Winsock non disponibile");
}

// Il generatore di Windows non ha stato: puo' essere condiviso fra i thread.
int systemRandom(void*, unsigned char* out, std::size_t n) {
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? 0 : MBEDTLS_ERR_PK_ALLOC_FAILED;
}

void check(int rc, const char* what) {
    if (rc >= 0) return;
    char text[128];
    mbedtls_strerror(rc, text, sizeof text);
    throw NetworkError(std::string(what) + ": " + text);
}

std::string fingerprintOf(const mbedtls_x509_crt& c) {
    unsigned char hash[32];
    check(mbedtls_sha256(c.raw.p, c.raw.len, hash, 0), "Impronta del certificato");
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char b : hash) {
        if (!out.empty()) out += ':';
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

const unsigned char* bytes(const std::string& s) { return reinterpret_cast<const unsigned char*>(s.c_str()); }

struct Certificate {
    mbedtls_x509_crt crt;
    mbedtls_pk_context key;
    Certificate() { mbedtls_x509_crt_init(&crt); mbedtls_pk_init(&key); }
    ~Certificate() { mbedtls_x509_crt_free(&crt); mbedtls_pk_free(&key); }
    Certificate(const Certificate&) = delete;
    Certificate& operator=(const Certificate&) = delete;
    void load(const std::string& crtPem, const std::string& keyPem) {
        check(mbedtls_x509_crt_parse(&crt, bytes(crtPem), crtPem.size() + 1), "Certificato del server");
        check(mbedtls_pk_parse_key(&key, bytes(keyPem), keyPem.size() + 1, nullptr, 0, systemRandom, nullptr), "Chiave del server");
        check(mbedtls_pk_check_pair(&crt.pk, &key, systemRandom, nullptr), "Certificato e chiave del server");
    }
};

// La chiave privata e' leggibile solo da chi la crea, dagli amministratori e dal sistema.
void writePrivate(const std::string& path, const std::string& text) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;OW)", SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        throw std::runtime_error("Protezione della chiave del server non riuscita");
    const HANDLE h = CreateFileW(pathFromUtf8(path).c_str(), GENERIC_WRITE, 0, &sa, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(sa.lpSecurityDescriptor);
    DWORD written = 0;
    const bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) throw std::runtime_error("Impossibile salvare " + path);
}

bool waitSocket(SOCKET s, bool write, Clock::time_point deadline) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (left <= 0) return false;
    fd_set set, failed;
    FD_ZERO(&set); FD_SET(s, &set);
    FD_ZERO(&failed); FD_SET(s, &failed);
    timeval tv{static_cast<long>(left / 1000), static_cast<long>(left % 1000 * 1000)};
    return select(0, write ? nullptr : &set, write ? &set : nullptr, &failed, &tv) > 0;
}

void prepare(SOCKET s) {
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    const BOOL on = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
}
}  // namespace

ServerIdentity ServerIdentity::loadOrCreate(const std::string& path) {
    ServerIdentity id;
    const auto file = pathFromUtf8(path);
    if (!std::filesystem::exists(file)) {
        Certificate c;
        check(mbedtls_pk_setup(&c.key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)), "Creazione della chiave");
        check(mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(c.key), systemRandom, nullptr), "Creazione della chiave");
        mbedtls_x509write_cert w;
        mbedtls_x509write_crt_init(&w);
        std::vector<unsigned char> crt(4096), key(4096);
        unsigned char serial[16];
        int rc = systemRandom(nullptr, serial, sizeof serial);
        serial[0] = static_cast<unsigned char>((serial[0] & 0x7F) | 0x40);  // positivo e di lunghezza piena
        mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&w, &c.key);
        mbedtls_x509write_crt_set_issuer_key(&w, &c.key);
        if (rc == 0) rc = mbedtls_x509write_crt_set_serial_raw(&w, serial, sizeof serial);
        if (rc == 0) rc = mbedtls_x509write_crt_set_subject_name(&w, "CN=Industrial Monitor Server");
        if (rc == 0) rc = mbedtls_x509write_crt_set_issuer_name(&w, "CN=Industrial Monitor Server");
        if (rc == 0) rc = mbedtls_x509write_crt_set_validity(&w, "20250101000000", "20991231235959");
        if (rc == 0) rc = mbedtls_x509write_crt_pem(&w, crt.data(), crt.size(), systemRandom, nullptr);
        if (rc == 0) rc = mbedtls_pk_write_key_pem(&c.key, key.data(), key.size());
        mbedtls_x509write_crt_free(&w);
        check(rc, "Creazione del certificato");
        std::filesystem::create_directories(file.parent_path());
        writePrivate(path, std::string(reinterpret_cast<char*>(crt.data())) + reinterpret_cast<char*>(key.data()));
    }
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    // Il file contiene certificato e chiave: mbedTLS estrae da ciascuno la parte richiesta.
    const auto split = text.find("-----BEGIN EC PRIVATE KEY-----");
    if (split == std::string::npos) throw std::runtime_error("Certificato del server non leggibile: " + path);
    id.certificate = text.substr(0, split);
    id.key = text.substr(split);
    Certificate c;
    c.load(id.certificate, id.key);
    id.fingerprint = fingerprintOf(c.crt);
    return id;
}

struct SecureChannel::Impl {
    SOCKET socket = INVALID_SOCKET;
    std::atomic<bool> aborted{false};
    bool established = false;
    Clock::time_point deadline;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    Certificate own;

    Impl() { mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&config); }
    ~Impl() {
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&config);
        if (socket != INVALID_SOCKET) closesocket(socket);
    }

    // Una sola scadenza per messaggio: chi invia un byte alla volta non trattiene il thread.
    template <typename Op>
    int transfer(bool write, Op&& op) {
        for (;;) {
            if (aborted) return MBEDTLS_ERR_SSL_CONN_EOF;
            const int n = op();
            if (n >= 0) return n;
            if (WSAGetLastError() != WSAEWOULDBLOCK) return MBEDTLS_ERR_SSL_CONN_EOF;
            if (!waitSocket(socket, write, deadline)) return MBEDTLS_ERR_SSL_TIMEOUT;
        }
    }
    static int onSend(void* p, const unsigned char* d, std::size_t n) {
        auto* self = static_cast<Impl*>(p);
        return self->transfer(true, [&] { return ::send(self->socket, reinterpret_cast<const char*>(d), static_cast<int>(n), 0); });
    }
    static int onReceive(void* p, unsigned char* d, std::size_t n) {
        auto* self = static_cast<Impl*>(p);
        return self->transfer(false, [&] { return ::recv(self->socket, reinterpret_cast<char*>(d), static_cast<int>(n), 0); });
    }

    void setup(int endpoint) {
        check(mbedtls_ssl_config_defaults(&config, endpoint, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT), "TLS");
        // TLS 1.3 di mbedTLS usa uno stato globale non protetto fra thread: si resta su 1.2 con soli cifrari AEAD ed ECDHE.
        mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        static constexpr int ciphers[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, 0};
        mbedtls_ssl_conf_ciphersuites(&config, ciphers);
        mbedtls_ssl_conf_rng(&config, systemRandom, nullptr);
        // Il certificato e' autofirmato: vale l'impronta, confrontata dal chiamante.
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_NONE);
        if (endpoint == MBEDTLS_SSL_IS_SERVER) check(mbedtls_ssl_conf_own_cert(&config, &own.crt, &own.key), "TLS");
        check(mbedtls_ssl_setup(&ssl, &config), "TLS");
        mbedtls_ssl_set_bio(&ssl, this, onSend, onReceive, nullptr);
    }

    void setDeadline(int ms) { deadline = Clock::now() + std::chrono::milliseconds(ms); }

    // Falso se la controparte chiude prima del primo byte.
    bool readAll(char* out, std::size_t n) {
        for (std::size_t at = 0; at < n;) {
            const int rc = mbedtls_ssl_read(&ssl, reinterpret_cast<unsigned char*>(out) + at, n - at);
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY && at == 0) return false;
            if (rc == 0) throw NetworkError("Collegamento interrotto");
            check(rc, "Ricezione");
            at += static_cast<std::size_t>(rc);
        }
        return true;
    }
    void writeAll(const char* data, std::size_t n) {
        while (n > 0) {
            const int rc = mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char*>(data), n);
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            check(rc, "Invio");
            data += rc;
            n -= static_cast<std::size_t>(rc);
        }
    }
};

SecureChannel::SecureChannel() : impl_(std::make_unique<Impl>()) {}

SecureChannel::~SecureChannel() {
    if (impl_->established && !impl_->aborted) {
        impl_->setDeadline(500);
        mbedtls_ssl_close_notify(&impl_->ssl);
    }
}

void SecureChannel::handshake(int timeoutMs) {
    impl_->setDeadline(timeoutMs);
    int rc = 0;
    do rc = mbedtls_ssl_handshake(&impl_->ssl);
    while (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE);
    check(rc, "Collegamento protetto");
    impl_->established = true;
}

std::unique_ptr<SecureChannel> SecureChannel::connect(const std::string& host, int port, int timeoutMs) {
    startWinsock();
    addrinfo hints{}, *list = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list) != 0) throw NetworkError("Nome del server non trovato: " + host);
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(list, freeaddrinfo);

    std::unique_ptr<SecureChannel> channel(new SecureChannel);
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    for (const addrinfo* a = list; a; a = a->ai_next) {
        const SOCKET s = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        prepare(s);
        bool ok = ::connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0;
        if (!ok && WSAGetLastError() == WSAEWOULDBLOCK && waitSocket(s, true, deadline)) {
            int error = 0, size = sizeof error;
            ok = getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && error == 0;
        }
        if (ok) { channel->impl_->socket = s; break; }
        closesocket(s);
    }
    if (channel->impl_->socket == INVALID_SOCKET) throw NetworkError("Server " + host + ":" + std::to_string(port) + " non raggiungibile");
    channel->impl_->setup(MBEDTLS_SSL_IS_CLIENT);
    check(mbedtls_ssl_set_hostname(&channel->impl_->ssl, nullptr), "TLS");
    channel->handshake(timeoutMs);
    const auto* peer = mbedtls_ssl_get_peer_cert(&channel->impl_->ssl);
    if (!peer) throw NetworkError("Il server non ha presentato un certificato");
    channel->fingerprint_ = fingerprintOf(*peer);
    return channel;
}

std::unique_ptr<SecureChannel> SecureChannel::accept(std::uintptr_t socket, const ServerIdentity& identity, int timeoutMs) {
    std::unique_ptr<SecureChannel> channel(new SecureChannel);
    channel->impl_->socket = static_cast<SOCKET>(socket);
    prepare(channel->impl_->socket);
    channel->impl_->own.load(identity.certificate, identity.key);
    channel->impl_->setup(MBEDTLS_SSL_IS_SERVER);
    channel->handshake(timeoutMs);
    return channel;
}

void SecureChannel::send(const std::string& message, int timeoutMs) {
    impl_->setDeadline(timeoutMs);
    const auto size = static_cast<std::uint32_t>(message.size());
    impl_->writeAll(reinterpret_cast<const char*>(&size), sizeof size);
    impl_->writeAll(message.data(), message.size());
}

bool SecureChannel::receive(std::string& message, std::size_t maxSize, int timeoutMs) {
    impl_->setDeadline(timeoutMs);
    std::uint32_t size = 0;
    if (!impl_->readAll(reinterpret_cast<char*>(&size), sizeof size)) return false;
    if (size > maxSize) throw NetworkError("Messaggio troppo grande");
    message.resize(size);
    if (size > 0 && !impl_->readAll(message.data(), size)) throw NetworkError("Collegamento interrotto");
    return true;
}

void SecureChannel::abort() {
    impl_->aborted = true;
    ::shutdown(impl_->socket, SD_BOTH);
}

Listener::Listener(const std::string& address, int port) : socket_(INVALID_SOCKET) {
    startWinsock();
    addrinfo hints{}, *list = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE | AI_NUMERICHOST;
    if (getaddrinfo(address.c_str(), std::to_string(port).c_str(), &hints, &list) != 0) throw NetworkError("Indirizzo di ascolto non valido: " + address);
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(list, freeaddrinfo);
    const SOCKET s = ::socket(list->ai_family, list->ai_socktype, list->ai_protocol);
    const BOOL on = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_storage bound{};
    int size = sizeof bound;
    if (s == INVALID_SOCKET || ::bind(s, list->ai_addr, static_cast<int>(list->ai_addrlen)) != 0 || ::listen(s, 16) != 0 ||
        getsockname(s, reinterpret_cast<sockaddr*>(&bound), &size) != 0) {
        if (s != INVALID_SOCKET) closesocket(s);
        throw NetworkError("Porta " + std::to_string(port) + " non disponibile su " + address);
    }
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    socket_ = s;
    port_ = ntohs(bound.ss_family == AF_INET6 ? reinterpret_cast<sockaddr_in6&>(bound).sin6_port : reinterpret_cast<sockaddr_in&>(bound).sin_port);
}

Listener::~Listener() { closesocket(static_cast<SOCKET>(socket_)); }

bool Listener::accept(std::uintptr_t& out, std::string& peer, int timeoutMs) {
    if (!waitSocket(static_cast<SOCKET>(socket_), false, Clock::now() + std::chrono::milliseconds(timeoutMs))) return false;
    sockaddr_storage from{};
    int size = sizeof from;
    const SOCKET s = ::accept(static_cast<SOCKET>(socket_), reinterpret_cast<sockaddr*>(&from), &size);
    if (s == INVALID_SOCKET) return false;
    char host[NI_MAXHOST] = "?";
    getnameinfo(reinterpret_cast<sockaddr*>(&from), size, host, sizeof host, nullptr, 0, NI_NUMERICHOST);
    peer = host;
    out = s;
    return true;
}

void Listener::reject(std::uintptr_t socket) { closesocket(static_cast<SOCKET>(socket)); }

}  // namespace im

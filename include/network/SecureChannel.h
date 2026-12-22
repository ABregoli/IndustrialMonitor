#pragma once
#include <memory>
#include <stdexcept>
#include <string>

namespace im {

class NetworkError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Certificato autofirmato e chiave del server, creati al primo avvio.
// L'impronta SHA-256 del certificato identifica il server presso i client.
struct ServerIdentity {
    std::string certificate, key;  // PEM
    std::string fingerprint;       // AB:CD:...
    static ServerIdentity loadOrCreate(const std::string& utf8Path);
};

// Messaggi con prefisso di lunghezza su TLS 1.2. Un oggetto va usato da un thread
// alla volta; solo abort() puo' essere chiamato da un altro.
class SecureChannel {
public:
    // Lanciano NetworkError. Il client deve confrontare fingerprint() prima di inviare dati.
    static std::unique_ptr<SecureChannel> connect(const std::string& host, int port, int timeoutMs);
    // Assume la proprieta' del socket in ogni caso.
    static std::unique_ptr<SecureChannel> accept(std::uintptr_t socket, const ServerIdentity& identity, int timeoutMs);
    ~SecureChannel();

    const std::string& fingerprint() const { return fingerprint_; }
    void send(const std::string& message, int timeoutMs);
    // Falso se la controparte ha chiuso regolarmente; NetworkError se il collegamento e' caduto.
    bool receive(std::string& message, std::size_t maxSize, int timeoutMs);
    void abort();  // interrompe le operazioni in corso

private:
    struct Impl;
    SecureChannel();
    void handshake(int timeoutMs);
    std::unique_ptr<Impl> impl_;
    std::string fingerprint_;
};

// Socket in ascolto.
class Listener {
public:
    Listener(const std::string& address, int port);  // port = 0: scelta dal sistema
    ~Listener();
    int port() const { return port_; }
    // Restituisce falso allo scadere del tempo.
    bool accept(std::uintptr_t& socket, std::string& peer, int timeoutMs);
    static void reject(std::uintptr_t socket);

private:
    std::uintptr_t socket_;
    int port_ = 0;
};

}  // namespace im

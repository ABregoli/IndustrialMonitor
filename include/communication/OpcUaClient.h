#pragma once
#include <memory>
#include <string>
#include <vector>

namespace im {

// Client OPC UA in sola lettura basato su open62541, le cui intestazioni restano
// confinate nel file di implementazione. Lancia std::runtime_error.
class OpcUaClient {
public:
    struct Options {
        int timeoutMs = 1500;
        std::string securityMode = "None";
        std::string securityPolicy = "Basic256Sha256";
        std::string username, password;
        // Cartella dei certificati, UTF-8: own (client, creato se manca), trusted,
        // issuers, crl, rejected (server rifiutati, da spostare in trusted).
        std::string pkiDirectory;
    };
    // Valore letto: `numbers` ha un elemento per gli scalari, piu' d'uno per i
    // vettori. `error` non vuoto = dato non utilizzabile.
    struct Value {
        std::vector<double> numbers;
        std::string error;
    };

    OpcUaClient(std::string endpointUrl, Options options);
    ~OpcUaClient();
    OpcUaClient(const OpcUaClient&) = delete;
    OpcUaClient& operator=(const OpcUaClient&) = delete;

    void connect(const std::vector<std::string>& nodes);  // nodi letti da read(); vuoto = non configurato
    void close();
    bool connected() const;
    std::vector<Value> read();  // stesso ordine di connect()

    static bool validNode(const std::string& node);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace im

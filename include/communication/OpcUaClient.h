#pragma once
#include "communication/PlcClient.h"

namespace im {

// Client OPC UA in sola lettura basato su open62541, le cui intestazioni restano
// confinate nel file di implementazione. Lancia std::runtime_error.
class OpcUaClient : public PlcClient {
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

    OpcUaClient(std::string endpointUrl, Options options);
    ~OpcUaClient() override;
    OpcUaClient(const OpcUaClient&) = delete;
    OpcUaClient& operator=(const OpcUaClient&) = delete;

    void connect(const std::vector<std::string>& nodes) override;
    void close() override;
    bool connected() const override;
    std::vector<Value> read() override;
    std::vector<Value> read(const std::vector<std::string>& nodes) override;
    // Oggetti e variabili, senza i nodi interni del server; la radice e' la cartella Objects.
    std::vector<Node> browse(const std::string& parent) override;

    static bool validNode(const std::string& node);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace im

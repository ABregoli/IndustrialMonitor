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
    // Nodo trovato da browse().
    struct Node {
        std::string id;      // forma adatta alla configurazione, "nsu=uri;s=Nome"
        std::string name;
        bool variable = false;
        Value value;         // solo per le variabili
    };
    static constexpr const char* kNotNumeric = "tipo non numerico";  // errore di Value per testi e strutture
    static constexpr std::size_t kMaxChildren = 2000;

    OpcUaClient(std::string endpointUrl, Options options);
    ~OpcUaClient();
    OpcUaClient(const OpcUaClient&) = delete;
    OpcUaClient& operator=(const OpcUaClient&) = delete;

    void connect(const std::vector<std::string>& nodes);  // nodi letti da read(); vuoto = non configurato
    void close();
    bool connected() const;
    std::vector<Value> read();  // stesso ordine di connect()

    // Letture occasionali, indipendenti dai nodi di connect(). Un nodo errato
    // produce un Value con errore; un collegamento caduto lancia.
    std::vector<Value> read(const std::vector<std::string>& nodes);
    // Oggetti e variabili sotto `parent` (vuoto = cartella Objects), senza i nodi
    // interni del server. Al massimo kMaxChildren.
    std::vector<Node> browse(const std::string& parent);

    static bool validNode(const std::string& node);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace im

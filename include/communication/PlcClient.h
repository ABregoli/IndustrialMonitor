#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace im {

// Collegamento in sola lettura a un PLC con variabili dotate di nome. Le
// realizzazioni sono OpcUaClient, EtherNetIpClient, SchneiderClient e SiemensClient. Lancia std::runtime_error.
class PlcClient {
public:
    // Valore letto: `numbers` ha un elemento per gli scalari, piu' d'uno per i
    // vettori. `error` non vuoto = dato non utilizzabile.
    struct Value {
        std::vector<double> numbers;
        std::string error;
    };
    // Variabile o contenitore trovato da browse().
    struct Node {
        std::string id;      // forma adatta alla configurazione, "nsu=uri;s=Nome" oppure "Pressa.Stato"
        std::string name;
        bool variable = false;
        Value value;         // solo per le variabili
    };
    static constexpr const char* kNotNumeric = "tipo non numerico";  // errore di Value per testi e strutture
    static constexpr std::size_t kMaxChildren = 2000;

    virtual ~PlcClient() = default;
    virtual void connect(const std::vector<std::string>& nodes) = 0;  // nodi letti da read(); vuoto = non configurato
    virtual void close() = 0;
    virtual bool connected() const = 0;
    virtual std::vector<Value> read() = 0;  // stesso ordine di connect()

    // Letture occasionali, indipendenti dai nodi di connect(). Un nodo errato
    // produce un Value con errore; un collegamento caduto lancia.
    virtual std::vector<Value> read(const std::vector<std::string>& nodes) = 0;
    // Contenuto di `parent` (vuoto = radice). Al massimo kMaxChildren.
    virtual std::vector<Node> browse(const std::string& parent) = 0;
};

}  // namespace im

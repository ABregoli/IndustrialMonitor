#pragma once
#include "communication/PlcClient.h"

namespace im {

// Lettura dei tag via EtherNet/IP con libplctag: ControlLogix, CompactLogix,
// Micro800 e Omron NJ/NX. Il tipo di PLC viene riconosciuto alla connessione.
//
// Indirizzo: eip://host[:porta][/percorso]. Senza percorso si usa quello solito
// del PLC riconosciuto; va scritto quando la CPU non e' nello slot 0 ("/1,3").
// Tag: "Stato", "Pressa.Totali", "Program:Main.Stato", "Codici[2]", "Parola.5"
// (un bit) e "Codici{8}" (i primi otto elementi di un vettore).
class EtherNetIpClient : public PlcClient {
public:
    EtherNetIpClient(const std::string& endpointUrl, int timeoutMs);
    ~EtherNetIpClient() override;
    EtherNetIpClient(const EtherNetIpClient&) = delete;
    EtherNetIpClient& operator=(const EtherNetIpClient&) = delete;

    void connect(const std::vector<std::string>& nodes) override;
    void close() override;
    bool connected() const override;
    std::vector<Value> read() override;
    std::vector<Value> read(const std::vector<std::string>& nodes) override;
    std::vector<Node> browse(const std::string& parent) override;

    static bool validEndpoint(const std::string& url);
    static bool validNode(const std::string& node);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace im

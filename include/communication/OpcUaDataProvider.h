#pragma once
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "communication/IDataProvider.h"
#include "communication/OpcUaClient.h"
#include "communication/RetryTimer.h"

namespace im {

// Provider LIVE per server OPC UA. Le macchine con lo stesso endpoint
// condividono la connessione. Il costruttore verifica la configurazione dei
// nodi e lancia std::runtime_error indicando macchina e campo.
class OpcUaDataProvider : public IDataProvider {
public:
    OpcUaDataProvider(std::vector<MachineConfig> machines, OpcUaClient::Options options);

    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override { return "OPC UA"; }
    void connect() override;
    void disconnect() override;
    AcquisitionSnapshot read() override;

    // Stringa vuota se la mappatura e' completa e ben scritta.
    static std::string validate(const OpcUaMapping& m);
    // Valori del PLC per ogni stato, scritti come "1, 5". Nessun valore = codifica di MachineStatus.
    using StatusCodes = std::array<std::string, kStatusCount>;
    static StatusCodes statusCodes(const std::map<int, MachineStatus>& map);
    static std::map<int, MachineStatus> parseStatusCodes(const StatusCodes& codes, std::string& error);
    // Nodi della macchina nell'ordine atteso da decode().
    static std::vector<std::string> nodes(const OpcUaMapping& m);
    // Lancia std::runtime_error se manca un dato indispensabile.
    static MachineSample decode(const MachineConfig& machine, const OpcUaClient::Value* values);

private:
    struct Machine {
        MachineConfig config;
        std::size_t firstNode = 0;
        std::string lastError;  // registrato solo quando cambia
    };
    struct Endpoint {
        std::unique_ptr<OpcUaClient> client;
        std::vector<std::string> nodes;
        std::vector<Machine> machines;
        RetryTimer retry;
    };
    static bool ensureConnected(Endpoint& e);

    std::map<std::string, Endpoint> endpoints_;
};

}  // namespace im

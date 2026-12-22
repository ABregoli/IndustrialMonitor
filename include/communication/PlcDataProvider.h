#pragma once
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "communication/IDataProvider.h"
#include "communication/OpcUaClient.h"
#include "communication/PlcClient.h"
#include "communication/RetryTimer.h"

namespace im {

// Crea il client adatto all'indirizzo: "opc.tcp://" oppure "eip://". Le opzioni
// OPC UA sono chieste solo se servono. Lancia se l'indirizzo non e' valido.
std::unique_ptr<PlcClient> createPlcClient(const std::string& endpointUrl, const std::function<OpcUaClient::Options()>& opcua, int timeoutMs);

// Provider LIVE per PLC con variabili dotate di nome. Le macchine con lo stesso indirizzo
// condividono la connessione. Il costruttore verifica la configurazione dei
// nodi e lancia std::runtime_error indicando macchina e campo.
class PlcDataProvider : public IDataProvider {
public:
    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override { return name_; }
    void connect() override;
    void disconnect() override;
    AcquisitionSnapshot read() override;

    // Stringa vuota se la mappatura e' completa e ben scritta.
    static std::string validate(const PlcMapping& m);
    // Valori del PLC per ogni stato, scritti come "1, 5". Nessun valore = codifica di MachineStatus.
    using StatusCodes = std::array<std::string, kStatusCount>;
    static StatusCodes statusCodes(const std::map<int, MachineStatus>& map);
    static std::map<int, MachineStatus> parseStatusCodes(const StatusCodes& codes, std::string& error);
    // Nodi della macchina nell'ordine atteso da decode().
    static std::vector<std::string> nodes(const PlcMapping& m);
    // Lancia std::runtime_error se manca un dato indispensabile.
    static MachineSample decode(const PlcMapping& mapping, int machineId, const PlcClient::Value* values);

protected:
    using Factory = std::function<std::unique_ptr<PlcClient>(const std::string& endpointUrl)>;
    // `section` e' il nome della mappatura in machines.json e la categoria nel log.
    PlcDataProvider(std::string name, std::string section, const std::vector<MachineConfig>& machines, PlcMapping MachineConfig::* mapping, const Factory& create);

private:
    struct Machine {
        int id = 0;
        std::string code;
        PlcMapping mapping;
        std::size_t firstNode = 0;
        std::string lastError;  // registrato solo quando cambia
    };
    struct Endpoint {
        std::unique_ptr<PlcClient> client;
        std::vector<std::string> nodes;
        std::vector<Machine> machines;
        RetryTimer retry;
    };
    bool ensureConnected(Endpoint& e);

    std::string name_, section_;
    std::map<std::string, Endpoint> endpoints_;
};

}  // namespace im

#pragma once
#include <map>
#include <memory>
#include <vector>

#include "communication/IDataProvider.h"
#include "communication/ModbusTcpClient.h"

namespace im {

// Provider LIVE. Mappa per macchina, da baseRegister (holding register, word
// alta per prima):
//   +0 stato (0 RUNNING .. 5 OFFLINE)   +1 causa fermo (StopReason)
//   +2/3 pezzi totali  +4/5 buoni  +6/7 scarti
//   +8 velocita' x10 [pezzi/min]        +9 ultimo ciclo x100 [s]
//   +10..13 codici allarme attivi (0 = nessuno)
class ModbusDataProvider : public IDataProvider {
public:
    static constexpr int kRegisterCount = 14;

    ModbusDataProvider(std::vector<MachineConfig> machines, int timeoutMs);

    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override { return "Modbus TCP"; }
    void connect() override;
    void disconnect() override;
    AcquisitionSnapshot read() override;

    static MachineSample decode(int machineId, const std::vector<std::uint16_t>& registers);

private:
    struct Endpoint {
        std::unique_ptr<ModbusTcpClient> client;
        TimeMs retryAt = 0;
        int backoffMs = 1000;
    };
    Endpoint& endpoint(const ModbusMapping& m);
    bool ensureConnected(Endpoint& e);

    std::vector<MachineConfig> machines_;
    int timeoutMs_;
    std::map<std::pair<std::string, int>, Endpoint> endpoints_;  // piu' macchine possono condividere un gateway
};

}  // namespace im

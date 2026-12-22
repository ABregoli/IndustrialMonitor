#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <vector>

#include "core/Types.h"

namespace im {

// Stato operativo delle macchine: rileva le transizioni e ne produce lo storico.
class MachineManager {
public:
    using StateSink = std::function<void(const StateRecord&)>;

    MachineManager(std::vector<MachineConfig> machines, std::int64_t firstStateId, StateSink sink);

    const std::vector<MachineConfig>& machines() const { return machines_; }
    const MachineConfig* find(int id) const;

    // Registra lo stato all'istante ts; emette il record chiuso e quello nuovo solo se cambia.
    void update(int machineId, MachineStatus status, StopReason reason, TimeMs ts);
    StateRecord current(int machineId) const;
    std::int64_t nextId() const;
    // Chiude tutti gli stati aperti (arresto dell'applicazione).
    void closeAll(TimeMs ts);

private:
    std::vector<MachineConfig> machines_;
    mutable std::mutex mutex_;
    std::map<int, StateRecord> current_;
    std::int64_t nextId_;
    StateSink sink_;
};

}  // namespace im

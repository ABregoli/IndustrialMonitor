#pragma once
#include <functional>

#include "alarms/AlarmManager.h"
#include "core/Config.h"
#include "machines/MachineManager.h"
#include "oee/ShiftCalendar.h"
#include "production/ProductionManager.h"

namespace im {

// Destinazione dei dati elaborati (database, test, ...).
struct RecordSinks {
    std::function<void(const ProductionRecord&)> production;
    std::function<void(const StateRecord&)> state;
    std::function<void(const AlarmEvent&)> alarm;
};

// Pipeline dai campioni grezzi ai record e alla fotografia dello stabilimento.
// Lo stesso codice elabora dati simulati, storico generato e dati LIVE.
class DataProcessor {
public:
    DataProcessor(const AppConfig& config, int recordIntervalSec, std::int64_t firstStateId,
                  std::int64_t firstAlarmId, RecordSinks sinks);

    void process(const AcquisitionSnapshot& snapshot);
    PlantSnapshotPtr plantSnapshot(RunMode mode, const std::string& source) const;
    // Chiude record, stati e allarmi aperti all'ultimo istante elaborato.
    void finish();

    AlarmManager& alarms() { return alarms_; }
    ProductionManager& production() { return production_; }
    const ShiftCalendar& calendar() const { return calendar_; }

private:
    ShiftCalendar calendar_;
    MachineManager machines_;
    ProductionManager production_;
    AlarmManager alarms_;
    AcquisitionSnapshot last_;
    ShiftInstance shift_;
};

}  // namespace im

#pragma once
#include <memory>
#include <string>
#include <vector>

#include "core/Config.h"
#include "core/Types.h"
#include "database/Database.h"

namespace im {

struct GroupedSums {  // totali per (macchina, turno, intervallo)
    int machineId = 0;
    int shiftId = 0;
    TimeMs bucket = 0;
    OeeSums sums;
};

struct ShiftSums {  // totali per (turno, data, macchina)
    int shiftDate = 0;
    int shiftId = 0;
    int machineId = 0;
    OeeSums sums;
};

enum class AlarmSort { Start, Machine, Code, Description, Severity, State, End, Duration, Operator };

struct AlarmQuery {
    TimeMs from = 0, to = 0;
    std::vector<int> machineIds;  // vuoto = tutte
    int shiftId = 0;
    int severity = -1;            // -1 = tutte
    int state = -1;               // -1 = tutti, altrimenti AlarmState
    bool causesOnly = false;
    std::string text;
    AlarmSort sort = AlarmSort::Start;
    bool descending = true;
    int limit = 50;
    int offset = 0;
};

struct AlarmPage {
    std::vector<AlarmEvent> events;
    int totalCount = 0;
};

// Accesso ai dati. Non e' thread-safe: un'istanza (e una connessione) per thread.
class Repository {
public:
    explicit Repository(Database& db);
    ~Repository();

    // --- scrittura
    void syncConfiguration(const AppConfig& config, const std::vector<MachineConfig>& machines);
    void insertProduction(const ProductionRecord& record);  // lancia std::invalid_argument se incoerente
    void upsertState(const StateRecord& record);
    void upsertAlarm(const AlarmEvent& event);
    // Chiude gli eventi rimasti aperti da un arresto anomalo, all'ultimo istante registrato.
    void closeDangling();
    void purgeBefore(TimeMs ts);

    // --- lettura
    TimeMs lastRecordedTime();  // 0 se vuoto
    std::int64_t maxStateId();
    std::int64_t maxAlarmId();
    std::int64_t productionRecordCount();
    // Usa l'aggregato orario quando `hourly`; bucketMs allineato all'ora locale.
    std::vector<GroupedSums> groupedSums(TimeMs from, TimeMs to, TimeMs bucketMs, int shiftId, bool hourly);
    std::vector<ShiftSums> shiftSums(TimeMs from, TimeMs to, int shiftId);
    std::vector<StateRecord> states(TimeMs from, TimeMs to);
    std::vector<AlarmEvent> alarms(TimeMs from, TimeMs to, int shiftId);
    AlarmPage alarmPage(const AlarmQuery& query, TimeMs now);

private:
    struct Cached;
    Database& db_;
    std::unique_ptr<Cached> cached_;
};

// Controlli di coerenza applicati prima della scrittura; stringa vuota se valido.
std::string validate(const ProductionRecord& record);

}  // namespace im

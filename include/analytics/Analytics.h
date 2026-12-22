#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "alarms/AlarmStatistics.h"
#include "core/Config.h"
#include "core/Filter.h"
#include "database/Repository.h"
#include "oee/ShiftCalendar.h"

namespace im {

struct TrendPoint { TimeMs t = 0; OeeSums sums; };

struct StopStat { int count = 0; double seconds = 0; };

struct Insight {
    std::string title;
    std::string detail;
    int machineId = 0;       // 0 = intera selezione
    double oeeGain = 0;      // punti di OEE recuperabili (0.01 = 1 punto)
};

// Risultato completo per un filtro: alimenta tutte le viste, cosi' i grafici
// mostrano sempre dati dello stesso istante e della stessa selezione.
struct AnalyticsResult {
    FilterState filter;
    TimeMs from = 0, to = 0, bucketMs = 0;
    std::vector<int> scope;  // macchine incluse nella selezione

    OeeSums total, previousPeriod;
    OeeSums currentShift, previousShift;
    OeeSums lastHour, today, week, month;

    std::vector<TrendPoint> trend;
    // I confronti ignorano la dimensione confrontata: selezionando una macchina
    // il grafico comparativo continua a mostrare le altre.
    std::map<int, OeeSums> byMachine, byLine, byShift;

    std::vector<AlarmEvent> alarmEvents;
    AlarmStatistics alarms;
    std::map<int, AlarmStatistics> alarmsByLine;
    std::map<int, ReliabilityStat> reliabilityByMachine;
    // Andamento di MTTR/MTBF per linea, oppure per la sola macchina selezionata.
    std::map<int, std::vector<std::pair<TimeMs, ReliabilityStat>>> reliabilityTrend;
    bool reliabilityTrendByMachine = false;

    std::vector<StateRecord> states;  // tratti non RUNNING/WARNING, limitati all'intervallo
    std::map<int, std::array<double, kStatusCount>> stateSeconds;
    std::array<StopStat, kStopReasonCount> stopsByReason{};
    std::map<int, StopStat> stopsByMachine, stopsByLine;

    std::vector<Insight> insights;
    double computeMs = 0;
};

namespace analytics {

// Ampiezza degli intervalli: mai piu' di ~150 punti per grafico.
TimeMs chooseBucket(TimeMs range);

AnalyticsResult compute(Repository& repo, const AppConfig& config, const ShiftCalendar& calendar,
                        const FilterState& filter, TimeMs now);

std::vector<Insight> buildInsights(const AnalyticsResult& result, const AppConfig& config);

}  // namespace analytics
}  // namespace im

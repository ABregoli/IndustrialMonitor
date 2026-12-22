#pragma once
#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/Types.h"

namespace im {

// Solo le cause, una per catena. Se nella catena c'e' stato un fermo la causa lo eredita e
// dura fino alla fine dell'ultimo allarme che teneva ferma la macchina.
std::vector<AlarmEvent> alarmCauses(const std::vector<AlarmEvent>& events);

struct AlarmCodeStat {
    int code = 0;
    std::string description;
    std::string category;
    AlarmSeverity severity = AlarmSeverity::Medium;
    int count = 0;
    double totalDurationS = 0;
    double meanDurationS = 0;
    int machines = 0;      // macchine distinte interessate
    bool recurring = false;  // ripetuto >= kRecurringThreshold volte in 24 h sulla stessa macchina
};

struct ReliabilityStat {
    int failures = 0;            // allarmi che hanno causato un fermo
    double repairS = 0;          // durata complessiva di quei fermi
    double operatingS = 0;
    std::optional<double> mttrS() const { return failures ? std::optional(repairS / failures) : std::nullopt; }
    std::optional<double> mtbfS() const { return failures ? std::optional(operatingS / failures) : std::nullopt; }
};

struct AlarmStatistics {
    static constexpr int kRecurringThreshold = 5;

    // Tutti i conteggi riguardano le cause; le conseguenze hanno solo il loro totale.
    int consequences = 0;
    int total = 0, active = 0, acknowledged = 0, unacknowledged = 0;  // acknowledged/unacknowledged: fra gli attivi
    int resolved = 0;
    int stopsCaused = 0;
    double meanResolutionS = 0;
    ReliabilityStat reliability;
    std::vector<AlarmCodeStat> byCode;                 // frequenza decrescente
    std::vector<std::pair<int, int>> byMachine;        // (macchina, conteggio) decrescente
    std::array<int, kSeverityCount> bySeverity{};
    std::vector<std::pair<std::string, int>> byCategory;
    std::map<int, int> byShift;
    std::array<int, 24> byHour{};
    std::map<int, std::array<int, 24>> hourByMachine;  // heatmap

    // operatingS: tempo operativo del periodo per la stessa selezione di macchine.
    static AlarmStatistics compute(const std::vector<AlarmEvent>& events, double operatingS, TimeMs now);
};

}  // namespace im

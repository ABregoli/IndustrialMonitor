#include "alarms/AlarmStatistics.h"

#include <algorithm>
#include <set>

#include "core/Time.h"

namespace im {

std::vector<AlarmEvent> alarmCauses(const std::vector<AlarmEvent>& events) {
    std::vector<AlarmEvent> causes;
    std::map<std::int64_t, std::size_t> position;
    for (const auto& e : events) {
        if (!e.isCause()) continue;
        position[e.id] = causes.size();
        causes.push_back(e);
    }
    for (const auto& e : events) {
        if (e.isCause() || !e.causesStop) continue;
        const auto it = position.find(e.causeId);
        if (it == position.end()) continue;  // causa fuori dal periodo: e' contata nel suo
        auto& c = causes[it->second];
        // Un preavviso senza fermo dura quanto il fermo che ha provocato, non quanto resta acceso.
        if (!c.causesStop) c.end = e.end;
        else if (c.end) c.end = e.end ? std::optional(std::max(*c.end, *e.end)) : std::nullopt;
        c.causesStop = true;
    }
    return causes;
}

AlarmStatistics AlarmStatistics::compute(const std::vector<AlarmEvent>& events, double operatingS, TimeMs now) {
    AlarmStatistics s;
    s.reliability.operatingS = operatingS;
    std::map<int, AlarmCodeStat> codes;
    std::map<int, std::set<int>> codeMachines;
    std::map<int, int> machines;
    std::map<std::string, int> categories;
    std::map<std::pair<int, int>, std::vector<TimeMs>> occurrences;
    double resolvedS = 0;

    const auto causes = alarmCauses(events);
    s.consequences = static_cast<int>(events.size() - causes.size());
    for (const auto& e : causes) {
        const double duration = static_cast<double>(std::max<TimeMs>(0, e.end.value_or(now) - e.start)) / 1000.0;
        ++s.total;
        switch (e.state()) {
            case AlarmState::Unacknowledged: ++s.active; ++s.unacknowledged; break;
            case AlarmState::Acknowledged: ++s.active; ++s.acknowledged; break;
            case AlarmState::Resolved: ++s.resolved; resolvedS += duration; break;
        }
        if (e.causesStop) {
            ++s.stopsCaused;
            // Un guasto ancora aperto non ha un tempo di riparazione: entra solo quando e' risolto.
            if (e.end) {
                ++s.reliability.failures;
                s.reliability.repairS += duration;
            }
        }
        auto& c = codes[e.code];
        if (c.count == 0) {
            c.code = e.code;
            c.description = e.description;
            c.category = e.category;
            c.severity = e.severity;
        }
        ++c.count;
        c.totalDurationS += duration;
        codeMachines[e.code].insert(e.machineId);
        occurrences[{e.machineId, e.code}].push_back(e.start);
        ++machines[e.machineId];
        ++s.bySeverity[static_cast<std::size_t>(e.severity)];
        ++categories[e.category];
        ++s.byShift[e.shiftId];
        const auto hour = static_cast<std::size_t>(timeutil::toLocal(e.start).tm_hour);
        ++s.byHour[hour];
        ++s.hourByMachine[e.machineId][hour];
    }
    if (s.resolved) s.meanResolutionS = resolvedS / s.resolved;

    for (auto& [key, times] : occurrences) {
        std::sort(times.begin(), times.end());
        constexpr std::size_t n = kRecurringThreshold;
        for (std::size_t i = n - 1; i < times.size(); ++i) {
            if (times[i] - times[i - (n - 1)] <= timeutil::kDay) { codes[key.second].recurring = true; break; }
        }
    }
    for (auto& [code, c] : codes) {
        c.meanDurationS = c.totalDurationS / c.count;
        c.machines = static_cast<int>(codeMachines[code].size());
        s.byCode.push_back(c);
    }
    std::stable_sort(s.byCode.begin(), s.byCode.end(), [](const auto& a, const auto& b) { return a.count > b.count; });
    const auto byCount = [](const auto& a, const auto& b) { return a.second > b.second; };
    s.byMachine.assign(machines.begin(), machines.end());
    std::stable_sort(s.byMachine.begin(), s.byMachine.end(), byCount);
    s.byCategory.assign(categories.begin(), categories.end());
    std::stable_sort(s.byCategory.begin(), s.byCategory.end(), byCount);
    return s;
}

}  // namespace im

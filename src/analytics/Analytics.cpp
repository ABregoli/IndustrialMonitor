#include "analytics/Analytics.h"

#include <algorithm>
#include <chrono>

#include "core/Time.h"

namespace im::analytics {
namespace {
using timeutil::kDay;
using timeutil::kHour;
using timeutil::kMinute;

// Oltre questa durata si legge l'aggregato orario invece dei record elementari.
constexpr TimeMs kRawLimit = 3 * kDay;
}  // namespace

TimeMs chooseBucket(TimeMs range) {
    for (TimeMs b : {5 * kMinute, 10 * kMinute, 15 * kMinute, 30 * kMinute, kHour, 2 * kHour, 3 * kHour, 6 * kHour, 12 * kHour, kDay})
        if (range / b <= 130) return b;
    return ((range / 130) / kDay + 1) * kDay;
}

AnalyticsResult compute(Repository& repo, const AppConfig& config, const ShiftCalendar& calendar,
                        const FilterState& filter, TimeMs now) {
    const auto started = std::chrono::steady_clock::now();
    AnalyticsResult r;
    r.filter = filter;
    const auto interval = filter.resolve(now);
    r.from = interval.from;
    r.to = std::max(interval.to, interval.from + kMinute);
    const TimeMs range = r.to - r.from;
    r.bucketMs = chooseBucket(range);

    std::map<int, int> lineOf;
    for (const auto& m : config.machines) lineOf[m.id] = m.lineId;
    const auto inLine = [&](int id) {
        const auto it = lineOf.find(id);
        return it != lineOf.end() && (filter.lineId == 0 || it->second == filter.lineId);
    };
    const auto inScope = [&](int id) { return inLine(id) && (filter.machineId == 0 || filter.machineId == id); };
    for (const auto& m : config.machines) if (inScope(m.id)) r.scope.push_back(m.id);

    // --- produzione e OEE
    const bool hourly = range > kRawLimit;
    std::map<TimeMs, OeeSums> trend;
    for (const auto& g : repo.groupedSums(r.from, r.to, r.bucketMs, 0, hourly)) {
        const bool shiftOk = filter.shiftId == 0 || filter.shiftId == g.shiftId;
        if (inScope(g.machineId) && g.shiftId) r.byShift[g.shiftId] += g.sums;
        if (!shiftOk) continue;
        if (inLine(g.machineId)) r.byMachine[g.machineId] += g.sums;
        if (const auto it = lineOf.find(g.machineId); it != lineOf.end()) r.byLine[it->second] += g.sums;
        if (inScope(g.machineId)) {
            trend[g.bucket] += g.sums;
            r.total += g.sums;
        }
    }
    for (const auto& [t, s] : trend) r.trend.push_back({t, s});

    const auto sumRange = [&](TimeMs from, TimeMs to, int shiftId) {
        OeeSums s;
        if (to > from)
            for (const auto& g : repo.groupedSums(from, to, kDay, shiftId, to - from > kRawLimit))
                if (inScope(g.machineId)) s += g.sums;
        return s;
    };
    r.previousPeriod = sumRange(r.from - range, r.from, filter.shiftId);
    const ShiftInstance shift = calendar.resolve(now);
    r.currentShift = sumRange(shift.start, now + 1, 0);
    if (const auto prev = calendar.previous(shift); prev.shiftId) r.previousShift = sumRange(prev.start, prev.end, 0);
    r.lastHour = sumRange(now - kHour, now + 1, 0);
    r.today = sumRange(timeutil::startOfDay(now), now + 1, 0);
    r.week = sumRange(timeutil::startOfWeek(now), now + 1, 0);
    r.month = sumRange(timeutil::startOfMonth(now), now + 1, 0);

    // --- allarmi
    std::map<int, std::vector<AlarmEvent>> eventsByLine;
    std::map<int, double> operatingByLine;
    for (const auto& [line, s] : r.byLine) operatingByLine[line] = s.operatingS;
    for (auto& e : repo.alarms(r.from, r.to, filter.shiftId)) {
        const auto it = lineOf.find(e.machineId);
        if (it == lineOf.end()) continue;
        eventsByLine[it->second].push_back(e);
        if (inScope(e.machineId)) r.alarmEvents.push_back(std::move(e));
    }
    for (const auto& [line, events] : eventsByLine) {
        for (const auto& e : alarmCauses(events)) {
            if (!inLine(e.machineId) || !e.causesStop || !e.end) continue;
            auto& m = r.reliabilityByMachine[e.machineId];
            ++m.failures;
            m.repairS += static_cast<double>(*e.end - e.start) / 1000.0;
        }
    }
    for (const auto& [id, s] : r.byMachine) r.reliabilityByMachine[id].operatingS = s.operatingS;
    r.alarms = AlarmStatistics::compute(r.alarmEvents, r.total.operatingS, now);
    for (const auto& [line, events] : eventsByLine) r.alarmsByLine[line] = AlarmStatistics::compute(events, operatingByLine[line], now);

    // --- MTTR / MTBF nel tempo: intervalli piu' larghi, perche' i guasti sono rari
    r.reliabilityTrendByMachine = filter.machineId != 0;
    TimeMs relBucket = kHour;
    for (TimeMs b : {kHour, 2 * kHour, 4 * kHour, 12 * kHour, kDay, 7 * kDay}) { relBucket = b; if (range / b <= 31) break; }
    const TimeMs offset = timeutil::utcOffset(r.from);
    const auto floorTo = [&](TimeMs t) { return (t + offset) / relBucket * relBucket - offset; };
    const auto keyOf = [&](int machineId) { return r.reliabilityTrendByMachine ? machineId : lineOf[machineId]; };
    std::map<int, std::map<TimeMs, ReliabilityStat>> rel;
    for (const auto& g : repo.groupedSums(r.from, r.to, relBucket, filter.shiftId, hourly))
        if (inScope(g.machineId)) rel[keyOf(g.machineId)][floorTo(g.bucket)].operatingS += g.sums.operatingS;
    for (const auto& e : alarmCauses(r.alarmEvents)) {
        if (!e.causesStop || !e.end) continue;
        auto& p = rel[keyOf(e.machineId)][floorTo(e.start)];
        ++p.failures;
        p.repairS += static_cast<double>(*e.end - e.start) / 1000.0;
    }
    for (auto& [key, points] : rel) r.reliabilityTrend[key].assign(points.begin(), points.end());

    // --- stati e fermi
    ShiftInstance cached;
    for (auto s : repo.states(r.from, r.to)) {
        if (!lineOf.count(s.machineId)) continue;
        if (filter.shiftId) {
            if (!cached.contains(s.start)) cached = calendar.resolve(s.start);
            if (cached.shiftId != filter.shiftId) continue;
        }
        const bool startsInside = s.start >= r.from;
        s.start = std::max(s.start, r.from);
        s.end = std::min(s.end.value_or(std::min(now, r.to)), r.to);
        if (*s.end < s.start) continue;
        const double seconds = static_cast<double>(*s.end - s.start) / 1000.0;
        const bool stop = s.status == MachineStatus::Stopped || s.status == MachineStatus::Alarm;
        const auto add = [&](StopStat& x) { if (startsInside) ++x.count; x.seconds += seconds; };
        if (stop) add(r.stopsByLine[lineOf[s.machineId]]);
        if (stop && inLine(s.machineId)) add(r.stopsByMachine[s.machineId]);
        if (!inScope(s.machineId)) continue;
        r.stateSeconds[s.machineId][static_cast<std::size_t>(s.status)] += seconds;
        if (stop) add(r.stopsByReason[static_cast<std::size_t>(s.reason)]);
        if (s.status != MachineStatus::Running && s.status != MachineStatus::Warning) r.states.push_back(s);
    }

    r.insights = buildInsights(r, config);
    r.computeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return r;
}

}  // namespace im::analytics

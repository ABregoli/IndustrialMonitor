#include "production/ProductionManager.h"

#include <algorithm>
#include <cmath>

#include "logging/Log.h"

namespace im {

ProductionManager::ProductionManager(std::vector<MachineConfig> machines, const ShiftCalendar& calendar,
                                     int intervalSec, int maxGapSec, RecordSink sink)
    : calendar_(calendar), intervalMs_(intervalSec * 1000LL), maxGapMs_(maxGapSec * 1000LL), sink_(std::move(sink)) {
    for (auto& m : machines) tracks_[m.id].config = std::move(m);
}

void ProductionManager::restoreShift(int machineId, const ShiftInstance& shift, const OeeSums& sums) {
    const auto it = tracks_.find(machineId);
    if (it == tracks_.end()) return;
    it->second.shift = shift;
    it->second.shiftSums = sums;
}

const OeeSums& ProductionManager::shiftSums(int machineId) const {
    static const OeeSums empty;
    const auto it = tracks_.find(machineId);
    return it == tracks_.end() ? empty : it->second.shiftSums;
}

void ProductionManager::enterSegment(Track& t, TimeMs ts) {
    if (!t.shift.contains(ts)) {
        flush(t);
        const ShiftInstance next = calendar_.resolve(ts);
        if (next.start != t.shift.start || next.shiftId != t.shift.shiftId) t.shiftSums = {};
        t.shift = next;
    }
    if (t.hasOpen && ts >= bucketEnd(t.open.start)) flush(t);
    if (!t.hasOpen) {
        t.open = {};
        t.open.machineId = t.config.id;
        t.open.shiftId = t.shift.shiftId;
        t.open.shiftDate = t.shift.date;
        t.open.start = t.open.end = ts;
        t.hasOpen = true;
    }
}

void ProductionManager::addTime(Track& t, MachineStatus status, TimeMs from, TimeMs to) {
    const auto& p = t.config.oee;
    // Il tratto viene spezzato ai confini di turno e di intervallo di registrazione.
    while (from < to) {
        enterSegment(t, from);
        const TimeMs end = std::min({to, t.shift.end, bucketEnd(t.open.start)});
        const double sec = static_cast<double>(calendar_.plannedMs(t.shift, from, end)) / 1000.0;
        OeeSums d;
        bool planned = true;
        switch (status) {
            case MachineStatus::Running: d.operatingS = sec; break;
            case MachineStatus::Warning: (p.warningIsOperating ? d.operatingS : d.stoppedS) = sec; break;
            case MachineStatus::Stopped: d.stoppedS = sec; break;
            case MachineStatus::Alarm: d.alarmS = sec; break;
            case MachineStatus::Maintenance: d.maintenanceS = sec; planned = !p.maintenanceIsPlanned; break;
            case MachineStatus::Offline: d.offlineS = sec; planned = p.offlineIsDowntime; break;
        }
        if (planned) d.plannedS = sec;
        if (const auto len = t.shift.end - t.shift.start; t.shift.shiftId && len > 0) {
            const double full = static_cast<double>(calendar_.plannedMs(t.shift, t.shift.start, t.shift.end)) / 1000.0;
            if (full > 0) d.plannedCount = t.config.shiftTarget * sec / full;
        }
        t.open.sums += d;
        t.shiftSums += d;
        t.open.end = end;
        from = end;
    }
}

void ProductionManager::addCounts(Track& t, const MachineSample& s, TimeMs ts) {
    if (s.goodCount + s.scrapCount != s.totalCount) {
        log::warn("production", "contatori incoerenti macchina={} totale={} buoni={} scarti={}", t.config.code,
                  s.totalCount, s.goodCount, s.scrapCount);
        return;
    }
    if (t.hasCounters) {
        // Un contatore che torna indietro indica un azzeramento del PLC.
        const bool reset = s.goodCount < t.good || s.scrapCount < t.scrap;
        const std::uint64_t good = reset ? s.goodCount : s.goodCount - t.good;
        const std::uint64_t scrap = reset ? s.scrapCount : s.scrapCount - t.scrap;
        const double pieces = static_cast<double>(good) + static_cast<double>(scrap);
        const double elapsed = static_cast<double>(ts - t.countersTs) / 1000.0;
        const double plausible = 10.0 + 5.0 * elapsed / t.config.oee.idealCycleSec;
        if (pieces > plausible) {
            log::warn("production", "incremento non plausibile scartato macchina={} pezzi={} secondi={}", t.config.code, pieces, elapsed);
        } else if (pieces > 0 && t.hasOpen) {
            OeeSums d;
            d.good = static_cast<double>(good);
            d.scrap = static_cast<double>(scrap);
            d.total = pieces;
            // Fuori dal tempo pianificato i pezzi si contano ma non alimentano Performance.
            if (t.shift.shiftId) d.idealS = pieces * t.config.oee.idealCycleSec;
            t.open.sums += d;
            t.shiftSums += d;
        }
    }
    t.hasCounters = true;
    t.good = s.goodCount;
    t.scrap = s.scrapCount;
    t.countersTs = ts;
}

void ProductionManager::process(const MachineSample& s, TimeMs ts) {
    const auto it = tracks_.find(s.machineId);
    if (it == tracks_.end()) return;
    Track& t = it->second;
    if (t.hasTime && ts <= t.lastTs) return;  // campione duplicato o orologio arretrato
    if (t.hasTime) {
        // Lo stato campionato vale fino al campione successivo; oltre il limite
        // il tratto e' un'assenza di dati, non il prolungamento dell'ultimo stato.
        const bool gap = ts - t.lastTs > maxGapMs_;
        addTime(t, gap ? MachineStatus::Offline : t.lastStatus, t.lastTs, ts);
    }
    if (s.online) addCounts(t, s, ts);
    t.hasTime = true;
    t.lastTs = ts;
    t.lastStatus = s.online ? s.status : MachineStatus::Offline;
}

void ProductionManager::flush(Track& t) {
    if (t.hasOpen && t.open.end > t.open.start) sink_(t.open);
    t.hasOpen = false;
}

void ProductionManager::flushAll() {
    for (auto& [id, t] : tracks_) flush(t);
}

}  // namespace im

#include "core/DataProcessor.h"

#include <algorithm>

#include "oee/OeeCalculator.h"

namespace im {

DataProcessor::DataProcessor(const AppConfig& c, int recordIntervalSec, std::int64_t firstStateId,
                             std::int64_t firstAlarmId, RecordSinks sinks)
    : calendar_(c.shifts),
      machines_(c.machines, firstStateId, std::move(sinks.state)),
      production_(c.machines, calendar_, recordIntervalSec, c.maxSampleGapSec, std::move(sinks.production)),
      alarms_(c.alarms, firstAlarmId, std::move(sinks.alarm)) {}

void DataProcessor::process(const AcquisitionSnapshot& snapshot) {
    const TimeMs ts = snapshot.ts;
    if (ts <= last_.ts) return;
    if (!shift_.contains(ts)) shift_ = calendar_.resolve(ts);
    AcquisitionSnapshot current;
    current.ts = ts;
    current.connected = snapshot.connected;
    for (const auto& m : machines_.machines()) {
        const auto it = std::find_if(snapshot.samples.begin(), snapshot.samples.end(), [&](const auto& s) { return s.machineId == m.id; });
        MachineSample s;
        if (it != snapshot.samples.end()) s = *it;
        s.machineId = m.id;
        if (!snapshot.connected || !s.online) {
            s.online = false;
            s.status = MachineStatus::Offline;
            s.reason = StopReason::CommunicationLoss;
            s.speedPpm = 0;
        }
        production_.process(s, ts);
        machines_.update(m.id, s.status, s.reason, ts);
        // Senza comunicazione lo stato degli allarmi e' ignoto: restano aperti.
        if (s.online) alarms_.update(m.id, s.alarms, s.status == MachineStatus::Running || s.status == MachineStatus::Warning, shift_.shiftId, ts);
        current.samples.push_back(std::move(s));
    }
    last_ = std::move(current);
}

PlantSnapshotPtr DataProcessor::plantSnapshot(RunMode mode, const std::string& source) const {
    auto p = std::make_shared<PlantSnapshot>();
    p->ts = last_.ts;
    p->mode = mode;
    p->connected = last_.connected;
    p->source = source;
    p->shift = shift_;
    p->activeAlarms = alarms_.active();
    for (const auto& s : last_.samples) {
        const auto* cfg = machines_.find(s.machineId);
        MachineLive m;
        m.machineId = s.machineId;
        m.status = s.status;
        m.reason = s.reason;
        m.statusSince = machines_.current(s.machineId).start;
        m.shift = production_.shiftSums(s.machineId);
        m.oee = oee::compute(m.shift, cfg->oee.capPerformance);
        m.speedPpm = s.speedPpm;
        m.averageCycleSec = m.shift.total > 0 ? m.shift.operatingS / m.shift.total : 0.0;
        for (const auto& a : p->activeAlarms) {
            if (a.machineId != s.machineId) continue;
            ++m.activeAlarms;
            if (!a.ack) ++m.unacknowledgedAlarms;
            if (!m.worstSeverity || a.severity < *m.worstSeverity) m.worstSeverity = a.severity;
        }
        ++p->statusCounts[static_cast<std::size_t>(s.status)];
        p->plantShift += m.shift;
        p->machines.push_back(std::move(m));
    }
    return p;
}

void DataProcessor::finish() {
    production_.flushAll();
    if (last_.ts == 0) return;
    machines_.closeAll(last_.ts);
    alarms_.closeAll(last_.ts);
}

}  // namespace im

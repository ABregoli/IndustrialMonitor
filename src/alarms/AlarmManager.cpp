#include "alarms/AlarmManager.h"

#include <algorithm>

namespace im {

AlarmManager::AlarmManager(std::vector<AlarmDefinition> catalog, std::int64_t firstId, EventSink sink)
    : nextId_(firstId), sink_(std::move(sink)) {
    for (auto& a : catalog) catalog_[a.code] = std::move(a);
}

AlarmEvent AlarmManager::makeEvent(int machineId, int code, int shiftId, TimeMs ts) {
    AlarmEvent e;
    e.id = nextId_++;
    e.machineId = machineId;
    e.code = code;
    e.shiftId = shiftId;
    e.start = ts;
    if (const auto it = catalog_.find(code); it != catalog_.end()) {
        e.description = it->second.description;
        e.category = it->second.category;
        e.severity = it->second.severity;
        e.causesStop = it->second.causesStop;
    } else {
        e.description = "Codice non presente nel catalogo";
        e.category = "Sconosciuto";
    }
    return e;
}

void AlarmManager::update(int machineId, const std::vector<ActiveAlarmSignal>& active, int shiftId, TimeMs ts) {
    std::vector<AlarmEvent> changed;
    {
        std::lock_guard lock(mutex_);
        for (const auto& s : active) {
            auto [it, inserted] = open_.try_emplace({machineId, s.code});
            if (inserted) it->second = makeEvent(machineId, s.code, shiftId, ts);
            const bool ackNow = s.ackOperatorId > 0 && !it->second.ack;
            if (ackNow) {
                it->second.ack = ts;
                it->second.operatorId = s.ackOperatorId;
            }
            if (inserted || ackNow) changed.push_back(it->second);
        }
        for (auto it = open_.lower_bound({machineId, 0}); it != open_.end() && it->first.first == machineId;) {
            const int code = it->first.second;
            const bool still = std::any_of(active.begin(), active.end(), [code](const auto& s) { return s.code == code; });
            if (still) { ++it; continue; }
            it->second.end = std::max(ts, it->second.start);
            changed.push_back(it->second);
            it = open_.erase(it);
        }
    }
    for (const auto& e : changed) sink_(e);
}

bool AlarmManager::acknowledge(std::int64_t id, int operatorId, TimeMs ts) {
    AlarmEvent changed;
    {
        std::lock_guard lock(mutex_);
        const auto it = std::find_if(open_.begin(), open_.end(), [id](const auto& p) { return p.second.id == id; });
        if (it == open_.end() || it->second.ack) return false;
        it->second.ack = std::max(ts, it->second.start);
        it->second.operatorId = operatorId;
        changed = it->second;
    }
    sink_(changed);
    return true;
}

std::vector<AlarmEvent> AlarmManager::active() const {
    std::vector<AlarmEvent> out;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [k, e] : open_) out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.severity != b.severity ? a.severity < b.severity : a.start > b.start;
    });
    return out;
}

std::vector<AlarmEvent> AlarmManager::active(int machineId) const {
    std::vector<AlarmEvent> out;
    std::lock_guard lock(mutex_);
    for (auto it = open_.lower_bound({machineId, 0}); it != open_.end() && it->first.first == machineId; ++it) out.push_back(it->second);
    return out;
}

std::int64_t AlarmManager::nextId() const {
    std::lock_guard lock(mutex_);
    return nextId_;
}

void AlarmManager::closeAll(TimeMs ts) {
    std::vector<AlarmEvent> out;
    {
        std::lock_guard lock(mutex_);
        for (auto& [k, e] : open_) {
            e.end = std::max(ts, e.start);
            out.push_back(e);
        }
        open_.clear();
    }
    for (const auto& e : out) sink_(e);
}

}  // namespace im

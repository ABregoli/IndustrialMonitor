#include "machines/MachineManager.h"

#include <algorithm>
#include <stdexcept>

namespace im {

MachineManager::MachineManager(std::vector<MachineConfig> machines, std::int64_t firstStateId, StateSink sink)
    : machines_(std::move(machines)), nextId_(firstStateId), sink_(std::move(sink)) {}

const MachineConfig* MachineManager::find(int id) const {
    const auto it = std::find_if(machines_.begin(), machines_.end(), [id](const auto& m) { return m.id == id; });
    return it == machines_.end() ? nullptr : &*it;
}

void MachineManager::update(int machineId, MachineStatus status, StopReason reason, TimeMs ts) {
    std::vector<StateRecord> out;
    {
        std::lock_guard lock(mutex_);
        auto& cur = current_[machineId];
        const bool open = cur.id != 0 && !cur.end;
        if (open && cur.status == status && cur.reason == reason) return;
        if (open) {
            cur.end = std::max(ts, cur.start);
            out.push_back(cur);
        }
        cur = {nextId_++, machineId, status, reason, ts, std::nullopt};
        out.push_back(cur);
    }
    for (const auto& r : out) sink_(r);
}

StateRecord MachineManager::current(int machineId) const {
    std::lock_guard lock(mutex_);
    const auto it = current_.find(machineId);
    return it == current_.end() ? StateRecord{} : it->second;
}

std::int64_t MachineManager::nextId() const {
    std::lock_guard lock(mutex_);
    return nextId_;
}

void MachineManager::closeAll(TimeMs ts) {
    std::vector<StateRecord> out;
    {
        std::lock_guard lock(mutex_);
        for (auto& [id, r] : current_) {
            if (r.id == 0 || r.end) continue;
            r.end = std::max(ts, r.start);
            out.push_back(r);
        }
    }
    for (const auto& r : out) sink_(r);
}

}  // namespace im

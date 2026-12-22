#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <vector>

#include "core/Types.h"

namespace im {

// Ciclo di vita degli allarmi: attivazione, riconoscimento, risoluzione.
class AlarmManager {
public:
    using EventSink = std::function<void(const AlarmEvent&)>;

    AlarmManager(std::vector<AlarmDefinition> catalog, std::int64_t firstId, EventSink sink);

    // Confronta gli allarmi attivi alla sorgente con quelli aperti.
    void update(int machineId, const std::vector<ActiveAlarmSignal>& active, int shiftId, TimeMs ts);
    // Riconoscimento da interfaccia; falso se l'allarme non e' piu' aperto o e' gia' riconosciuto.
    bool acknowledge(std::int64_t id, int operatorId, TimeMs ts);

    std::vector<AlarmEvent> active() const;
    std::vector<AlarmEvent> active(int machineId) const;
    std::int64_t nextId() const;
    void closeAll(TimeMs ts);

private:
    AlarmEvent makeEvent(int machineId, int code, int shiftId, TimeMs ts);

    std::map<int, AlarmDefinition> catalog_;
    mutable std::mutex mutex_;
    std::map<std::pair<int, int>, AlarmEvent> open_;  // (macchina, codice)
    std::int64_t nextId_;
    EventSink sink_;
};

}  // namespace im

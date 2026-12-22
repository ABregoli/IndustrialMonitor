#pragma once
#include <functional>
#include <map>
#include <mutex>
#include <vector>

#include "core/Types.h"

namespace im {

// Ciclo di vita degli allarmi: attivazione, riconoscimento, risoluzione.
//
// Gli allarmi di una macchina formano catene: il primo e' la causa, i successivi le
// conseguenze. Un allarme entra nella catena aperta se la macchina e' ferma dall'inizio
// della catena con allarmi ancora attivi, oppure entro kChainGapMs dall'ultimo evento
// della catena. La catena termina quando la macchina riparte senza i suoi allarmi.
class AlarmManager {
public:
    using EventSink = std::function<void(const AlarmEvent&)>;

    static constexpr TimeMs kChainGapMs = 60'000;

    AlarmManager(std::vector<AlarmDefinition> catalog, std::int64_t firstId, EventSink sink);

    // Confronta gli allarmi attivi alla sorgente, nell'ordine in cui li fornisce, con quelli
    // aperti. `working`: la macchina sta producendo.
    void update(int machineId, const std::vector<ActiveAlarmSignal>& active, bool working, int shiftId, TimeMs ts);
    // Riconoscimento da interfaccia; falso se l'allarme non e' piu' aperto o e' gia' riconosciuto.
    bool acknowledge(std::int64_t id, int operatorId, TimeMs ts);

    std::vector<AlarmEvent> active() const;
    std::vector<AlarmEvent> active(int machineId) const;
    std::int64_t nextId() const;
    void closeAll(TimeMs ts);

private:
    struct Chain {
        std::int64_t causeId = 0;
        int shiftId = 0;     // turno della causa, valido per tutta la catena
        int length = 0;
        bool holding = false;  // macchina ferma con allarmi della catena attivi
        TimeMs last = 0;     // ultimo istante in cui era in corso
    };
    AlarmEvent makeEvent(int machineId, int code, int shiftId, TimeMs ts);

    std::map<int, AlarmDefinition> catalog_;
    mutable std::mutex mutex_;
    std::map<std::pair<int, int>, AlarmEvent> open_;  // (macchina, codice)
    std::map<int, Chain> chains_;  // per macchina, solo quella che puo' ancora crescere
    std::int64_t nextId_;
    EventSink sink_;
};

}  // namespace im

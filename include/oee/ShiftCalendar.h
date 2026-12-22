#pragma once
#include <vector>

#include "core/Types.h"

namespace im {

// Risolve un istante nel turno corrispondente. La notte (22-06) appartiene al
// giorno in cui inizia. Fuori dai turni restituisce shiftId = 0 con i limiti
// dell'intervallo non pianificato.
class ShiftCalendar {
public:
    explicit ShiftCalendar(std::vector<ShiftConfig> shifts = {}) : shifts_(std::move(shifts)) {}

    ShiftInstance resolve(TimeMs ts) const;
    // Turno pianificato immediatamente precedente (shiftId = 0 se non esiste nei 15 giorni prima).
    ShiftInstance previous(const ShiftInstance& current) const;
    // Millisecondi pianificati (turno meno pause) in [from, to), che deve stare dentro `shift`.
    TimeMs plannedMs(const ShiftInstance& shift, TimeMs from, TimeMs to) const;
    const std::vector<ShiftConfig>& shifts() const { return shifts_; }

private:
    std::vector<ShiftInstance> instancesOn(TimeMs anyTime, int dayOffset) const;
    std::vector<ShiftConfig> shifts_;
};

}  // namespace im

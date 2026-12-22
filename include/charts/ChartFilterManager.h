#pragma once
#include <functional>
#include <vector>

#include "core/Filter.h"

namespace im::charts {

// Unica fonte di verita' della selezione corrente (cross-filtering): i grafici
// e la barra filtri la modificano, chi mostra dati si iscrive ai cambiamenti.
class FilterManager {
public:
    using Listener = std::function<void(const FilterState&)>;

    // Permette di mantenere coerenti linea e macchina senza conoscere il dominio.
    explicit FilterManager(std::function<int(int machineId)> lineOfMachine) : lineOf_(std::move(lineOfMachine)) {}

    const FilterState& state() const { return state_; }
    void subscribe(Listener l) { listeners_.push_back(std::move(l)); }

    void selectLine(int id);
    void selectMachine(int id);
    void toggleMachine(int id) { selectMachine(state_.machineId == id ? 0 : id); }
    void toggleLine(int id) { selectLine(state_.lineId == id && !state_.machineId ? 0 : id); }
    void selectShift(int id);
    void setQuickRange(QuickRange range);
    // Falso (nessun cambiamento) se l'intervallo e' vuoto o invertito.
    bool setInterval(TimeMs from, TimeMs to);
    void reset(QuickRange range);

private:
    void apply(const FilterState& next);
    FilterState state_;
    std::function<int(int)> lineOf_;
    std::vector<Listener> listeners_;
};

}  // namespace im::charts

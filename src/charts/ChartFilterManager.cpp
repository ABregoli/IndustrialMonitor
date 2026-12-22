#include "charts/ChartFilterManager.h"

namespace im::charts {

void FilterManager::apply(const FilterState& next) {
    if (next == state_) return;
    state_ = next;
    for (const auto& l : listeners_) l(state_);
}

void FilterManager::selectLine(int id) {
    FilterState n = state_;
    n.lineId = id;
    if (id && n.machineId && lineOf_(n.machineId) != id) n.machineId = 0;
    apply(n);
}

void FilterManager::selectMachine(int id) {
    FilterState n = state_;
    n.machineId = id;
    if (id && n.lineId && lineOf_(id) != n.lineId) n.lineId = lineOf_(id);
    apply(n);
}

void FilterManager::selectShift(int id) {
    FilterState n = state_;
    n.shiftId = id;
    apply(n);
}

void FilterManager::setQuickRange(QuickRange r) {
    FilterState n = state_;
    n.range = r;
    n.customFrom = n.customTo = 0;
    apply(n);
}

bool FilterManager::setInterval(TimeMs from, TimeMs to) {
    if (from <= 0 || to <= from) return false;
    FilterState n = state_;
    n.range = QuickRange::Custom;
    n.customFrom = from;
    n.customTo = to;
    apply(n);
    return true;
}

void FilterManager::reset(QuickRange r) {
    FilterState n;
    n.range = r;
    apply(n);
}

}  // namespace im::charts

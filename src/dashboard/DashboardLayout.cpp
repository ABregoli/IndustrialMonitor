#include "dashboard/DashboardLayout.h"

#include <algorithm>
#include <charconv>
#include <iterator>

namespace im::dashboard {
namespace {
constexpr std::string_view kPrefix = "1;";  // versione del formato: "1;kpi:6,trend:3"
bool validUnits(int units) { return std::find(std::begin(DashboardLayout::kUnits), std::end(DashboardLayout::kUnits), units) != std::end(DashboardLayout::kUnits); }
}  // namespace

const std::vector<WidgetInfo>& widgetCatalog() {
    static const std::vector<WidgetInfo> catalog{
        {"kpi", "Indicatori OEE", 6, true},
        {"tiles", "Stato macchine e produzione del turno", 6, true},
        {"machines", "Schede delle macchine", 6, true},
        {"periods", "OEE per periodo (ora, turno, giorno, mese)", 6, true},
        {"trend", "Andamento OEE", 3, false},
        {"production", "Produzione (pezzi per intervallo)", 3, false},
        {"comparison", "Confronto macchine", 2, false},
        {"losses", "Distribuzione perdite", 2, false},
        {"insights", "Priorità di intervento", 2, false},
        {"lines", "Confronto OEE tra linee", 2, false},
        {"shifts", "Confronto OEE tra turni", 2, false},
        {"line_production", "Produzione per linea", 2, false},
        {"speed", "Velocità (pezzi/min)", 3, false},
        {"cycle", "Ciclo medio (secondi)", 3, false},
        {"states", "Distribuzione stati", 2, false},
        {"machine_stops", "Tempo di fermo per macchina", 2, false},
        {"line_stops", "Tempo di fermo per linea", 2, false},
        {"stop_timeline", "Timeline fermi", 3, false},
        {"active_alarms", "Allarmi attivi", 3, false},
        {"top_alarms", "Allarmi più frequenti", 2, false},
        {"top_machines", "Macchine con più allarmi", 2, false},
        {"severity", "Allarmi per gravità", 2, false},
        {"categories", "Allarmi per categoria", 2, false},
        {"alarm_shifts", "Allarmi per turno", 2, false},
        {"alarm_hours", "Allarmi per fascia oraria", 3, false},
        {"heatmap", "Allarmi per macchina e ora", 3, false},
        {"alarm_timeline", "Timeline allarmi", 3, false},
        {"mttr", "MTTR nel tempo", 3, false},
        {"mtbf", "MTBF nel tempo", 3, false},
    };
    return catalog;
}

const WidgetInfo* findWidget(std::string_view id) {
    for (const auto& w : widgetCatalog()) if (w.id == id) return &w;
    return nullptr;
}

DashboardLayout DashboardLayout::standard() {
    DashboardLayout l;
    for (const char* id : {"kpi", "tiles", "machines", "trend", "production", "comparison", "losses", "insights"}) {
        const auto* w = findWidget(id);
        l.items_.push_back({w, w->units});
    }
    return l;
}

DashboardLayout DashboardLayout::parse(std::string_view text) {
    if (!text.starts_with(kPrefix)) return standard();
    text.remove_prefix(kPrefix.size());
    DashboardLayout l;
    while (!text.empty()) {
        const auto comma = text.find(',');
        const auto part = text.substr(0, comma);
        text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
        const auto colon = part.find(':');
        const auto* w = findWidget(part.substr(0, colon));
        if (!w || l.contains(w->id)) continue;
        int units = 0;
        if (colon != std::string_view::npos) std::from_chars(part.data() + colon + 1, part.data() + part.size(), units);
        l.items_.push_back({w, !w->fixed && validUnits(units) ? units : w->units});
    }
    return l;
}

std::string DashboardLayout::text() const {
    if (*this == standard()) return {};
    std::string s(kPrefix);
    for (const auto& i : items_) {
        if (s.size() > kPrefix.size()) s += ',';
        s += std::string(i.widget->id) + ":" + std::to_string(i.units);
    }
    return s;
}

int DashboardLayout::position(std::string_view id) const {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.widget->id == id; });
    return it == items_.end() ? -1 : static_cast<int>(it - items_.begin());
}

bool DashboardLayout::contains(std::string_view id) const { return position(id) >= 0; }

void DashboardLayout::addFirst(std::string_view id) {
    if (const auto* w = findWidget(id); w && !contains(id)) items_.insert(items_.begin(), {w, w->units});
}

void DashboardLayout::remove(std::string_view id) {
    if (const int p = position(id); p >= 0) items_.erase(items_.begin() + p);
}

void DashboardLayout::setUnits(std::string_view id, int units) {
    const int p = position(id);
    if (p < 0 || !validUnits(units)) return;
    if (auto& i = items_[static_cast<std::size_t>(p)]; !i.widget->fixed) i.units = units;
}

void DashboardLayout::move(std::string_view id, int target) {
    const int from = position(id);
    if (from < 0) return;
    const int to = std::clamp(target, 0, static_cast<int>(items_.size()) - 1);
    const auto at = [&](int i) { return items_.begin() + i; };
    if (to > from) std::rotate(at(from), at(from + 1), at(to + 1));
    else std::rotate(at(to), at(from), at(from + 1));
}

std::vector<std::vector<DashboardLayout::Item>> DashboardLayout::rows(bool narrow) const {
    std::vector<std::vector<Item>> out;
    int used = kFull;
    for (auto i : items_) {
        if (narrow && i.units == 2) i.units = 3;
        if (used + i.units > kFull) { out.emplace_back(); used = 0; }
        out.back().push_back(i);
        used += i.units;
    }
    return out;
}

}  // namespace im::dashboard

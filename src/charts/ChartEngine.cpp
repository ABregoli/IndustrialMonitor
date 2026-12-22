#include "charts/ChartEngine.h"

namespace im::charts {

ChartEngine::ChartEngine(FilterManager& filters) : filters_(filters) {
    filters_.subscribe([this](const FilterState& s) { syncSelection(s); });
}

void ChartEngine::attach(BaseChart& chart, Items items, bool timeAxis) {
    charts_.push_back({&chart, items, timeAxis});
    chart.onExport = [this](BaseChart& c, ExportKind k) { if (export_) export_(c, k); };
    if (items == Items::Machines) chart.onItemClicked = [this](int id) { filters_.toggleMachine(id); };
    if (items == Items::Lines) chart.onItemClicked = [this](int id) { filters_.toggleLine(id); };
    if (timeAxis) {
        chart.onIntervalSelected = [this](double from, double to) { filters_.setInterval(static_cast<TimeMs>(from), static_cast<TimeMs>(to)); };
        chart.onHoverPrimary = [this](BaseChart& c, std::optional<double> t) { shareCursor(c, t); };
    }
}

void ChartEngine::syncSelection(const FilterState& s) {
    for (auto& e : charts_) {
        if (e.items == Items::Machines) e.chart->setSelectedId(s.machineId);
        if (e.items == Items::Lines) e.chart->setSelectedId(s.lineId);
        if (e.timeAxis) e.chart->interaction().reset();  // lo zoom locale non ha senso su un nuovo periodo
    }
}

void ChartEngine::shareCursor(BaseChart& source, std::optional<double> t) {
    for (auto& e : charts_)
        if (e.timeAxis && e.chart != &source && e.chart->visible_r()) e.chart->setLinkedCursor(t);
}

void ChartEngine::setTheme(const ChartTheme& theme) {
    BaseChart::setTheme(theme);
    for (auto& e : charts_) e.chart->redraw();
}

}  // namespace im::charts

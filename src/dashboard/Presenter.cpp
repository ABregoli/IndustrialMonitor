#include "dashboard/Presenter.h"

#include <algorithm>

#include "oee/OeeCalculator.h"
#include "ui/Theme.h"

namespace im::dashboard {
using namespace charts;
using ui::Theme;

namespace {
Span span(const AnalyticsResult& r) { return {static_cast<double>(r.from), static_cast<double>(r.to)}; }
double orNone(const std::optional<double>& v) { return v.value_or(kNoValue); }

Series series(const char* id, std::string name, Color color, SeriesStyle style = SeriesStyle::Line) {
    Series s;
    s.id = id;
    s.name = std::move(name);
    s.color = color;
    s.style = style;
    return s;
}

// Aggiunge un punto per intervallo, interrompendo la linea dove mancano dati.
// `counts`: i valori sono quantita' per intervallo, quindi gli intervalli incompleti
// agli estremi si omettono (sembrerebbero cali di produzione).
template <typename Fn>
void fill(Series& s, const AnalyticsResult& r, Fn&& value, bool counts = false) {
    double previous = 0;
    for (const auto& p : r.trend) {
        if (counts && r.trend.size() > 4 && (p.t < r.from || p.t + r.bucketMs > r.to)) continue;
        const double x = std::max(static_cast<double>(p.t), static_cast<double>(r.from));
        if (!s.points.empty() && x - previous > 1.6 * static_cast<double>(r.bucketMs)) s.points.push_back({previous + 1, kNoValue});
        s.points.push_back({x, value(p.sums)});
        previous = x;
    }
}

std::vector<int> scopeMachines(const AnalyticsResult& r) { return r.scope; }

std::vector<Series> oeeSeries() {
    const auto& t = Theme::get();
    return {series("oee", "OEE", t.seriesOee), series("a", "Availability", t.seriesAvailability), series("p", "Performance", t.seriesPerformance), series("q", "Quality", t.seriesQuality)};
}

std::string shiftName(const AppConfig& c, int id) { const auto* s = c.shift(id); return s ? s->name : "Fuori turno"; }
std::string lineName(const AppConfig& c, int id) { const auto* l = c.line(id); return l ? l->name : std::to_string(id); }
}  // namespace

double averageTarget(const AppConfig& c, const std::vector<int>& scope, double OeeParameters::*field) {
    double sum = 0;
    int n = 0;
    for (const auto& m : c.machines)
        if (scope.empty() || std::find(scope.begin(), scope.end(), m.id) != scope.end()) { sum += m.oee.*field; ++n; }
    return n ? sum / n : 0;
}

void showOeeTrend(LineChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    auto s = oeeSeries();
    fill(s[0], r, [](const OeeSums& x) { return orNone(oee::compute(x).oee); });
    fill(s[1], r, [](const OeeSums& x) { return orNone(oee::compute(x).availability); });
    fill(s[2], r, [](const OeeSums& x) { return orNone(oee::compute(x).performance); });
    fill(s[3], r, [](const OeeSums& x) { return orNone(oee::compute(x).quality); });
    auto target = series("target", "Target OEE", Theme::get().seriesTarget, SeriesStyle::Dashed);
    const double t = averageTarget(c, r.scope, &OeeParameters::targetOee);
    fill(target, r, [t](const OeeSums&) { return t; });
    s.push_back(std::move(target));
    chart.setValueRange(0, 1);
    chart.setValueFormat([](double v) { return ui::percent(v, 0); });
    chart.setData(std::move(s), span(r), static_cast<double>(r.bucketMs));
}

void showProductionTrend(LineChart& chart, const AnalyticsResult& r) {
    const auto& t = Theme::get();
    auto total = series("total", "Prodotti", t.seriesOee, SeriesStyle::Area), good = series("good", "Buoni", t.seriesPerformance),
         scrap = series("scrap", "Scarti", t.critical), planned = series("planned", "Pianificati", t.seriesTarget, SeriesStyle::Dashed);
    fill(total, r, [](const OeeSums& x) { return x.total; }, true);
    fill(good, r, [](const OeeSums& x) { return x.good; }, true);
    fill(scrap, r, [](const OeeSums& x) { return x.scrap; }, true);
    fill(planned, r, [](const OeeSums& x) { return x.plannedCount; }, true);
    chart.setData({std::move(total), std::move(good), std::move(scrap), std::move(planned)}, span(r), static_cast<double>(r.bucketMs));
}

void showSpeedTrend(LineChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    auto speed = series("speed", "Velocità media", Theme::get().seriesOee), ideal = series("ideal", "Velocità ideale", Theme::get().seriesTarget, SeriesStyle::Dashed);
    fill(speed, r, [](const OeeSums& x) { return x.operatingS > 0 ? x.total / x.operatingS * 60 : kNoValue; });
    if (const auto* m = c.machine(r.filter.machineId)) fill(ideal, r, [m](const OeeSums&) { return 60 / m->oee.idealCycleSec; });
    chart.setValueFormat([](double v) { return ui::number(v, 1); });
    chart.setData({std::move(speed), std::move(ideal)}, span(r), static_cast<double>(r.bucketMs));
}

void showCycleTrend(LineChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    auto cycle = series("cycle", "Ciclo medio", Theme::get().seriesPerformance), ideal = series("ideal", "Ciclo ideale", Theme::get().seriesTarget, SeriesStyle::Dashed);
    fill(cycle, r, [](const OeeSums& x) { return x.total > 0 && x.operatingS > 0 ? x.operatingS / x.total : kNoValue; });
    if (const auto* m = c.machine(r.filter.machineId)) fill(ideal, r, [m](const OeeSums&) { return m->oee.idealCycleSec; });
    chart.setValueFormat([](double v) { return ui::number(v, 1); });
    chart.setData({std::move(cycle), std::move(ideal)}, span(r), static_cast<double>(r.bucketMs));
}

void showReliabilityTrend(LineChart& chart, const AnalyticsResult& r, const AppConfig& c, bool mttr) {
    const auto& t = Theme::get();
    const std::array<Color, 4> colors{t.seriesOee, t.seriesAvailability, t.seriesPerformance, t.seriesQuality};
    std::vector<Series> out;
    double step = 1;
    for (const auto& [key, points] : r.reliabilityTrend) {
        if (out.size() == colors.size()) break;  // oltre quattro linee il confronto passa dal filtro
        // Il colore segue la linea, non la posizione fra quelle visibili.
        std::size_t slot = out.size();
        if (!r.reliabilityTrendByMachine)
            for (std::size_t i = 0; i < c.lines.size(); ++i) if (c.lines[i].id == key) slot = i % colors.size();
        Series s;
        s.id = std::to_string(key);
        s.name = r.reliabilityTrendByMachine ? c.machineLabel(key) : lineName(c, key);
        s.color = colors[slot];
        for (const auto& [ts, v] : points) {
            const auto value = mttr ? v.mttrS() : v.mtbfS();
            if (value) s.points.push_back({std::max(static_cast<double>(ts), static_cast<double>(r.from)), *value / 60});
        }
        if (points.size() > 1) step = static_cast<double>(points[1].first - points[0].first);
        out.push_back(std::move(s));
    }
    chart.setValueFormat([](double v) { return ui::number(v, 0) + " min"; });
    chart.setData(std::move(out), span(r), step);
}

void showOeeComparison(BarChart& chart, const AnalyticsResult& r, const AppConfig& c, GroupBy by) {
    std::vector<Category> cat;
    auto s = oeeSeries();
    const auto add = [&](int id, std::string label, const OeeSums& sums, double target) {
        const OeeValue v = oee::compute(sums);
        cat.push_back({id, std::move(label), target, 0});
        s[0].values.push_back(orNone(v.oee));
        s[1].values.push_back(orNone(v.availability));
        s[2].values.push_back(orNone(v.performance));
        s[3].values.push_back(orNone(v.quality));
    };
    if (by == GroupBy::Machine) {
        for (const auto& [id, sums] : r.byMachine) if (const auto* m = c.machine(id)) add(id, m->code, sums, m->oee.targetOee);
    } else if (by == GroupBy::Line) {
        for (const auto& [id, sums] : r.byLine) {
            std::vector<int> machines;
            for (const auto& m : c.machines) if (m.lineId == id) machines.push_back(m.id);
            add(id, lineName(c, id), sums, averageTarget(c, machines, &OeeParameters::targetOee));
        }
    } else {
        for (const auto& [id, sums] : r.byShift) add(id, shiftName(c, id), sums, averageTarget(c, r.scope, &OeeParameters::targetOee));
    }
    chart.setValueMaximum(1);
    chart.setValueFormat([](double v) { return ui::percent(std::isnan(v) ? std::nullopt : std::optional(v), std::abs(v * 100 - std::round(v * 100)) < 1e-6 ? 0 : 1); });
    chart.setData(std::move(cat), std::move(s));
}

void showLineProduction(BarChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    const auto& t = Theme::get();
    std::vector<Category> cat;
    std::vector<Series> s{series("good", "Buoni", t.seriesPerformance), series("scrap", "Scarti", t.critical)};
    for (const auto& [id, sums] : r.byLine) {
        cat.push_back({id, lineName(c, id)});
        s[0].values.push_back(sums.good);
        s[1].values.push_back(sums.scrap);
    }
    chart.setStacked(true);
    chart.setData(std::move(cat), std::move(s));
}

void showStops(BarChart& chart, const AnalyticsResult& r, const AppConfig& c, GroupBy by) {
    std::vector<std::pair<int, StopStat>> items;
    for (const auto& [id, s] : by == GroupBy::Line ? r.stopsByLine : r.stopsByMachine) items.push_back({id, s});
    std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.second.seconds > b.second.seconds; });
    std::vector<Category> cat;
    auto s = series("stops", "Tempo di fermo", Theme::get().serious);
    for (const auto& [id, stat] : items) {
        cat.push_back({id, by == GroupBy::Line ? lineName(c, id) : c.machineLabel(id)});
        s.values.push_back(stat.seconds / 60);
    }
    chart.setValueFormat([](double v) { return ui::number(v) + " min"; });
    chart.setData(std::move(cat), {std::move(s)});
}

void showLosses(PieChart& chart, const AnalyticsResult& r) {
    const auto& t = Theme::get();
    const LossBreakdown l = oee::losses(r.total);
    chart.setValueFormat([](double v) { return ui::number(v, 1) + " h"; });
    chart.setData({{1, "Fermi", l.availabilityS / 3600, t.seriesAvailability},
                   {2, "Velocità ridotta", l.speedS / 3600, t.seriesPerformance},
                   {3, "Scarti", l.qualityS / 3600, t.seriesQuality}}, "ore macchina");
}

void showStates(PieChart& chart, const AnalyticsResult& r) {
    std::array<double, kStatusCount> total{};
    for (const auto& [id, s] : r.stateSeconds) for (std::size_t i = 0; i < s.size(); ++i) total[i] += s[i];
    std::vector<Slice> slices;
    for (int i = 0; i < kStatusCount; ++i) {
        const auto st = static_cast<MachineStatus>(i);
        slices.push_back({i + 1, std::string(toString(st)), total[static_cast<std::size_t>(i)] / 3600, Theme::get().status(st)});
    }
    chart.setValueFormat([](double v) { return ui::number(v, 1) + " h"; });
    chart.setData(std::move(slices), "ore macchina");
}

void showTopAlarms(BarChart& chart, const AnalyticsResult& r) {
    std::vector<Category> cat;
    auto s = series("count", "Eventi", Theme::get().seriesOee);
    for (const auto& a : r.alarms.byCode) {
        if (cat.size() == 10) break;
        cat.push_back({a.code, std::to_string(a.code) + " " + a.description});
        s.values.push_back(a.count);
    }
    chart.setData(std::move(cat), {std::move(s)});
}

void showTopMachines(BarChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    std::vector<Category> cat;
    auto s = series("count", "Allarmi", Theme::get().seriesOee);
    for (const auto& [id, n] : r.alarms.byMachine) {
        if (cat.size() == 10) break;
        cat.push_back({id, c.machineLabel(id)});
        s.values.push_back(n);
    }
    chart.setData(std::move(cat), {std::move(s)});
}

void showSeverity(PieChart& chart, const AnalyticsResult& r) {
    std::vector<Slice> slices;
    for (int i = 0; i < kSeverityCount; ++i) {
        const auto sev = static_cast<AlarmSeverity>(i);
        slices.push_back({i + 1, std::string(toString(sev)), static_cast<double>(r.alarms.bySeverity[static_cast<std::size_t>(i)]), Theme::get().severity(sev)});
    }
    chart.setData(std::move(slices), "allarmi");
}

void showCategories(BarChart& chart, const AnalyticsResult& r) {
    std::vector<Category> cat;
    auto s = series("count", "Allarmi", Theme::get().seriesOee);
    int id = 0;
    for (const auto& [name, n] : r.alarms.byCategory) { cat.push_back({++id, name}); s.values.push_back(n); }
    chart.setData(std::move(cat), {std::move(s)});
}

void showAlarmsByShift(BarChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    std::vector<Category> cat;
    auto s = series("count", "Allarmi", Theme::get().seriesOee);
    for (const auto& [id, n] : r.alarms.byShift) { cat.push_back({id, shiftName(c, id)}); s.values.push_back(n); }
    chart.setData(std::move(cat), {std::move(s)});
}

void showAlarmsByHour(BarChart& chart, const AnalyticsResult& r) {
    std::vector<Category> cat;
    auto s = series("count", "Allarmi", Theme::get().seriesOee);
    for (int h = 0; h < 24; ++h) {
        cat.push_back({h + 1, (h < 10 ? "0" : "") + std::to_string(h)});
        s.values.push_back(r.alarms.byHour[static_cast<std::size_t>(h)]);
    }
    chart.setData(std::move(cat), {std::move(s)});
}

void showHeatmap(HeatmapChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    std::vector<HeatmapRow> rows;
    for (int id : scopeMachines(r)) {
        HeatmapRow row{id, c.machineLabel(id), std::vector<double>(24, 0.0)};
        if (const auto it = r.alarms.hourByMachine.find(id); it != r.alarms.hourByMachine.end())
            for (std::size_t h = 0; h < 24; ++h) row.values[h] = it->second[h];
        rows.push_back(std::move(row));
    }
    std::vector<std::string> hours;
    for (int h = 0; h < 24; ++h) hours.push_back((h < 10 ? "0" : "") + std::to_string(h));
    chart.setData(std::move(rows), std::move(hours), "allarmi per ora");
}

void showAlarmTimeline(TimelineChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    std::vector<TimelineKind> kinds;
    for (int i = 0; i < kSeverityCount; ++i) kinds.push_back({std::string(toString(static_cast<AlarmSeverity>(i))), Theme::get().severity(static_cast<AlarmSeverity>(i))});
    const bool single = r.filter.machineId != 0;
    std::map<int, TimelineRow> rows;
    if (!single) for (int id : r.scope) rows[id] = {id, c.machineLabel(id), {}};
    for (const auto& e : r.alarmEvents) {
        auto& row = rows[single ? e.code : e.machineId];
        if (row.label.empty()) row = {r.filter.machineId, std::to_string(e.code) + " " + e.description, {}};
        row.segments.push_back({static_cast<double>(e.start), static_cast<double>(std::min(e.end.value_or(r.to), r.to)), static_cast<int>(e.severity),
                                std::to_string(e.code) + " " + e.description + (e.isCause() ? "" : " (conseguenza)")});
    }
    std::vector<TimelineRow> out;
    for (auto& [k, row] : rows) out.push_back(std::move(row));
    chart.setData(std::move(out), std::move(kinds), span(r));
}

void showStopTimeline(TimelineChart& chart, const AnalyticsResult& r, const AppConfig& c) {
    std::vector<TimelineKind> kinds;
    for (int i = 0; i < kStatusCount; ++i) kinds.push_back({std::string(toString(static_cast<MachineStatus>(i))), Theme::get().status(static_cast<MachineStatus>(i))});
    // RUNNING e WARNING non sono fermi: non occupano la legenda.
    const std::array<int, 4> shown{1, 2, 4, 5};
    std::vector<TimelineKind> used;
    std::array<int, kStatusCount> slot{};
    for (int i : shown) { slot[static_cast<std::size_t>(i)] = static_cast<int>(used.size()); used.push_back(kinds[static_cast<std::size_t>(i)]); }
    const bool single = r.filter.machineId != 0;
    std::map<int, TimelineRow> rows;
    if (!single) for (int id : r.scope) rows[id] = {id, c.machineLabel(id), {}};
    for (const auto& s : r.states) {
        const std::string reason(toString(s.reason));
        auto& row = rows[single ? static_cast<int>(s.reason) : s.machineId];
        if (row.label.empty()) row = {r.filter.machineId, reason, {}};
        row.segments.push_back({static_cast<double>(s.start), static_cast<double>(*s.end), slot[static_cast<std::size_t>(s.status)], reason});
    }
    std::vector<TimelineRow> out;
    for (auto& [k, row] : rows) out.push_back(std::move(row));
    chart.setData(std::move(out), std::move(used), span(r));
}

}  // namespace im::dashboard

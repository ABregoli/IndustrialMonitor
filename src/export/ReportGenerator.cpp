#include "export/ReportGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

#include "core/Time.h"
#include "export/PdfWriter.h"
#include "oee/OeeCalculator.h"

namespace im::report {
namespace {

std::string fixed(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}
std::string thousands(double v) {
    std::string s = std::to_string(std::llround(v));
    for (int i = static_cast<int>(s.size()) - 3; i > (s[0] == '-' ? 1 : 0); i -= 3) s.insert(static_cast<std::size_t>(i), ".");
    return s;
}
ReportCell percent(const std::optional<double>& v) {
    if (!v) return ReportCell("N/D");
    return {*v * 100, 1, fixed(*v * 100, 1) + "%"};
}
ReportCell count(double v) { return {v, 0, thousands(v)}; }
ReportCell minutes(double seconds) { return {seconds / 60, 1, timeutil::formatDuration(seconds)}; }
ReportCell optionalMinutes(const std::optional<double>& s) { return s ? minutes(*s) : ReportCell("N/D"); }
std::string dateText(int ymd) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02d/%02d/%04d", ymd % 100, ymd / 100 % 100, ymd / 10000);
    return buf;
}

const std::vector<ReportColumn> kOeeColumns{{"OEE %", 1, true}, {"Avail. %", 1, true}, {"Perf. %", 1, true}, {"Quality %", 1, true},
                                            {"Pianificati", 1.1, true}, {"Prodotti", 1.1, true}, {"Buoni", 1.1, true}, {"Scarti", 1, true}};

void appendOee(std::vector<ReportCell>& row, const OeeSums& s) {
    const OeeValue v = oee::compute(s);
    for (const auto& x : {v.oee, v.availability, v.performance, v.quality}) row.push_back(percent(x));
    row.push_back(count(s.plannedCount));
    row.push_back(count(s.total));
    row.push_back(count(s.good));
    row.push_back(count(s.scrap));
}

std::vector<ReportColumn> withOee(std::vector<ReportColumn> head) {
    head.insert(head.end(), kOeeColumns.begin(), kOeeColumns.end());
    return head;
}

ReportBar oeeBar(const std::string& label, const OeeSums& s, double target) {
    const auto v = oee::compute(s).oee;
    return {label, v.value_or(0) * 100, v ? fixed(*v * 100, 1) + "%" : "N/D", target * 100};
}

double plantTarget(const AppConfig& c, const std::vector<int>& scope) {
    double sum = 0;
    int n = 0;
    for (int id : scope) if (const auto* m = c.machine(id)) { sum += m->oee.targetOee; ++n; }
    return n ? sum / n : 0.85;
}

std::string shiftName(const AppConfig& c, int id) {
    const auto* s = c.shift(id);
    return s ? s->name : "Non pianificato";
}

void buildShiftOrDaily(ReportDocument& d, bool daily, Repository& repo, const AppConfig& c, const AnalyticsResult& a) {
    std::map<std::pair<int, int>, OeeSums> rows;
    for (const auto& s : repo.shiftSums(a.from, a.to, a.filter.shiftId))
        if (s.shiftId && std::find(a.scope.begin(), a.scope.end(), s.machineId) != a.scope.end())
            rows[{s.shiftDate, daily ? 0 : s.shiftId}] += s.sums;
    ReportTable t;
    t.title = daily ? "OEE per giorno (i turni notturni appartengono al giorno di inizio)" : "OEE per turno";
    t.columns = daily ? withOee({{"Data", 1.2}}) : withOee({{"Data", 1.2}, {"Turno", 1.2}});
    ReportBarChart chart{daily ? "OEE giornaliero" : "OEE per turno, media del periodo", {}, 100};
    const double target = plantTarget(c, a.scope);
    for (const auto& [key, sums] : rows) {
        std::vector<ReportCell> row{dateText(key.first)};
        if (!daily) row.push_back(shiftName(c, key.second));
        appendOee(row, sums);
        t.rows.push_back(std::move(row));
        if (daily) chart.bars.push_back(oeeBar(dateText(key.first).substr(0, 5), sums, target));
    }
    if (!daily) for (const auto& [id, sums] : a.byShift) chart.bars.push_back(oeeBar(shiftName(c, id), sums, target));
    d.charts.push_back(std::move(chart));
    d.tables.push_back(std::move(t));
}

void buildAlarms(ReportDocument& d, const AppConfig& c, const AnalyticsResult& a) {
    const auto& s = a.alarms;
    d.kpis = {{"Cause", thousands(s.total)}, {"Conseguenze", thousands(s.consequences)}, {"Attivi", thousands(s.active)}, {"Fermi causati", thousands(s.stopsCaused)},
              {"MTTR", s.reliability.mttrS() ? timeutil::formatDuration(*s.reliability.mttrS()) : "N/D"},
              {"MTBF", s.reliability.mtbfS() ? timeutil::formatDuration(*s.reliability.mtbfS()) : "N/D"}};
    ReportBarChart top{"Allarmi più frequenti (solo cause)", {}, 0};
    ReportTable codes{"Riepilogo per codice (solo cause)", {{"Codice", .7}, {"Descrizione", 3.4}, {"Gravità", 1}, {"Eventi", .8, true}, {"Durata media", 1.1, true}, {"Durata totale", 1.1, true}, {"Ricorrente", .9}}, {}};
    for (const auto& x : s.byCode) {
        if (top.bars.size() < 10) top.bars.push_back({std::to_string(x.code) + " " + x.description, static_cast<double>(x.count), thousands(x.count)});
        codes.rows.push_back({std::to_string(x.code), x.description, std::string(toString(x.severity)), count(x.count), minutes(x.meanDurationS), minutes(x.totalDurationS), std::string(x.recurring ? "Sì" : "No")});
    }
    d.charts.push_back(std::move(top));
    d.tables.push_back(std::move(codes));
    // Una tabella per macchina: catene dalla piu' recente, ciascuna con la causa e poi le conseguenze in ordine di arrivo.
    std::map<int, std::vector<const AlarmEvent*>> byMachine;
    for (const auto& e : a.alarmEvents) byMachine[e.machineId].push_back(&e);
    for (auto& [id, events] : byMachine) {
        const auto chain = [](const AlarmEvent* e) { return e->isCause() ? e->id : e->causeId; };
        std::stable_sort(events.begin(), events.end(), [&](const auto* x, const auto* y) { return chain(x) != chain(y) ? chain(x) > chain(y) : x->sequence < y->sequence; });
        ReportTable t{"Registro eventi " + c.machineLabel(id), {{"Attivazione", 1.5}, {"Ordine", .7}, {"Codice", .6}, {"Descrizione", 2.8}, {"Gravità", .9}, {"Stato", 1}, {"Risoluzione", 1.5}, {"Durata", .8, true}, {"Operatore", 1.1}}, {}};
        for (const auto* e : events) {
            const auto* o = c.operatorById(e->operatorId);
            t.rows.push_back({timeutil::format(e->start), e->isCause() ? std::string("Causa") : std::to_string(e->sequence) + "°", std::to_string(e->code), e->description, std::string(toString(e->severity)),
                              std::string(toString(e->state())), e->end ? timeutil::format(*e->end) : "-",
                              e->end ? minutes(static_cast<double>(*e->end - e->start) / 1000.0) : ReportCell("-"), o ? o->name : "-"});
        }
        d.tables.push_back(std::move(t));
    }
}

void buildStops(ReportDocument& d, const AppConfig& c, const AnalyticsResult& a) {
    ReportTable reasons{"Fermi per causa", {{"Causa", 2.5}, {"Fermi", 1, true}, {"Durata totale", 1.2, true}, {"Durata media", 1.2, true}}, {}};
    ReportBarChart chart{"Tempo di fermo per causa", {}, 0};
    StopStat total;
    for (int i = 0; i < kStopReasonCount; ++i) {
        const auto& s = a.stopsByReason[static_cast<std::size_t>(i)];
        if (s.seconds <= 0) continue;
        total.count += s.count;
        total.seconds += s.seconds;
        const std::string name(toString(static_cast<StopReason>(i)));
        reasons.rows.push_back({name, count(s.count), minutes(s.seconds), s.count ? minutes(s.seconds / s.count) : ReportCell("-")});
        chart.bars.push_back({name, s.seconds / 60, timeutil::formatDuration(s.seconds)});
    }
    d.kpis = {{"Fermi", thousands(total.count)}, {"Tempo di fermo", timeutil::formatDuration(total.seconds)},
              {"Durata media", total.count ? timeutil::formatDuration(total.seconds / total.count) : "N/D"}};
    d.charts.push_back(std::move(chart));
    d.tables.push_back(std::move(reasons));
    ReportTable events{"Elenco dei fermi", {{"Macchina", 2}, {"Stato", 1.2}, {"Causa", 1.6}, {"Inizio", 1.6}, {"Fine", 1.6}, {"Durata", 1, true}}, {}};
    for (auto it = a.states.rbegin(); it != a.states.rend(); ++it)
        events.rows.push_back({c.machineLabel(it->machineId), std::string(toString(it->status)), std::string(toString(it->reason)), timeutil::format(it->start),
                               timeutil::format(*it->end), minutes(static_cast<double>(*it->end - it->start) / 1000.0)});
    d.tables.push_back(std::move(events));
}

void buildComparison(ReportDocument& d, const AppConfig& c, const AnalyticsResult& a) {
    ReportBarChart chart{"OEE per macchina", {}, 100};
    ReportTable machines{"Confronto tra macchine", withOee({{"Macchina", 2.6}}), {}};
    for (const auto& [id, s] : a.byMachine) {
        const auto* m = c.machine(id);
        chart.bars.push_back(oeeBar(c.machineLabel(id), s, m ? m->oee.targetOee : 0.85));
        std::vector<ReportCell> row{c.machineLabel(id)};
        appendOee(row, s);
        machines.rows.push_back(std::move(row));
    }
    std::stable_sort(chart.bars.begin(), chart.bars.end(), [](const auto& x, const auto& y) { return x.value > y.value; });
    ReportTable lines{"Confronto tra linee", withOee({{"Linea", 2.6}}), {}};
    for (const auto& [id, s] : a.byLine) {
        const auto* l = c.line(id);
        std::vector<ReportCell> row{l ? l->name : std::to_string(id)};
        appendOee(row, s);
        lines.rows.push_back(std::move(row));
    }
    ReportTable shifts{"Confronto tra turni", withOee({{"Turno", 2.6}}), {}};
    for (const auto& [id, s] : a.byShift) {
        std::vector<ReportCell> row{shiftName(c, id)};
        appendOee(row, s);
        shifts.rows.push_back(std::move(row));
    }
    ReportTable reliability{"Affidabilità per macchina", {{"Macchina", 2.6}, {"Guasti", 1, true}, {"MTTR", 1.2, true}, {"MTBF", 1.2, true}}, {}};
    for (const auto& [id, r] : a.reliabilityByMachine)
        reliability.rows.push_back({c.machineLabel(id), count(r.failures), optionalMinutes(r.mttrS()), optionalMinutes(r.mtbfS())});
    d.charts.push_back(std::move(chart));
    for (auto* t : {&machines, &lines, &shifts, &reliability}) d.tables.push_back(std::move(*t));
}

}  // namespace

std::string title(ReportType t) {
    switch (t) {
        case ReportType::ShiftOee: return "Report OEE per turno";
        case ReportType::DailyOee: return "Report OEE giornaliero";
        case ReportType::Alarms: return "Report allarmi";
        case ReportType::Stops: return "Report fermi macchina";
        case ReportType::Comparison: return "Report comparativo";
    }
    return {};
}

std::string fileStem(ReportType t) {
    switch (t) {
        case ReportType::ShiftOee: return "oee_turni";
        case ReportType::DailyOee: return "oee_giornaliero";
        case ReportType::Alarms: return "allarmi";
        case ReportType::Stops: return "fermi";
        case ReportType::Comparison: return "comparativo";
    }
    return "report";
}

ReportDocument build(ReportType type, Repository& repo, const AppConfig& c, const AnalyticsResult& a) {
    ReportDocument d;
    d.title = title(type);
    d.plant = c.plantName;
    d.period = "Dal " + timeutil::format(a.from, "%d/%m/%Y %H:%M") + " al " + timeutil::format(a.to, "%d/%m/%Y %H:%M");
    d.selection = a.filter.machineId ? c.machineLabel(a.filter.machineId) : (c.line(a.filter.lineId) ? c.line(a.filter.lineId)->name : "Tutte le macchine");
    if (a.filter.shiftId) d.selection += ", turno " + shiftName(c, a.filter.shiftId);
    const OeeValue v = oee::compute(a.total);
    d.kpis = {{"OEE", percent(v.oee).text}, {"Availability", percent(v.availability).text}, {"Performance", percent(v.performance).text},
              {"Quality", percent(v.quality).text}, {"Pezzi prodotti", thousands(a.total.total)}};
    switch (type) {
        case ReportType::ShiftOee: buildShiftOrDaily(d, false, repo, c, a); break;
        case ReportType::DailyOee: buildShiftOrDaily(d, true, repo, c, a); break;
        case ReportType::Alarms: buildAlarms(d, c, a); break;
        case ReportType::Stops: buildStops(d, c, a); break;
        case ReportType::Comparison: buildComparison(d, c, a); break;
    }
    return d;
}

void saveCsv(const ReportDocument& d, const CsvOptions& options, const std::string& path) {
    CsvWriter w(options);
    w.row({d.title, d.plant});
    w.row({d.period, d.selection});
    for (const auto& [k, v] : d.kpis) w.row({k, v});
    for (const auto& t : d.tables) {
        w.row({});
        w.row({t.title});
        std::vector<std::string> head;
        for (std::size_t i = 0; i < t.columns.size(); ++i) {
            // Nel CSV le durate sono numeri in minuti, utilizzabili nei calcoli.
            const bool duration = t.columns[i].title.find("Durata") != std::string::npos || t.columns[i].title.starts_with("MT");
            head.push_back(t.columns[i].title + (duration ? " (min)" : ""));
        }
        w.row(head);
        for (const auto& r : t.rows) {
            std::vector<std::string> cells;
            for (const auto& c : r) cells.push_back(c.number ? w.number(c.value, c.decimals) : c.text);
            w.row(cells);
        }
    }
    w.save(path);
}

void savePdf(const ReportDocument& d, const std::string& path) {
    PdfWriter pdf(true);
    const PdfColor ink{.10, .13, .17}, muted{.42, .47, .53}, accent{.15, .49, .88}, rule{.82, .85, .88}, band{.95, .96, .97}, low{.86, .24, .24};
    const double margin = 36, right = pdf.width() - margin, bottom = pdf.height() - 44;
    double y = 0;
    const auto page = [&] { pdf.newPage(); y = margin; };
    const auto need = [&](double h) { if (y + h > bottom) page(); };

    page();
    pdf.fillRect(0, 0, pdf.width(), 6, accent);
    y += 14;
    pdf.text(margin, y, d.title, 20, true, ink);
    pdf.textRight(right, y, d.plant, 11, true, ink);
    y += 18;
    pdf.text(margin, y, d.period, 10, false, muted);
    pdf.textRight(right, y, d.selection, 10, false, muted);
    y += 18;

    const double gap = 10, w = (right - margin - gap * (static_cast<double>(d.kpis.size()) - 1)) / static_cast<double>(d.kpis.size());
    for (std::size_t i = 0; i < d.kpis.size(); ++i) {
        const double x = margin + static_cast<double>(i) * (w + gap);
        pdf.fillRect(x, y, w, 46, band);
        pdf.text(x + 10, y + 16, d.kpis[i].first, 9, false, muted);
        pdf.text(x + 10, y + 36, d.kpis[i].second, 16, true, ink);
    }
    y += 66;

    for (const auto& c : d.charts) {
        if (c.bars.empty()) continue;
        need(40);
        pdf.text(margin, y, c.title, 12, true, ink);
        y += 14;
        double maximum = c.maximum;
        if (maximum <= 0) for (const auto& b : c.bars) maximum = std::max(maximum, b.value);
        if (maximum <= 0) maximum = 1;
        const double left = margin + 190, span = right - left - 60;
        bool hasTarget = false;
        for (const auto& b : c.bars) {
            need(16);
            pdf.text(margin, y + 9, PdfWriter::fit(b.label, 182, 9), 9, false, ink);
            const bool under = b.target >= 0 && b.value < b.target;
            pdf.fillRect(left, y + 1, span * std::clamp(b.value / maximum, 0.0, 1.0), 10, under ? low : accent);
            if (b.target >= 0) {
                hasTarget = true;
                const double tx = left + span * std::clamp(b.target / maximum, 0.0, 1.0);
                pdf.line(tx, y - 1, tx, y + 13, 1.2, ink);
            }
            pdf.textRight(right, y + 9, b.display, 9, true, ink);
            y += 16;
        }
        if (hasTarget) {
            pdf.text(left, y + 9, "Linea verticale: target. In rosso i valori sotto target.", 8, false, muted);
            y += 14;
        }
        y += 14;
    }

    for (const auto& t : d.tables) {
        need(60);
        pdf.text(margin, y + 4, t.title, 12, true, ink);
        y += 14;
        double weights = 0;
        for (const auto& c : t.columns) weights += c.weight;
        const double unit = (right - margin) / weights;
        const auto header = [&] {
            pdf.fillRect(margin, y, right - margin, 16, band);
            double x = margin;
            for (const auto& c : t.columns) {
                const double cw = c.weight * unit;
                const std::string s = PdfWriter::fit(c.title, cw - 8, 8, true);
                if (c.numeric) pdf.textRight(x + cw - 4, y + 11, s, 8, true, muted); else pdf.text(x + 4, y + 11, s, 8, true, muted);
                x += cw;
            }
            y += 16;
        };
        header();
        if (t.rows.empty()) { pdf.text(margin + 4, y + 11, "Nessun dato nel periodo selezionato.", 9, false, muted); y += 16; }
        for (const auto& row : t.rows) {
            if (y + 14 > bottom) { page(); header(); }
            double x = margin;
            for (std::size_t i = 0; i < row.size() && i < t.columns.size(); ++i) {
                const double cw = t.columns[i].weight * unit;
                const std::string s = PdfWriter::fit(row[i].text, cw - 8, 8);
                if (t.columns[i].numeric) pdf.textRight(x + cw - 4, y + 10, s, 8, false, ink); else pdf.text(x + 4, y + 10, s, 8, false, ink);
                x += cw;
            }
            y += 14;
            pdf.line(margin, y, right, y, 0.3, rule);
        }
        y += 22;
    }

    const std::string generated = "Generato il " + timeutil::format(timeutil::now(), "%d/%m/%Y %H:%M");
    for (int i = 0; i < pdf.pageCount(); ++i) {
        pdf.selectPage(i);
        pdf.text(margin, pdf.height() - 22, generated, 8, false, muted);
        pdf.textRight(right, pdf.height() - 22, "Pagina " + std::to_string(i + 1) + " di " + std::to_string(pdf.pageCount()), 8, false, muted);
    }
    pdf.save(path, d.title);
}

}  // namespace im::report

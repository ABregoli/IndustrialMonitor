#include <FL/Fl.H>

#include <algorithm>

#include "core/Time.h"
#include "dashboard/Pages.h"
#include "oee/OeeCalculator.h"

namespace im::dashboard {
using ui::Theme;
using Items = charts::ChartEngine::Items;

MachinesPage::MachinesPage(UiContext& ctx) : Page(ctx) {
    add(back_ = new ui::CustomButton(0, 0, 10, 30, "‹  Tutte le macchine", [this] { ctx_.filters.selectMachine(0); }));
    add(tableCard_ = new ui::CustomCard(0, 0, 100, 100, "Situazione del turno in corso"));
    table_ = new ui::CustomTable({{"Macchina", 2.2}, {"Linea", 1}, {"Stato", 1.3}, {"Da", 1}, {"OEE", .8, true}, {"Avail.", .8, true}, {"Perf.", .8, true}, {"Quality", .8, true},
                                  {"Pianificati", 1, true}, {"Prodotti", 1, true}, {"Scarti", .8, true}, {"Pezzi/min", .9, true}, {"Allarmi", .8, true}});
    table_->onRow = [this](std::int64_t id) { ctx_.filters.selectMachine(static_cast<int>(id)); };
    tableCard_->add(table_);
    add(info_ = new ui::CustomCard(0, 0, 100, 100, "Macchina"));
    info_->add(status_ = new ui::StatusIndicator);
    info_->add(infoText_ = new ui::Label);
    kpi_.create(*this);
    static constexpr std::array<const char*, 8> names{"Produzione pianificata", "Produzione effettiva", "Pezzi buoni", "Scarti", "Velocità attuale", "Ciclo medio", "OEE turno", "Allarmi attivi"};
    for (std::size_t i = 0; i < tiles_.size(); ++i) add(tiles_[i] = new ui::StatTile(names[i]));

    comparison_ = addChart<charts::BarChart>("Confronto OEE tra macchine", Items::Machines, false, charts::BarChart::Orientation::Vertical);
    comparison_->setSortable(true);
    stops_ = addChart<charts::BarChart>("Tempo di fermo per macchina", Items::Machines, false, charts::BarChart::Orientation::Horizontal);
    trend_ = addChart<charts::LineChart>("Andamento OEE", Items::None, true);
    production_ = addChart<charts::LineChart>("Andamento produttivo", Items::None, true);
    speed_ = addChart<charts::LineChart>("Velocità (pezzi/min)", Items::None, true);
    cycle_ = addChart<charts::LineChart>("Ciclo medio (secondi)", Items::None, true);
    states_ = addChart<charts::PieChart>("Distribuzione stati", Items::None, false);
    losses_ = addChart<charts::PieChart>("Distribuzione perdite", Items::None, false);
    stopTimeline_ = addChart<charts::TimelineChart>("Timeline fermi per causa", Items::None, true);
    alarmTimeline_ = addChart<charts::TimelineChart>("Timeline allarmi per codice", Items::None, true);
}

void MachinesPage::updateVisibility() {
    const int id = machineId();
    if (id == shown_) return;
    const bool detail = id != 0, was = shown_ > 0;
    if (shown_ < 0 || detail != was) {
        const auto set = [](Fl_Widget* o, bool on) { on ? o->show() : o->hide(); };
        for (auto* o : std::initializer_list<Fl_Widget*>{tableCard_, card(comparison_), card(stops_)}) set(o, !detail);
        for (auto* o : std::initializer_list<Fl_Widget*>{back_, info_, card(trend_), card(production_), card(speed_), card(cycle_), card(states_), card(losses_), card(stopTimeline_), card(alarmTimeline_)}) set(o, detail);
        for (auto* o : kpi_.cards) set(o, detail);
        for (auto* o : tiles_) set(o, detail);
        scroll_to(0, 0);
    }
    shown_ = id;
    relayout();
}

void MachinesPage::onSnapshot(const PlantSnapshot& s) {
    updateVisibility();
    const auto c = ctx_.app.config();
    const auto& t = Theme::get();
    std::vector<ui::TableRow> rows;
    for (const auto& m : s.machines) {
        const auto* cfg = c->machine(m.machineId);
        if (!cfg) continue;
        const auto* line = c->line(cfg->lineId);
        const auto duration = timeutil::formatDuration(static_cast<double>(s.ts - m.statusSince) / 1000.0);
        if (!shown_) {
            if (ctx_.filters.state().lineId && cfg->lineId != ctx_.filters.state().lineId) continue;
            const Fl_Color level = t.level(m.oee.oee, c->thresholdGood, c->thresholdWarning);
            rows.push_back({m.machineId, {{cfg->code + "  " + cfg->name}, {line ? line->name : ""}, {std::string(toString(m.status)), t.status(m.status), true}, {duration},
                                          {ui::percent(m.oee.oee), level}, {ui::percent(m.oee.availability)}, {ui::percent(m.oee.performance)}, {ui::percent(m.oee.quality)},
                                          {ui::number(m.shift.plannedCount)}, {ui::number(m.shift.total)}, {ui::number(m.shift.scrap)}, {ui::number(m.speedPpm, 1)}, {std::to_string(m.activeAlarms)}}});
        } else if (m.machineId == shown_) {
            info_->setTitle(cfg->code + "  " + cfg->name);
            status_->set(m.status);
            infoText_->set(cfg->description + "\n" + (line ? line->name + ", " + line->description : "") + "\nStato da " + duration +
                           (m.reason == StopReason::None ? "" : "  ·  " + std::string(toString(m.reason))) + "\nCiclo ideale " + ui::number(cfg->oee.idealCycleSec, 1) +
                           " s  ·  Target turno " + ui::number(cfg->shiftTarget) + " pezzi");
            const auto& p = m.shift;
            tiles_[0]->set(ui::number(p.plannedCount), "a quest'ora del turno");
            tiles_[1]->set(ui::number(p.total), p.plannedCount > 0 ? ui::percent(p.total / p.plannedCount, 0) + " del piano" : "turno in corso");
            tiles_[2]->set(ui::number(p.good), "turno in corso");
            tiles_[3]->set(ui::number(p.scrap), p.total > 0 ? ui::percent(p.scrap / p.total) + " del totale" : "turno in corso");
            tiles_[4]->set(ui::number(m.speedPpm, 1), "pezzi/min, ideale " + ui::number(60 / cfg->oee.idealCycleSec, 1));
            tiles_[5]->set(p.total > 0 ? ui::number(m.averageCycleSec, 2) + " s" : "N/D", "ideale " + ui::number(cfg->oee.idealCycleSec, 2) + " s");
            tiles_[6]->set(ui::percent(m.oee.oee), "target " + ui::percent(cfg->oee.targetOee, 0), t.level(m.oee.oee, c->thresholdGood, c->thresholdWarning));
            tiles_[7]->set(std::to_string(m.activeAlarms), std::to_string(m.unacknowledgedAlarms) + " da riconoscere", m.worstSeverity ? t.severity(*m.worstSeverity) : 0);
        }
    }
    if (!shown_) table_->setRows(std::move(rows));
}

void MachinesPage::onAnalytics(const AnalyticsResult& r) {
    updateVisibility();
    const auto c = ctx_.app.config();
    if (!shown_) {
        showOeeComparison(*comparison_, r, *c, GroupBy::Machine);
        showStops(*stops_, r, *c, GroupBy::Machine);
        return;
    }
    if (r.filter.machineId != shown_) return;  // risultato di una selezione precedente
    kpi_.update(r, *c);
    showOeeTrend(*trend_, r, *c);
    showProductionTrend(*production_, r);
    showSpeedTrend(*speed_, r, *c);
    showCycleTrend(*cycle_, r, *c);
    showStates(*states_, r);
    showLosses(*losses_, r);
    showStopTimeline(*stopTimeline_, r, *c);
    showAlarmTimeline(*alarmTimeline_, r, *c);
}

int MachinesPage::layoutContent(int x, int y, int w, int) {
    if (shown_ <= 0) {
        const int rows = std::max<int>(3, static_cast<int>(ctx_.app.config()->machines.size()));
        const int height = 38 + ui::CustomTable::kHeaderHeight + rows * ui::CustomTable::kRowHeight + Theme::padding;
        y = row(x, y, w, height, {{tableCard_, 1}});
        table_->resize(tableCard_->contentX(), tableCard_->contentY(), tableCard_->contentW(), tableCard_->contentH());
        return row(x, y, w, 340, {{card(comparison_), 1.4}, {card(stops_), 1}});
    }
    back_->resize(x, y, 170, 30);
    y += 30 + Theme::gap;
    auto kpis = kpi_.items();
    if (w > 1500) {
        kpis.insert(kpis.begin(), {info_, 1.25});
        y = row(x, y, w, 176, kpis);
    } else {
        y = row(x, y, w, 162, {{info_, 1}});
        y = grid(x, y, w, 176, 260, std::vector<Fl_Widget*>(kpi_.cards.begin(), kpi_.cards.end()));
    }
    status_->resize(info_->contentX(), info_->contentY(), 150, 20);
    infoText_->resize(info_->contentX(), info_->contentY() + 26, info_->contentW(), 86);
    y = grid(x, y, w, 84, 150, std::vector<Fl_Widget*>(tiles_.begin(), tiles_.end()));
    y = row(x, y, w, 290, {{card(trend_), 1}, {card(production_), 1}});
    y = row(x, y, w, 330, {{card(stopTimeline_), 1}, {card(alarmTimeline_), 1}});
    return row(x, y, w, 260, {{card(speed_), 1}, {card(cycle_), 1}, {card(states_), 1}, {card(losses_), 1}});
}

}  // namespace im::dashboard

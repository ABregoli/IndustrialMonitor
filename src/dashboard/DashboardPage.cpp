#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>

#include "core/Time.h"
#include "dashboard/Pages.h"
#include "oee/OeeCalculator.h"

namespace im::dashboard {
using ui::Theme;
using Items = charts::ChartEngine::Items;
namespace draw = ui::draw;

// ---- KpiRow -----------------------------------------------------------------

void KpiRow::create(Fl_Group& parent) {
    static constexpr std::array<const char*, 4> names{"OEE", "Availability", "Performance", "Quality"};
    for (std::size_t i = 0; i < cards.size(); ++i) parent.add(cards[i] = new ui::KpiCard(names[i]));
}

std::vector<std::pair<Fl_Widget*, double>> KpiRow::items() const {
    std::vector<std::pair<Fl_Widget*, double>> out;
    for (auto* c : cards) out.push_back({c, 1});
    return out;
}

void KpiRow::update(const AnalyticsResult& r, const AppConfig& c) {
    const auto pick = [](const OeeValue& v) { return std::array{v.oee, v.availability, v.performance, v.quality}; };
    const auto now = pick(oee::compute(r.total)), before = pick(oee::compute(r.previousPeriod));
    const auto shift = pick(oee::compute(r.currentShift)), lastShift = pick(oee::compute(r.previousShift));
    const std::array targets{averageTarget(c, r.scope, &OeeParameters::targetOee), averageTarget(c, r.scope, &OeeParameters::targetAvailability),
                             averageTarget(c, r.scope, &OeeParameters::targetPerformance), averageTarget(c, r.scope, &OeeParameters::targetQuality)};
    const auto diff = [](const std::optional<double>& a, const std::optional<double>& b) { return a && b ? std::optional(*a - *b) : std::nullopt; };
    for (std::size_t i = 0; i < cards.size(); ++i) {
        const Fl_Color level = Theme::get().level(now[i], c.thresholdGood, c.thresholdWarning);
        const std::string state = !now[i] ? "Nessun dato" : *now[i] >= c.thresholdGood ? "Buono" : *now[i] >= c.thresholdWarning ? "Attenzione" : "Critico";
        cards[i]->set(now[i], targets[i], level, state, {"turno su prec.", diff(shift[i], lastShift[i])}, {"periodo su prec.", diff(now[i], before[i])});
    }
}

// ---- MachineCard ------------------------------------------------------------

MachineCard::MachineCard(const MachineConfig& config, std::function<void(int)> open)
    : CustomCard(0, 0, 100, 100), config_(config), open_(std::move(open)) {}

void MachineCard::set(const MachineLive& live, double good, double warning) {
    live_ = live;
    good_ = good;
    warning_ = warning;
    redraw();
}

int MachineCard::handle(int event) {
    switch (event) {
        case FL_ENTER: hot_ = true; fl_cursor(FL_CURSOR_HAND); redraw(); return 1;
        case FL_LEAVE: hot_ = false; fl_cursor(FL_CURSOR_DEFAULT); redraw(); return 1;
        case FL_PUSH: return 1;
        case FL_RELEASE: if (Fl::event_inside(this)) open_(config_.id); return 1;
        default: return CustomCard::handle(event);
    }
}

void MachineCard::drawContent() {
    const auto& t = Theme::get();
    if (hot_) draw::panel(x(), y(), w(), h(), t.surfaceAlt, t.accent);
    const int left = x() + 14, right = x() + w() - 14;
    fl_color(t.status(live_.status));
    fl_rounded_rectf(x() + 1, y() + 12, 3, h() - 24, 1);
    draw::textIn(config_.name, left, y() + 10, right - left - 118, 18, t.textPrimary, t.sizeNormal, FL_ALIGN_LEFT, true);
    draw::textIn(config_.code, left, y() + 28, 60, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
    const std::string status(toString(live_.status));
    const int pill = draw::width(status, t.sizeSmall - 1, true) + 26;
    ui::StatusIndicator::drawPill(right - pill, y() + 11, 20, status, t.status(live_.status));

    draw::textIn(ui::percent(live_.oee.oee), left, y() + 46, 110, 30, t.textPrimary, 22, FL_ALIGN_LEFT, true);
    draw::textIn("OEE turno", left + 86, y() + 54, 90, 18, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
    const int bar = right - left, by = y() + 80;
    fl_color(t.grid);
    fl_rounded_rectf(left, by, bar, 5, 2);
    if (live_.oee.oee) {
        fl_color(t.level(live_.oee.oee, good_, warning_));
        fl_rounded_rectf(left, by, std::max(5, static_cast<int>(bar * std::clamp(*live_.oee.oee, 0.0, 1.0))), 5, 2);
    }
    const int tx = left + static_cast<int>(bar * config_.oee.targetOee);
    fl_color(t.textPrimary);
    fl_rectf(tx, by - 3, 2, 11);

    const int column = (right - left + 28) / 2;
    const auto stat = [&](int c, int r, const char* label, const std::string& value, Fl_Color color) {
        const int sx = left + c * column, sy = y() + 94 + r * 19;
        draw::textIn(label, sx, sy, column - 28, 16, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        draw::textIn(value, sx, sy, column - 28, 16, color, t.sizeSmall, FL_ALIGN_RIGHT, true);
    };
    stat(0, 0, "Prodotti", ui::number(live_.shift.total), t.textPrimary);
    stat(1, 0, "Scarti", ui::number(live_.shift.scrap), t.textPrimary);
    stat(0, 1, "Pezzi/min", ui::number(live_.speedPpm, 1), t.textPrimary);
    stat(1, 1, "Allarmi", std::to_string(live_.activeAlarms), live_.worstSeverity ? t.severity(*live_.worstSeverity) : t.textPrimary);
}

// ---- InsightsCard -----------------------------------------------------------

InsightsCard::InsightsCard(std::function<void(int)> select) : CustomCard(0, 0, 100, 100, "Priorità di intervento"), select_(std::move(select)) {}

void InsightsCard::set(const std::vector<Insight>& insights) {
    insights_ = insights;
    redraw();
}

int InsightsCard::rowHeight() const { return std::clamp(contentH() / 4, 44, 72); }

int InsightsCard::handle(int event) {
    if (event == FL_ENTER || event == FL_PUSH) return 1;
    if (event == FL_RELEASE && Fl::event_inside(this)) {
        const int i = (Fl::event_y() - contentY()) / rowHeight();
        if (Fl::event_y() >= contentY() && i < static_cast<int>(insights_.size()) && insights_[static_cast<std::size_t>(i)].machineId)
            select_(insights_[static_cast<std::size_t>(i)].machineId);
        return 1;
    }
    return CustomCard::handle(event);
}

void InsightsCard::drawContent() {
    const auto& t = Theme::get();
    if (insights_.empty()) {
        draw::textIn("Nessuna perdita rilevante nel periodo.", contentX(), contentY(), contentW(), 30, t.textMuted, t.sizeNormal, FL_ALIGN_LEFT);
        return;
    }
    const int row = rowHeight();
    fl_push_clip(contentX(), contentY(), contentW(), contentH());
    int ly = contentY();
    for (const auto& i : insights_) {
        if (ly + row > contentY() + contentH() + 4) break;
        const std::string gain = "+" + ui::number(i.oeeGain * 100, 1) + " pt";
        const int gw = 74;
        draw::textIn(gain, contentX(), ly + 2, gw, 20, t.good, t.sizeTitle, FL_ALIGN_LEFT, true);
        draw::textIn("OEE stimati", contentX(), ly + 22, gw, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        const int lx = contentX() + gw + 8, lw = contentW() - gw - 8;
        draw::textIn(i.title, lx, ly + 2, lw, 20, t.textPrimary, t.sizeNormal, FL_ALIGN_LEFT, true);
        draw::textIn(i.detail, lx, ly + 21, lw, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
        ly += row;
    }
    fl_pop_clip();
}

// ---- DashboardPage ----------------------------------------------------------

DashboardPage::DashboardPage(UiContext& ctx) : Page(ctx) {
    kpi_.create(*this);
    static constexpr std::array<const char*, 9> names{"Macchine totali", "In produzione", "Ferme", "In allarme", "In manutenzione", "Offline",
                                                      "Produzione totale", "Pezzi buoni", "Pezzi scartati"};
    for (std::size_t i = 0; i < tiles_.size(); ++i) add(tiles_[i] = new ui::StatTile(names[i]));
    trend_ = addChart<charts::LineChart>("Andamento OEE", Items::None, true);
    production_ = addChart<charts::LineChart>("Produzione (pezzi per intervallo)", Items::None, true);
    comparison_ = addChart<charts::BarChart>("Confronto macchine", Items::Machines, false, charts::BarChart::Orientation::Vertical);
    comparison_->setSortable(true);
    losses_ = addChart<charts::PieChart>("Distribuzione perdite", Items::None, false);
    add(insights_ = new InsightsCard([this](int id) { ctx_.filters.selectMachine(id); }));
}

void DashboardPage::onSnapshot(const PlantSnapshot& s) {
    const auto c = ctx_.app.config();
    std::vector<int> ids;
    for (const auto& m : s.machines) ids.push_back(m.machineId);
    if (ids != machineIds_ || c != config_) {
        config_ = c;
        for (auto* m : machines_) { remove(m); Fl::delete_widget(m); }
        machines_.clear();
        machineIds_ = ids;
        for (int id : ids) {
            const auto* cfg = c->machine(id);
            if (!cfg) continue;
            machines_.push_back(new MachineCard(*cfg, [this](int machine) {
                ctx_.filters.selectMachine(machine);
                ctx_.navigate(ui::PageId::Machines);
            }));
            add(machines_.back());
        }
        relayout();
    }
    std::size_t k = 0;
    for (const auto& m : s.machines) if (k < machines_.size() && c->machine(m.machineId)) machines_[k++]->set(m, c->thresholdGood, c->thresholdWarning);

    const auto& t = Theme::get();
    const auto n = [&](MachineStatus st) { return s.statusCounts[static_cast<std::size_t>(st)]; };
    const int warnings = n(MachineStatus::Warning);
    tiles_[0]->set(std::to_string(s.machines.size()), std::to_string(c->lines.size()) + " linee");
    tiles_[1]->set(std::to_string(n(MachineStatus::Running) + warnings), warnings ? std::to_string(warnings) + " con avviso" : "nessun avviso", t.good);
    tiles_[2]->set(std::to_string(n(MachineStatus::Stopped)), "STOPPED", t.status(MachineStatus::Stopped));
    tiles_[3]->set(std::to_string(n(MachineStatus::Alarm)), "ALARM", t.status(MachineStatus::Alarm));
    tiles_[4]->set(std::to_string(n(MachineStatus::Maintenance)), "MAINTENANCE", t.status(MachineStatus::Maintenance));
    tiles_[5]->set(std::to_string(n(MachineStatus::Offline)), "OFFLINE", t.status(MachineStatus::Offline));
    const auto& p = s.plantShift;
    tiles_[6]->set(ui::number(p.total), "turno, piano " + ui::number(p.plannedCount));
    tiles_[7]->set(ui::number(p.good), p.total > 0 ? ui::percent(p.good / p.total) + " del totale" : "turno in corso");
    tiles_[8]->set(ui::number(p.scrap), p.total > 0 ? ui::percent(p.scrap / p.total) + " del totale" : "turno in corso");
}

void DashboardPage::onAnalytics(const AnalyticsResult& r) {
    const auto c = ctx_.app.config();
    kpi_.update(r, *c);
    showOeeTrend(*trend_, r, *c);
    showProductionTrend(*production_, r);
    showOeeComparison(*comparison_, r, *c, GroupBy::Machine);
    showLosses(*losses_, r);
    insights_->set(r.insights);
}

int DashboardPage::layoutContent(int x, int y, int w, int) {
    y = row(x, y, w, 176, kpi_.items());
    y = grid(x, y, w, 84, 130, std::vector<Fl_Widget*>(tiles_.begin(), tiles_.end()));
    y = grid(x, y, w, 140, 270, std::vector<Fl_Widget*>(machines_.begin(), machines_.end()));
    if (w > 1100) {
        y = row(x, y, w, 310, {{card(trend_), 1}, {card(production_), 1}});
        y = row(x, y, w, 310, {{card(comparison_), 1.35}, {card(losses_), 0.85}, {insights_, 1.1}});
    } else {
        for (auto* c : {card(trend_), card(production_), card(comparison_), card(losses_), static_cast<Fl_Widget*>(insights_)}) y = row(x, y, w, 300, {{c, 1}});
    }
    return y;
}

}  // namespace im::dashboard

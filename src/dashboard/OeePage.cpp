#include "dashboard/Pages.h"
#include "oee/OeeCalculator.h"

namespace im::dashboard {
using ui::Theme;
using Items = charts::ChartEngine::Items;

void PeriodTiles::create(Fl_Group& parent) {
    static constexpr std::array<const char*, 6> names{"OEE periodo selezionato", "OEE attuale (ultima ora)", "OEE medio turno", "OEE giornaliero", "OEE settimanale", "OEE mensile"};
    for (std::size_t i = 0; i < tiles.size(); ++i) parent.add(tiles[i] = new ui::StatTile(names[i]));
}

void PeriodTiles::update(const AnalyticsResult& r, const AppConfig& c) {
    const std::array<const OeeSums*, 6> sums{&r.total, &r.lastHour, &r.currentShift, &r.today, &r.week, &r.month};
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const OeeValue v = oee::compute(*sums[i]);
        tiles[i]->set(ui::percent(v.oee), "A " + ui::percent(v.availability, 0) + "  P " + ui::percent(v.performance, 0) + "  Q " + ui::percent(v.quality, 0),
                      Theme::get().level(v.oee, c.thresholdGood, c.thresholdWarning));
    }
}

OeePage::OeePage(UiContext& ctx) : Page(ctx) {
    periods_.create(*this);
    trend_ = addChart<charts::LineChart>("Storico OEE", Items::None, true);
    production_ = addChart<charts::LineChart>("Produzione (pezzi per intervallo)", Items::None, true);
    machines_ = addChart<charts::BarChart>("Confronto tra macchine", Items::Machines, false, charts::BarChart::Orientation::Vertical);
    lines_ = addChart<charts::BarChart>("Confronto tra linee", Items::Lines, false, charts::BarChart::Orientation::Vertical);
    shifts_ = addChart<charts::BarChart>("Confronto tra turni", Items::None, false, charts::BarChart::Orientation::Vertical);
    shifts_->onItemClicked = [this](int id) { ctx_.filters.selectShift(ctx_.filters.state().shiftId == id ? 0 : id); };
    for (auto* c : {machines_, lines_, shifts_}) c->setSortable(true);
    losses_ = addChart<charts::PieChart>("Distribuzione perdite", Items::None, false);
    add(insights_ = new InsightsCard([this](int id) { ctx_.filters.selectMachine(id); }));
}

void OeePage::onAnalytics(const AnalyticsResult& r) {
    const auto c = ctx_.app.config();
    periods_.update(r, *c);
    showOeeTrend(*trend_, r, *c);
    showProductionTrend(*production_, r);
    showOeeComparison(*machines_, r, *c, GroupBy::Machine);
    showOeeComparison(*lines_, r, *c, GroupBy::Line);
    showOeeComparison(*shifts_, r, *c, GroupBy::Shift);
    shifts_->setSelectedId(r.filter.shiftId);
    showLosses(*losses_, r);
    insights_->set(r.insights);
}

int OeePage::layoutContent(int x, int y, int w, int) {
    y = grid(x, y, w, 84, 180, std::vector<Fl_Widget*>(periods_.tiles.begin(), periods_.tiles.end()));
    y = row(x, y, w, 330, {{card(trend_), 1}});
    y = row(x, y, w, 310, {{card(machines_), 1.6}, {card(production_), 1}});
    return row(x, y, w, 300, {{card(lines_), 1}, {card(shifts_), 1}, {card(losses_), .9}, {insights_, 1.2}});
}

}  // namespace im::dashboard

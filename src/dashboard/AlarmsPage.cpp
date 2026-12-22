#include <algorithm>

#include "core/Time.h"
#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;
using Items = charts::ChartEngine::Items;
using Orientation = charts::BarChart::Orientation;

AlarmsPage::AlarmsPage(UiContext& ctx) : Page(ctx) {
    static constexpr std::array<const char*, 8> names{"Allarmi nel periodo", "Attivi", "Riconosciuti", "Non riconosciuti", "Tempo medio di risoluzione", "MTTR", "MTBF", "Fermi causati"};
    for (std::size_t i = 0; i < tiles_.size(); ++i) add(tiles_[i] = new ui::StatTile(names[i]));
    top_ = addChart<charts::BarChart>("Top 10 allarmi più frequenti", Items::None, false, Orientation::Horizontal);
    machines_ = addChart<charts::BarChart>("Top 10 macchine con più allarmi", Items::Machines, false, Orientation::Horizontal);
    severity_ = addChart<charts::PieChart>("Distribuzione per gravità", Items::None, false);
    heatmap_ = addChart<charts::HeatmapChart>("Allarmi per macchina e ora del giorno", Items::Machines, false);
    timeline_ = addChart<charts::TimelineChart>("Timeline allarmi", Items::Machines, true);
    categories_ = addChart<charts::BarChart>("Distribuzione per categoria", Items::None, false, Orientation::Horizontal);
    shifts_ = addChart<charts::BarChart>("Allarmi per turno", Items::None, false, Orientation::Vertical);
    shifts_->onItemClicked = [this](int id) { ctx_.filters.selectShift(ctx_.filters.state().shiftId == id ? 0 : id); };
    hours_ = addChart<charts::BarChart>("Allarmi per fascia oraria", Items::None, false, Orientation::Vertical);
    mttr_ = addChart<charts::LineChart>("MTTR nel tempo", Items::None, true);
    mtbf_ = addChart<charts::LineChart>("MTBF nel tempo", Items::None, true);
    for (auto* c : {mttr_, mtbf_}) c->setEmptyText("Nessun guasto con fermo nel periodo");
    add(tableCard_ = new ui::CustomCard(0, 0, 100, 100, "Durata, ripetizioni e allarmi ricorrenti (solo cause)"));
    tableCard_->add(table_ = new ui::CustomTable({{"Codice", .7}, {"Descrizione", 3}, {"Categoria", 1.2}, {"Gravità", 1.1}, {"Ripetizioni", 1, true}, {"Macchine", .9, true},
                                                  {"Durata media", 1.1, true}, {"Durata totale", 1.1, true}, {"Ricorrente", 1}}));
}

void AlarmsPage::onAnalytics(const AnalyticsResult& r) {
    const auto c = ctx_.app.config();
    const auto& t = Theme::get();
    const auto& a = r.alarms;
    const auto duration = [](const std::optional<double>& s) { return s ? timeutil::formatDuration(*s) : std::string("N/D"); };
    tiles_[0]->set(ui::number(a.total), "cause, più " + ui::number(a.consequences) + " conseguenze");
    tiles_[1]->set(std::to_string(a.active), "attivati nel periodo", a.active ? t.critical : t.good);
    tiles_[2]->set(std::to_string(a.acknowledged), "fra gli attivi");
    tiles_[3]->set(std::to_string(a.unacknowledged), "fra gli attivi", a.unacknowledged ? t.warning : t.good);
    tiles_[4]->set(a.resolved ? timeutil::formatDuration(a.meanResolutionS) : "N/D", "cause risolte");
    tiles_[5]->set(duration(a.reliability.mttrS()), "tempo medio di ripristino");
    tiles_[6]->set(duration(a.reliability.mtbfS()), "tempo operativo fra guasti");
    tiles_[7]->set(ui::number(a.stopsCaused), "catene con arresto macchina");

    showTopAlarms(*top_, r);
    showTopMachines(*machines_, r, *c);
    showSeverity(*severity_, r);
    showHeatmap(*heatmap_, r, *c);
    showAlarmTimeline(*timeline_, r, *c);
    showCategories(*categories_, r);
    showAlarmsByShift(*shifts_, r, *c);
    shifts_->setSelectedId(r.filter.shiftId);
    showAlarmsByHour(*hours_, r);
    showReliabilityTrend(*mttr_, r, *c, true);
    showReliabilityTrend(*mtbf_, r, *c, false);

    std::vector<ui::TableRow> rows;
    for (const auto& x : a.byCode)
        rows.push_back({0, {{std::to_string(x.code)}, {x.description}, {x.category}, {std::string(toString(x.severity)), t.severity(x.severity), true}, {std::to_string(x.count)},
                            {std::to_string(x.machines)}, {timeutil::formatDuration(x.meanDurationS)}, {timeutil::formatDuration(x.totalDurationS)},
                            {x.recurring ? "Sì" : "No", x.recurring ? t.warning : 0, x.recurring}}});
    table_->setRows(std::move(rows));
}

int AlarmsPage::layoutContent(int x, int y, int w, int) {
    y = grid(x, y, w, 84, 150, std::vector<Fl_Widget*>(tiles_.begin(), tiles_.end()));
    y = row(x, y, w, 330, {{card(top_), 1.3}, {card(machines_), 1.1}, {card(severity_), 1}});
    y = row(x, y, w, 340, {{card(heatmap_), 1}, {card(timeline_), 1}});
    y = row(x, y, w, 270, {{card(categories_), 1}, {card(shifts_), .7}, {card(hours_), 1.4}});
    y = row(x, y, w, 270, {{card(mttr_), 1}, {card(mtbf_), 1}});
    y = row(x, y, w, 38 + 30 + 10 * ui::CustomTable::kRowHeight + Theme::padding, {{tableCard_, 1}});
    table_->resize(tableCard_->contentX(), tableCard_->contentY(), tableCard_->contentW(), tableCard_->contentH());
    return y;
}

}  // namespace im::dashboard

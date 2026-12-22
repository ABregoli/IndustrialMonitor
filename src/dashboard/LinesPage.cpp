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

LineCard::LineCard(const LineConfig& config, std::function<void(int)> select) : CustomCard(0, 0, 100, 100, config.name), config_(config), select_(std::move(select)) {}

void LineCard::setLive(const PlantSnapshot& s, const AppConfig& c) {
    counts_ = {};
    machines_ = 0;
    for (const auto& m : s.machines)
        if (const auto* cfg = c.machine(m.machineId); cfg && cfg->lineId == config_.id) { ++counts_[static_cast<std::size_t>(m.status)]; ++machines_; }
    redraw();
}

void LineCard::setAnalytics(const AnalyticsResult& r, const AppConfig& c) {
    const auto it = r.byLine.find(config_.id);
    sums_ = it == r.byLine.end() ? OeeSums{} : it->second;
    const auto st = r.stopsByLine.find(config_.id);
    stops_ = st == r.stopsByLine.end() ? StopStat{} : st->second;
    level_ = Theme::get().level(oee::compute(sums_).oee, c.thresholdGood, c.thresholdWarning);
    selected_ = r.filter.lineId == config_.id;
    redraw();
}

int LineCard::handle(int event) {
    switch (event) {
        case FL_ENTER: fl_cursor(FL_CURSOR_HAND); return 1;
        case FL_LEAVE: fl_cursor(FL_CURSOR_DEFAULT); return 1;
        case FL_PUSH: return 1;
        case FL_RELEASE: if (Fl::event_inside(this)) select_(config_.id); return 1;
        default: return CustomCard::handle(event);
    }
}

void LineCard::drawContent() {
    const auto& t = Theme::get();
    if (selected_) {
        draw::panel(x(), y(), w(), h(), t.surfaceAlt, t.accent);
        draw::textIn(title_, contentX(), y() + 10, contentW(), 20, t.textPrimary, t.sizeTitle - 1, FL_ALIGN_LEFT, true);
    }
    draw::textIn(config_.description, contentX() + 80, y() + 10, contentW() - 80, 20, t.textMuted, t.sizeSmall, FL_ALIGN_RIGHT);
    const OeeValue v = oee::compute(sums_);
    const int left = contentX(), top = contentY();
    draw::textIn(ui::percent(v.oee), left, top, 130, 38, t.textPrimary, 30, FL_ALIGN_LEFT, true);
    draw::textIn("OEE aggregato", left + 2, top + 38, 130, 16, t.textMuted, t.sizeSmall, FL_ALIGN_LEFT);
    const int cx = left + 140, cw = contentW() - 140;
    const std::array<std::pair<const char*, std::optional<double>>, 3> parts{{{"Availability", v.availability}, {"Performance", v.performance}, {"Quality", v.quality}}};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const int py = top + 4 + static_cast<int>(i) * 18;
        draw::textIn(parts[i].first, cx, py, 84, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
        const int bx = cx + 88, bw = cw - 88 - 54;
        fl_color(t.grid);
        fl_rounded_rectf(bx, py + 6, bw, 5, 2);
        if (parts[i].second) { fl_color(t.accent); fl_rounded_rectf(bx, py + 6, std::max(4, static_cast<int>(bw * *parts[i].second)), 5, 2); }
        draw::textIn(ui::percent(parts[i].second), cx + cw - 50, py, 50, 16, t.textPrimary, t.sizeSmall, FL_ALIGN_RIGHT, true);
    }
    int px = left;
    const int sy = top + 66;
    for (int i = 0; i < kStatusCount; ++i) {
        const int n = counts_[static_cast<std::size_t>(i)];
        if (!n) continue;
        const std::string label = std::to_string(n) + " " + std::string(toString(static_cast<MachineStatus>(i)));
        const int pw = draw::width(label, t.sizeSmall - 1, true) + 26;
        if (px + pw > left + contentW()) break;
        px += ui::StatusIndicator::drawPill(px, sy, 20, label, t.status(static_cast<MachineStatus>(i))) + 6;
    }
    const std::array<std::pair<const char*, std::string>, 4> stats{{{"Prodotti", ui::number(sums_.total)}, {"Scarti", ui::number(sums_.scrap)}, {"Fermi", std::to_string(stops_.count)},
                                                                    {"Tempo fermo", timeutil::formatDuration(stops_.seconds)}}};
    const int column = contentW() / 4;
    for (std::size_t i = 0; i < stats.size(); ++i) {
        const int sx = left + static_cast<int>(i) * column;
        draw::textIn(stats[i].first, sx, sy + 30, column - 6, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        draw::textIn(stats[i].second, sx, sy + 45, column - 6, 20, t.textPrimary, t.sizeTitle, FL_ALIGN_LEFT, true);
    }
}

LinesPage::LinesPage(UiContext& ctx) : Page(ctx) {
    comparison_ = addChart<charts::BarChart>("Confronto OEE tra linee", Items::Lines, false, charts::BarChart::Orientation::Vertical);
    comparison_->setSortable(true);
    production_ = addChart<charts::BarChart>("Produzione per linea", Items::Lines, false, charts::BarChart::Orientation::Vertical);
    stops_ = addChart<charts::BarChart>("Tempo di fermo per linea", Items::Lines, false, charts::BarChart::Orientation::Horizontal);
    trend_ = addChart<charts::LineChart>("Andamento OEE della selezione", Items::None, true);
}

void LinesPage::rebuildCards() {
    const auto c = ctx_.app.config();
    if (c == config_) return;
    config_ = c;
    for (auto* card : cards_) { remove(card); Fl::delete_widget(card); }
    cards_.clear();
    for (const auto& l : c->lines) {
        cards_.push_back(new LineCard(l, [this](int id) { ctx_.filters.toggleLine(id); }));
        add(cards_.back());
    }
    relayout();
}

void LinesPage::onSnapshot(const PlantSnapshot& s) {
    rebuildCards();
    const auto c = ctx_.app.config();
    for (auto* card : cards_) card->setLive(s, *c);
}

void LinesPage::onAnalytics(const AnalyticsResult& r) {
    rebuildCards();
    const auto c = ctx_.app.config();
    for (auto* card : cards_) card->setAnalytics(r, *c);
    showOeeComparison(*comparison_, r, *c, GroupBy::Line);
    showLineProduction(*production_, r, *c);
    showStops(*stops_, r, *c, GroupBy::Line);
    showOeeTrend(*trend_, r, *c);
}

int LinesPage::layoutContent(int x, int y, int w, int) {
    y = grid(x, y, w, 186, 380, std::vector<Fl_Widget*>(cards_.begin(), cards_.end()));
    y = row(x, y, w, 310, {{card(comparison_), 1.2}, {card(production_), 1}, {card(stops_), 1}});
    return row(x, y, w, 320, {{card(trend_), 1}});
}

}  // namespace im::dashboard

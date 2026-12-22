#include "charts/TimelineChart.h"

#include <FL/fl_draw.H>

#include <algorithm>

#include "core/Time.h"

namespace im::charts {

void TimelineChart::setData(std::vector<TimelineRow> rows, std::vector<TimelineKind> kinds, Span time) {
    rows_ = std::move(rows);
    kinds_ = std::move(kinds);
    std::vector<Series> legend;  // le categorie usano la legenda comune
    for (const auto& k : kinds_) legend.push_back({k.name, k.name, k.color});
    model_.setSeries(std::move(legend));
    interaction_.setBounds(time, 60'000);
    redraw();
}

bool TimelineChart::shown(int kind) const {
    return static_cast<std::size_t>(kind) < model_.series().size() && model_.series()[static_cast<std::size_t>(kind)].visible;
}

void TimelineChart::layoutPlot(Rect a) {
    int labels = 0;
    for (const auto& r : rows_) labels = std::max(labels, textWidth(r.label));
    labels = std::min(labels, a.w / 4);
    plot_ = {a.x + labels + 10, a.y + 2, a.w - labels - 20, a.h - theme().textSize - 12};
}

int TimelineChart::rowAt(int my) const {
    const int r = (my - plot_.y) * static_cast<int>(rows_.size()) / std::max(1, plot_.h);
    return r >= 0 && r < static_cast<int>(rows_.size()) ? r : -1;
}

void TimelineChart::drawPlot() {
    const auto& t = theme();
    const Span view = interaction_.view();
    const int n = static_cast<int>(rows_.size());
    drawTimeAxis(view);
    for (int r = 0; r < n; ++r) {
        const auto& row = rows_[static_cast<std::size_t>(r)];
        const int top = plot_.y + plot_.h * r / n, height = plot_.y + plot_.h * (r + 1) / n - top;
        const bool selected = selectedId_ && row.id == selectedId_, dim = selectedId_ && !selected;
        const int bar = std::clamp(height * 6 / 10, 2, 22), by = top + (height - bar) / 2;
        fl_color(blend(t.grid, t.surface, 0.45));
        fl_rectf(plot_.x, by, plot_.w, bar);
        fl_push_clip(plot_.x, plot_.y, plot_.w, plot_.h);
        // I tratti che cadono sullo stesso pixel vengono disegnati una volta sola.
        int lastX = -1, lastKind = -1;
        for (const auto& s : row.segments) {
            if (s.start > view.max) break;
            if (s.end < view.min || !shown(s.kind)) continue;
            const int x0 = std::max(plot_.x, px(std::max(s.start, view.min))), x1 = std::max(x0 + 1, px(std::min(s.end, view.max)));
            if (x1 <= lastX && s.kind == lastKind) continue;
            const Color c = kinds_[static_cast<std::size_t>(s.kind)].color;
            fl_color(dim ? blend(c, t.surface, 0.4) : c);
            fl_rectf(x0, by, x1 - x0, bar);
            lastX = x1;
            lastKind = s.kind;
        }
        fl_pop_clip();
        if (plot_.h / std::max(1, static_cast<int>(rows_.size())) >= t.textSize) {
            const std::string label = fit(row.label, plot_.x - x() - 8);
            text(label, plot_.x - 8 - textWidth(label), top + height / 2 + t.textSize / 2 - 2, selected ? t.text : t.textSecondary);
        }
    }
    if (linked_ && *linked_ >= view.min && *linked_ <= view.max) {
        fl_color(t.textMuted);
        fl_line_style(FL_DOT, 1);
        fl_line(px(*linked_), plot_.y, px(*linked_), plot_.y + plot_.h);
        fl_line_style(0);
    }
}

std::optional<BaseChart::Tooltip> TimelineChart::hover(int mx, int my) {
    linked_ = primaryAt(mx, my);
    const int r = rowAt(my);
    if (r < 0) return std::nullopt;
    const auto& row = rows_[static_cast<std::size_t>(r)];
    const double slack = 2 * interaction_.view().length() / std::max(1, plot_.w);  // 2 px di tolleranza
    const TimelineSegment* best = nullptr;
    for (const auto& s : row.segments) {
        if (s.start > *linked_ + slack) break;
        if (s.end >= *linked_ - slack && shown(s.kind) && (!best || s.end - s.start < best->end - best->start)) best = &s;
    }
    Tooltip t{row.label, {{0, "Ora", timeutil::format(static_cast<TimeMs>(*linked_), "%d/%m %H:%M:%S")}}};
    if (best) {
        t.rows.push_back({kinds_[static_cast<std::size_t>(best->kind)].color, best->label, kinds_[static_cast<std::size_t>(best->kind)].name});
        t.rows.push_back({0, "Inizio", timeutil::format(static_cast<TimeMs>(best->start), "%d/%m %H:%M:%S")});
        t.rows.push_back({0, "Durata", timeutil::formatDuration((best->end - best->start) / 1000)});
    }
    return t;
}

void TimelineChart::click(int, int my) {
    if (const int r = rowAt(my); r >= 0 && onItemClicked) onItemClicked(rows_[static_cast<std::size_t>(r)].id);
}

void TimelineChart::setLinkedCursor(std::optional<double> t) {
    if (t != linked_) { linked_ = t; redraw(); }
}

void TimelineChart::writeCsv(CsvWriter& csv) const {
    csv.row({"Voce", "Tipo", "Descrizione", "Inizio", "Fine", "Durata (s)"});
    const Span view = interaction_.view();
    for (const auto& r : rows_)
        for (const auto& s : r.segments)
            if (shown(s.kind) && s.end >= view.min && s.start <= view.max)
                csv.row({r.label, kinds_[static_cast<std::size_t>(s.kind)].name, s.label, timeutil::format(static_cast<TimeMs>(s.start)),
                         timeutil::format(static_cast<TimeMs>(s.end)), csv.number((s.end - s.start) / 1000, 0)});
}

}  // namespace im::charts

#include "charts/LineChart.h"

#include <FL/fl_draw.H>

#include <algorithm>
#include <set>

#include "core/Time.h"

namespace im::charts {

void LineChart::setData(std::vector<Series> series, Span time, double pointInterval) {
    model_.setSeries(std::move(series));
    interaction_.setBounds(time, pointInterval * 3);
    redraw();
}

bool LineChart::empty() const {
    for (const auto& s : model_.series())
        for (const auto& p : s.points) if (!std::isnan(p.y)) return false;
    return true;
}

Span LineChart::valueSpan() const {
    if (interaction_.secondary()) return *interaction_.secondary();
    if (fixed_) return *fixed_;
    const Span y = model_.ySpan(interaction_.view());
    const double top = std::max(y.max, 1e-9);
    const double step = niceStep(top, 4);
    return {std::min(0.0, y.min), std::ceil(top * 1.02 / step) * step};
}

int LineChart::py(double v) const {
    return plot_.y + plot_.h - static_cast<int>(std::lround((v - valueRange_.min) / valueRange_.length() * plot_.h));
}

double LineChart::secondaryAt(int my) const {
    return valueRange_.min + (plot_.y + plot_.h - my) / static_cast<double>(std::max(1, plot_.h)) * valueRange_.length();
}

void LineChart::layoutPlot(Rect a) {
    valueRange_ = valueSpan();
    int labels = 0;
    for (double v : {valueRange_.min, valueRange_.max, (valueRange_.min + valueRange_.max) / 2}) labels = std::max(labels, textWidth(fmt(v)));
    const int left = std::max(30, labels + 10);
    plot_ = {a.x + left, a.y + 6, a.w - left - 10, a.h - 6 - theme().textSize - 12};
}

void LineChart::drawPlot() {
    const auto& t = theme();
    const double step = niceStep(valueRange_.length(), std::clamp(plot_.h / 45, 2, 8));
    drawTimeAxis(interaction_.view());
    for (double v = std::ceil(valueRange_.min / step - 1e-9) * step; v <= valueRange_.max + step * 1e-6; v += step) {
        const int y = py(v);
        fl_color(t.grid);
        fl_line(plot_.x, y, plot_.x + plot_.w, y);
        const std::string label = fmt(std::abs(v) < step * 1e-6 ? 0 : v);
        text(label, plot_.x - 8 - textWidth(label), y + t.textSize / 2 - 2, t.textSecondary);
    }
    fl_push_clip(plot_.x, plot_.y - 2, plot_.w, plot_.h + 3);
    const Span view = interaction_.view();
    const auto fx = [&](double x) { return plot_.x + (x - view.min) / view.length() * plot_.w; };
    const auto fy = [&](double v) { return plot_.y + plot_.h - (v - valueRange_.min) / valueRange_.length() * plot_.h; };
    for (int pass = 0; pass < 2; ++pass) {  // prima le aree, poi le linee
        for (const auto& s : model_.series()) {
            if (!s.visible || (pass == 0 && s.style != SeriesStyle::Area)) continue;
            const auto pts = DataModel::decimate(s.points, view, plot_.w);
            for (std::size_t i = 0; i < pts.size();) {
                if (std::isnan(pts[i].y)) { ++i; continue; }
                std::size_t j = i;
                while (j < pts.size() && !std::isnan(pts[j].y)) ++j;
                if (pass == 0) {
                    fl_color(blend(s.color, t.surface, 0.16));
                    fl_begin_complex_polygon();
                    fl_vertex(fx(pts[i].x), fy(valueRange_.min));
                    for (std::size_t k = i; k < j; ++k) fl_vertex(fx(pts[k].x), fy(pts[k].y));
                    fl_vertex(fx(pts[j - 1].x), fy(valueRange_.min));
                    fl_end_complex_polygon();
                } else {
                    fl_color(s.color);
                    if (j - i == 1) {
                        fl_begin_polygon(); fl_circle(fx(pts[i].x), fy(pts[i].y), 3); fl_end_polygon();
                    } else {
                        fl_line_style((s.style == SeriesStyle::Dashed ? FL_DASH : FL_SOLID) | FL_JOIN_ROUND, 2);
                        fl_begin_line();
                        for (std::size_t k = i; k < j; ++k) fl_vertex(fx(pts[k].x), fy(pts[k].y));
                        fl_end_line();
                        fl_line_style(0);
                    }
                }
                i = j;
            }
        }
    }
    const auto cursor = cursor_ ? cursor_ : linked_;
    if (cursor && *cursor >= view.min && *cursor <= view.max) {
        const int cx = px(*cursor);
        fl_color(t.textMuted);
        fl_line_style(FL_DOT, 1);
        fl_line(cx, plot_.y, cx, plot_.y + plot_.h);
        fl_line_style(0);
        for (const auto& s : model_.series()) {
            if (!s.visible) continue;
            const auto it = std::find_if(s.points.begin(), s.points.end(), [&](const Point& p) { return p.x == *cursor; });
            if (it == s.points.end() || std::isnan(it->y)) continue;
            fl_color(t.surface);
            fl_begin_polygon(); fl_circle(fx(it->x), fy(it->y), 6); fl_end_polygon();
            fl_color(s.color);
            fl_begin_polygon(); fl_circle(fx(it->x), fy(it->y), 4); fl_end_polygon();
        }
    }
    fl_pop_clip();
}

std::optional<BaseChart::Tooltip> LineChart::hover(int mx, int my) {
    const double x = primaryAt(mx, my);
    double best = 0, distance = std::numeric_limits<double>::max();
    for (const auto& s : model_.series()) {
        if (!s.visible || s.points.empty()) continue;
        auto it = std::lower_bound(s.points.begin(), s.points.end(), x, [](const Point& p, double v) { return p.x < v; });
        for (int k = 0; k < 2; ++k) {
            if (it != s.points.end() && std::abs(it->x - x) < distance) { distance = std::abs(it->x - x); best = it->x; }
            if (it == s.points.begin()) break;
            --it;
        }
    }
    if (distance == std::numeric_limits<double>::max()) return std::nullopt;
    cursor_ = best;
    Tooltip t;
    t.header = timeutil::format(static_cast<TimeMs>(best), "%d/%m/%Y %H:%M");
    for (const auto& s : model_.series()) {
        if (!s.visible) continue;
        const auto it = std::lower_bound(s.points.begin(), s.points.end(), best, [](const Point& p, double v) { return p.x < v; });
        if (it != s.points.end() && it->x == best) t.rows.push_back({s.color, s.name, std::isnan(it->y) ? "N/D" : fmt(it->y)});
    }
    return t;
}

void LineChart::setLinkedCursor(std::optional<double> t) {
    // Aggancia il mirino al campione precedente, come nel grafico di origine.
    std::optional<double> snapped;
    if (t) {
        double distance = std::numeric_limits<double>::max();
        for (const auto& s : model_.series())
            for (const auto& p : s.points) if (std::abs(p.x - *t) < distance) { distance = std::abs(p.x - *t); snapped = p.x; }
    }
    if (snapped != linked_) { linked_ = snapped; redraw(); }
}

void LineChart::writeCsv(CsvWriter& csv) const {
    std::vector<std::string> head{"Data e ora"};
    std::set<double> times;
    std::vector<const Series*> shown;
    for (const auto& s : model_.series()) {
        if (!s.visible) continue;
        shown.push_back(&s);
        head.push_back(s.name);
        for (const auto& p : s.points) times.insert(p.x);
    }
    csv.row(head);
    const Span view = interaction_.view();
    for (double x : times) {
        if (x < view.min || x > view.max) continue;
        std::vector<std::string> row{timeutil::format(static_cast<TimeMs>(x))};
        for (const auto* s : shown) {
            const auto it = std::lower_bound(s->points.begin(), s->points.end(), x, [](const Point& p, double v) { return p.x < v; });
            row.push_back(it != s->points.end() && it->x == x ? csv.number(it->y, 4) : "");
        }
        csv.row(row);
    }
}

}  // namespace im::charts

#include "charts/PieChart.h"

#include <FL/fl_draw.H>

#include <algorithm>
#include <numbers>

namespace im::charts {

void PieChart::setData(std::vector<Slice> slices, std::string centerLabel) {
    if (visible_.size() != slices.size()) visible_.assign(slices.size(), true);
    slices_ = std::move(slices);
    centerLabel_ = std::move(centerLabel);
    redraw();
}

double PieChart::total() const {
    double t = 0;
    for (std::size_t i = 0; i < slices_.size(); ++i) if (visible_[i]) t += slices_[i].value;
    return t;
}

bool PieChart::empty() const { return std::all_of(slices_.begin(), slices_.end(), [](const auto& s) { return s.value <= 0; }); }

void PieChart::layoutPlot(Rect a) {
    plot_ = {a.x, a.y, a.w, a.h - 2};
    int legend = 0;
    for (const auto& s : slices_) legend = std::max(legend, textWidth(s.label) + 110 + textWidth(fmt(s.value)));
    const int d = std::max(40, std::min({plot_.h - 8, plot_.w - std::min(legend, plot_.w * 55 / 100) - 16, 260}));
    ring_ = {plot_.x + 4, plot_.y + (plot_.h - d) / 2, d, d};
}

void PieChart::drawPlot() {
    const auto& t = theme();
    const double sum = total();
    double angle = 90;
    for (std::size_t i = 0; i < slices_.size(); ++i) {
        if (!visible_[i] || slices_[i].value <= 0 || sum <= 0) continue;
        const double sweep = slices_[i].value / sum * 360.0;
        const bool dim = selectedId_ && slices_[i].id != selectedId_;
        const int grow = static_cast<int>(i) == hot_ ? 3 : 0;
        fl_color(dim ? blend(slices_[i].color, t.surface, 0.4) : slices_[i].color);
        fl_pie(ring_.x - grow, ring_.y - grow, ring_.w + 2 * grow, ring_.h + 2 * grow, angle - sweep, angle);
        if (sweep < 359.9) {  // separatore di 2 px fra spicchi adiacenti
            const double cx = ring_.x + ring_.w / 2.0, cy = ring_.y + ring_.h / 2.0, r = ring_.w / 2.0 + 5;
            fl_color(t.surface);
            fl_line_style(FL_SOLID, 2);
            for (double a : {angle, angle - sweep}) {
                const double rad = a * std::numbers::pi / 180;
                fl_line(static_cast<int>(cx), static_cast<int>(cy), static_cast<int>(cx + r * std::cos(rad)), static_cast<int>(cy - r * std::sin(rad)));
            }
            fl_line_style(0);
        }
        angle -= sweep;
    }
    const int hole = ring_.w * 62 / 100;
    fl_color(t.surface);
    fl_pie(ring_.x + (ring_.w - hole) / 2, ring_.y + (ring_.h - hole) / 2, hole, hole, 0, 360);
    const std::string value = fmt(sum);
    const int big = std::clamp(ring_.w / 7, 14, 26);
    text(value, ring_.x + (ring_.w - textWidth(value, big, true)) / 2, ring_.y + ring_.h / 2 + big / 4, t.text, big, true);
    const std::string label = fit(centerLabel_, hole - 8);
    text(label, ring_.x + (ring_.w - textWidth(label)) / 2, ring_.y + ring_.h / 2 + big / 4 + t.textSize + 4, t.textMuted);

    rows_.clear();
    const int line = std::min(26, plot_.h / std::max(1, static_cast<int>(slices_.size())));
    const int lx = ring_.x + ring_.w + 24, right = plot_.x + plot_.w - 6;
    int ly = plot_.y + (plot_.h - line * static_cast<int>(slices_.size())) / 2;
    for (std::size_t i = 0; i < slices_.size(); ++i) {
        const auto& s = slices_[i];
        const Rect row{lx - 6, ly, right - lx + 12, line};
        if (static_cast<int>(i) == hot_ || (selectedId_ && s.id == selectedId_)) { fl_color(blend(t.selection, t.surface, 0.7)); fl_rounded_rectf(row.x, row.y, row.w, row.h, 4); }
        fl_color(visible_[i] ? s.color : t.textMuted);
        if (visible_[i]) fl_rounded_rectf(lx, ly + line / 2 - 5, 10, 10, 2); else fl_rect(lx, ly + line / 2 - 5, 10, 10);
        const std::string pct = visible_[i] && sum > 0 ? formatNumber(s.value / sum * 100, 1) + "%" : "-";
        const int base = ly + line / 2 + t.textSize / 2 - 2;
        text(pct, right - textWidth(pct), base, t.textMuted);
        const std::string v = fmt(s.value);
        const int valueRight = right - 52;
        text(v, valueRight - textWidth(v, 0, true), base, visible_[i] ? t.text : t.textMuted, 0, true);
        text(fit(s.label, valueRight - textWidth(v, 0, true) - lx - 24), lx + 17, base, visible_[i] ? t.textSecondary : t.textMuted);
        rows_.push_back(row);
        ly += line;
    }
}

int PieChart::sliceAt(int mx, int my) const {
    const double dx = mx - (ring_.x + ring_.w / 2.0), dy = (ring_.y + ring_.h / 2.0) - my;
    const double r = std::hypot(dx, dy), sum = total();
    if (r > ring_.w / 2.0 + 3 || r < ring_.w * 0.31 || sum <= 0) return -1;
    double a = 90 - std::atan2(dy, dx) * 180 / std::numbers::pi;  // senso orario da ore 12
    if (a < 0) a += 360;
    double at = 0;
    for (std::size_t i = 0; i < slices_.size(); ++i) {
        if (!visible_[i]) continue;
        at += slices_[i].value / sum * 360;
        if (a < at) return static_cast<int>(i);
    }
    return -1;
}

int PieChart::legendAt(int mx, int my) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) if (rows_[i].contains(mx, my)) return static_cast<int>(i);
    return -1;
}

std::optional<BaseChart::Tooltip> PieChart::hover(int mx, int my) {
    const int slice = sliceAt(mx, my), before = hot_;
    hot_ = slice >= 0 ? slice : legendAt(mx, my);
    if (hot_ != before) redraw();
    if (slice < 0) return std::nullopt;
    const auto& s = slices_[static_cast<std::size_t>(slice)];
    return Tooltip{s.label, {{s.color, "Valore", fmt(s.value)}, {0, "Quota", formatNumber(s.value / total() * 100, 1) + "%"}}};
}

void PieChart::click(int mx, int my) {
    if (const int s = sliceAt(mx, my); s >= 0) {
        if (onItemClicked) onItemClicked(slices_[static_cast<std::size_t>(s)].id);
    } else if (const int l = legendAt(mx, my); l >= 0) {
        visible_[static_cast<std::size_t>(l)] = !visible_[static_cast<std::size_t>(l)];
        if (std::none_of(visible_.begin(), visible_.end(), [](bool v) { return v; })) visible_.assign(visible_.size(), true);
        redraw();
    }
}

void PieChart::writeCsv(CsvWriter& csv) const {
    csv.row({"Voce", "Valore", "Quota %"});
    const double sum = total();
    for (std::size_t i = 0; i < slices_.size(); ++i)
        if (visible_[i]) csv.row({slices_[i].label, csv.number(slices_[i].value, 2), csv.number(sum > 0 ? slices_[i].value / sum * 100 : 0, 2)});
}

}  // namespace im::charts

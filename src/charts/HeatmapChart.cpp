#include "charts/HeatmapChart.h"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>

namespace im::charts {

void HeatmapChart::setData(std::vector<HeatmapRow> rows, std::vector<std::string> columns, std::string valueName) {
    rows_ = std::move(rows);
    columns_ = std::move(columns);
    valueName_ = std::move(valueName);
    max_ = 1;
    for (const auto& r : rows_) for (double v : r.values) max_ = std::max(max_, v);
    redraw();
}

bool HeatmapChart::empty() const {
    for (const auto& r : rows_) for (double v : r.values) if (v > 0) return false;
    return true;
}

// Scala a tinta unica: dal colore di fondo (zero) al blu piu' chiaro (massimo).
Color HeatmapChart::ramp(double v) const {
    if (v <= 0) return blend(theme().grid, theme().surface, 0.45);
    const double f = std::sqrt(v / max_);  // la radice distingue meglio i conteggi bassi
    static const Color low = fl_rgb_color(0x12, 0x3a, 0x70), mid = fl_rgb_color(0x33, 0x8c, 0xed), high = fl_rgb_color(0xcc, 0xe3, 0xfd);
    return f < 0.6 ? blend(mid, low, f / 0.6) : blend(high, mid, (f - 0.6) / 0.4);
}

void HeatmapChart::layoutPlot(Rect a) {
    int labels = 0;
    for (const auto& r : rows_) labels = std::max(labels, textWidth(r.label));
    labels = std::min(labels, a.w / 4);
    plot_ = {a.x + labels + 10, a.y + 2, a.w - labels - 12, a.h - theme().textSize * 2 - 26};
    plot_.h = std::min(plot_.h, 64 * std::max(1, static_cast<int>(rows_.size())));
}

void HeatmapChart::drawPlot() {
    const auto& t = theme();
    const int n = static_cast<int>(columns_.size()), m = static_cast<int>(rows_.size());
    if (!n || !m) return;
    const auto cx = [&](int c) { return plot_.x + plot_.w * c / n; };
    const auto cy = [&](int r) { return plot_.y + plot_.h * r / m; };
    for (int r = 0; r < m; ++r) {
        const auto& row = rows_[static_cast<std::size_t>(r)];
        const bool selected = selectedId_ && row.id == selectedId_, dim = selectedId_ && !selected;
        const int hh = cy(r + 1) - cy(r);
        for (int c = 0; c < n && c < static_cast<int>(row.values.size()); ++c) {
            const Color color = ramp(row.values[static_cast<std::size_t>(c)]);
            fl_color(dim ? blend(color, t.surface, 0.4) : color);
            fl_rectf(cx(c) + 1, cy(r) + 1, std::max(1, cx(c + 1) - cx(c) - 2), std::max(1, hh - 2));
        }
        if (hh >= t.textSize) {
            const std::string label = fit(row.label, plot_.x - x() - 8);
            text(label, plot_.x - 8 - textWidth(label), cy(r) + hh / 2 + t.textSize / 2 - 2, selected ? t.text : t.textSecondary);
        }
    }
    if (hotRow_ >= 0 && hotRow_ < m && hotColumn_ < n) {
        fl_color(t.text);
        fl_rect(cx(hotColumn_), cy(hotRow_), cx(hotColumn_ + 1) - cx(hotColumn_), cy(hotRow_ + 1) - cy(hotRow_));
    }
    const int every = std::max(1, (textWidth("00") + 14) * n / std::max(1, plot_.w) + 1);
    for (int c = 0; c < n; c += every) {
        const auto& s = columns_[static_cast<std::size_t>(c)];
        text(s, (cx(c) + cx(c + 1) - textWidth(s)) / 2, plot_.y + plot_.h + t.textSize + 3, t.textSecondary);
    }
    // Scala cromatica.
    const int ly = plot_.y + plot_.h + t.textSize + 14, lw = std::min(160, plot_.w / 3), lx = plot_.x + plot_.w - lw - textWidth(formatNumber(max_)) - 6;
    for (int i = 0; i < lw; ++i) { fl_color(ramp(max_ * i / lw)); fl_yxline(lx + i, ly, ly + 8); }
    text("0", lx - 12, ly + 9, t.textMuted);
    text(formatNumber(max_), lx + lw + 5, ly + 9, t.textMuted);
    text(valueName_, lx - 20 - textWidth(valueName_), ly + 9, t.textMuted);
}

bool HeatmapChart::locate(int mx, int my, int& r, int& c) const {
    if (!plot_.contains(mx, my) || rows_.empty() || columns_.empty()) return false;
    c = (mx - plot_.x) * static_cast<int>(columns_.size()) / plot_.w;
    r = (my - plot_.y) * static_cast<int>(rows_.size()) / plot_.h;
    return true;
}

std::optional<BaseChart::Tooltip> HeatmapChart::hover(int mx, int my) {
    if (!locate(mx, my, hotRow_, hotColumn_)) return std::nullopt;
    const auto& row = rows_[static_cast<std::size_t>(hotRow_)];
    const double v = static_cast<std::size_t>(hotColumn_) < row.values.size() ? row.values[static_cast<std::size_t>(hotColumn_)] : 0;
    return Tooltip{row.label, {{0, "Ora", columns_[static_cast<std::size_t>(hotColumn_)] + ":00"}, {ramp(v), valueName_, formatNumber(v)}}};
}

void HeatmapChart::click(int mx, int my) {
    int r = 0, c = 0;
    if (locate(mx, my, r, c) && onItemClicked) onItemClicked(rows_[static_cast<std::size_t>(r)].id);
}

void HeatmapChart::writeCsv(CsvWriter& csv) const {
    std::vector<std::string> head{"Voce"};
    head.insert(head.end(), columns_.begin(), columns_.end());
    csv.row(head);
    for (const auto& r : rows_) {
        std::vector<std::string> row{r.label};
        for (double v : r.values) row.push_back(csv.number(v, 0));
        csv.row(row);
    }
}

}  // namespace im::charts

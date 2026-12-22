#include "charts/BarChart.h"

#include <FL/fl_draw.H>

#include <algorithm>

namespace im::charts {

BarChart::BarChart(int x, int y, int w, int h, std::string title, Orientation o) : BaseChart(x, y, w, h, std::move(title)), orientation_(o) {}

void BarChart::setData(std::vector<Category> categories, std::vector<Series> series) {
    model_.setCategories(std::move(categories));
    model_.setSeries(std::move(series));
    interaction_.setBounds({0, std::max(1.0, static_cast<double>(model_.categories().size()))}, 2);
    updateOrder();
    redraw();
}

bool BarChart::empty() const {
    for (const auto& s : model_.series()) for (double v : s.values) if (!std::isnan(v) && v != 0) return false;
    return true;
}

double BarChart::value(std::size_t s, int c) const {
    const auto& v = model_.series()[s].values;
    return static_cast<std::size_t>(c) < v.size() ? v[static_cast<std::size_t>(c)] : kNoValue;
}

void BarChart::updateOrder() {
    order_ = sort_ == 0 ? model_.order(-1, false) : model_.order((sort_ - 1) / 2, sort_ % 2 == 0);
}

void BarChart::cycleSort() {
    sort_ = (sort_ + 1) % (static_cast<int>(model_.series().size()) * 2 + 1);
    updateOrder();
}

std::string BarChart::sortHint() const {
    if (sort_ == 0) return "Ordine naturale. Clic per cambiare ordinamento";
    const auto i = static_cast<std::size_t>((sort_ - 1) / 2);
    if (i >= model_.series().size()) return {};
    return "Ordinato per " + model_.series()[i].name + (sort_ % 2 ? " crescente" : " decrescente") + ". Clic per cambiare";
}

double BarChart::maximum() const {
    if (fixedMax_) return *fixedMax_;
    double m = 0;
    for (std::size_t c = 0; c < model_.categories().size(); ++c) {
        double sum = 0;
        for (std::size_t s = 0; s < model_.series().size(); ++s) {
            const double v = value(s, static_cast<int>(c));
            if (!model_.series()[s].visible || std::isnan(v)) continue;
            sum = stacked_ ? sum + v : v;
            m = std::max(m, sum);
        }
    }
    if (m <= 0) return 1;
    const double step = niceStep(m, 4);
    return std::ceil(m / step) * step;
}

void BarChart::layoutPlot(Rect a) {
    if (horizontal()) {
        int labels = 0;
        for (const auto& c : model_.categories()) labels = std::max(labels, textWidth(c.label));
        labels = std::min(labels, a.w * 45 / 100);
        plot_ = {a.x + labels + 10, a.y + 2, a.w - labels - 10 - textWidth(fmt(maximum())) - 14, a.h - 6};
    } else {
        const int left = std::max(30, textWidth(fmt(maximum())) + 10);
        plot_ = {a.x + left, a.y + 6, a.w - left - 6, a.h - 6 - theme().textSize - 14};
    }
}

double BarChart::primaryAt(int mx, int my) const {
    if (!horizontal()) return BaseChart::primaryAt(mx, my);
    const Span v = interaction_.view();
    return v.min + (my - plot_.y) / static_cast<double>(std::max(1, plot_.h)) * v.length();
}

Rect BarChart::selectionRect(int x0, int y0, int x1, int y1) const {
    if (!horizontal()) return BaseChart::selectionRect(x0, y0, x1, y1);
    const int t = std::clamp(std::min(y0, y1), plot_.y, plot_.y + plot_.h), b = std::clamp(std::max(y0, y1), plot_.y, plot_.y + plot_.h);
    return {plot_.x, t, plot_.w, b - t};
}

int BarChart::categoryAt(int mx, int my) const {
    const int i = static_cast<int>(std::floor(primaryAt(mx, my)));
    return i >= 0 && i < static_cast<int>(order_.size()) ? i : -1;
}

void BarChart::drawPlot() {
    const auto& t = theme();
    const Span view = interaction_.view();
    const double max = maximum();
    const int length = horizontal() ? plot_.w : plot_.h;
    const double slot = (horizontal() ? plot_.h : plot_.w) / view.length();
    const auto along = [&](double v) { return static_cast<int>(std::lround(std::clamp(v / max, 0.0, 1.0) * length)); };

    if (!horizontal()) {
        const double step = niceStep(max, std::clamp(plot_.h / 45, 2, 6));
        for (double v = 0; v <= max + step * 1e-6; v += step) {
            const int y = plot_.y + plot_.h - along(v);
            fl_color(t.grid);
            fl_line(plot_.x, y, plot_.x + plot_.w, y);
            const std::string label = fmt(v);
            text(label, plot_.x - 8 - textWidth(label), y + t.textSize / 2 - 2, t.textSecondary);
        }
    }
    std::vector<std::size_t> shown;
    for (std::size_t s = 0; s < model_.series().size(); ++s) if (model_.series()[s].visible) shown.push_back(s);
    const int groups = stacked_ ? 1 : static_cast<int>(shown.size());

    for (int i = static_cast<int>(std::floor(view.min)); i < static_cast<int>(std::ceil(view.max)) && i < static_cast<int>(order_.size()); ++i) {
        if (i < 0) continue;
        const int index = order_[static_cast<std::size_t>(i)];
        const Category& c = model_.categories()[static_cast<std::size_t>(index)];
        const int origin = (horizontal() ? plot_.y : plot_.x) + static_cast<int>(std::lround((i - view.min) * slot));
        const int size = std::max(1, static_cast<int>(slot));
        const bool selected = selectedId_ && c.id == selectedId_;
        const bool dimmed = selectedId_ && !selected;
        fl_push_clip(horizontal() ? x() : plot_.x, horizontal() ? plot_.y : plot_.y - 4, horizontal() ? w() : plot_.w, horizontal() ? plot_.h : plot_.h + 40);
        if (selected || i == hot_) {
            fl_color(blend(t.selection, t.surface, selected ? 1.0 : 0.5));
            if (horizontal()) fl_rectf(x(), origin, w(), size); else fl_rectf(origin, plot_.y, size, plot_.h);
        }
        const int gap = groups > 1 ? 2 : 0;
        const int available = std::max(groups, static_cast<int>(size * (groups > 1 ? 0.78 : 0.62)));
        const int thickness = std::clamp((available - gap * (groups - 1)) / groups, 1, 26);
        const int block = thickness * groups + gap * (groups - 1);
        int start = origin + (size - block) / 2, base = 0;
        double total = 0;
        for (std::size_t k = 0; k < shown.size(); ++k) {
            const auto& s = model_.series()[shown[k]];
            const double v = value(shown[k], index);
            if (std::isnan(v)) { if (!stacked_) start += thickness + gap; continue; }
            const Color color = c.color ? c.color : s.color;
            const int len = along(v);
            fl_color(dimmed ? blend(color, t.surface, 0.4) : color);
            if (len > 0) {
                const int r = std::min({3, thickness / 2, len / 2});
                if (horizontal()) fl_rounded_rectf(plot_.x + base, start, len, thickness, r);
                else fl_rounded_rectf(start, plot_.y + plot_.h - base - len, thickness, len, r);
            }
            if (shown[k] == 0 && !std::isnan(c.target)) {
                const int at = along(c.target);
                fl_color(t.text);
                if (horizontal()) fl_rectf(plot_.x + at - 1, start - 2, 2, thickness + 4);
                else fl_rectf(start - 2, plot_.y + plot_.h - at - 1, thickness + 4, 2);
            }
            total += v;
            if (stacked_) base += len + (len ? 2 : 0); else start += thickness + gap;
        }
        const double first = shown.empty() ? kNoValue : value(0, index);
        const bool under = !std::isnan(c.target) && !std::isnan(first) && first < c.target;
        const Color ink = under ? t.critical : selected ? t.text : t.textSecondary;
        const std::string mark = under ? "▼ " : "";
        if (horizontal()) {
            if (size >= t.textSize) {
                const std::string label = fit(mark + c.label, plot_.x - x() - 8);
                text(label, plot_.x - 8 - textWidth(label), origin + size / 2 + t.textSize / 2 - 2, ink);
                if (shown.size() == 1 || stacked_) text(fmt(total), plot_.x + std::max(base, along(total)) + 6, origin + size / 2 + t.textSize / 2 - 2, t.text);
            }
        } else {
            const std::string label = fit(mark + c.label, size - 2);
            text(label, origin + (size - textWidth(label)) / 2, plot_.y + plot_.h + t.textSize + 5, ink);
        }
        fl_pop_clip();
    }
}

std::optional<BaseChart::Tooltip> BarChart::hover(int mx, int my) {
    hot_ = categoryAt(mx, my);
    if (hot_ < 0) return std::nullopt;
    const int index = order_[static_cast<std::size_t>(hot_)];
    const auto& c = model_.categories()[static_cast<std::size_t>(index)];
    Tooltip t;
    t.header = c.label;
    for (std::size_t s = 0; s < model_.series().size(); ++s)
        if (model_.series()[s].visible) t.rows.push_back({c.color ? c.color : model_.series()[s].color, model_.series()[s].name, fmt(value(s, index))});
    if (!std::isnan(c.target)) t.rows.push_back({0, "Target " + model_.series()[0].name, fmt(c.target)});
    return t;
}

void BarChart::click(int mx, int my) {
    const int i = categoryAt(mx, my);
    if (i >= 0 && onItemClicked) onItemClicked(model_.categories()[static_cast<std::size_t>(order_[static_cast<std::size_t>(i)])].id);
}

void BarChart::writeCsv(CsvWriter& csv) const {
    std::vector<std::string> head{"Voce"};
    for (const auto& s : model_.series()) if (s.visible) head.push_back(s.name);
    const bool targets = std::any_of(model_.categories().begin(), model_.categories().end(), [](const auto& c) { return !std::isnan(c.target); });
    if (targets) head.push_back("Target");
    csv.row(head);
    for (int i : order_) {
        const auto& c = model_.categories()[static_cast<std::size_t>(i)];
        std::vector<std::string> row{c.label};
        for (std::size_t s = 0; s < model_.series().size(); ++s) if (model_.series()[s].visible) row.push_back(csv.number(value(s, i), 4));
        if (targets) row.push_back(csv.number(c.target, 4));
        csv.row(row);
    }
}

}  // namespace im::charts

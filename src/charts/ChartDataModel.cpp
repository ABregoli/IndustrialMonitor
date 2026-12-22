#include "charts/ChartDataModel.h"

#include <algorithm>
#include <map>
#include <numeric>

namespace im::charts {

void DataModel::setSeries(std::vector<Series> series) {
    std::map<std::string, bool> visible;
    for (const auto& s : series_) visible[s.id] = s.visible;
    for (auto& s : series)
        if (const auto it = visible.find(s.id); it != visible.end()) s.visible = it->second;
    series_ = std::move(series);
    if (!series_.empty() && visibleCount() == 0) for (auto& s : series_) s.visible = true;
}

void DataModel::toggle(std::size_t i) {
    if (i >= series_.size()) return;
    series_[i].visible = !series_[i].visible;
    if (visibleCount() == 0) for (auto& s : series_) s.visible = true;  // mai un grafico vuoto
}

int DataModel::visibleCount() const {
    return static_cast<int>(std::count_if(series_.begin(), series_.end(), [](const auto& s) { return s.visible; }));
}

Span DataModel::xSpan() const {
    Span r{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
    for (const auto& s : series_) {
        if (s.points.empty()) continue;
        r.min = std::min(r.min, s.points.front().x);
        r.max = std::max(r.max, s.points.back().x);
    }
    return r.min > r.max ? Span{0, 1} : r;
}

Span DataModel::ySpan(Span x) const {
    Span r{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
    for (const auto& s : series_) {
        if (!s.visible) continue;
        for (const auto& p : s.points) {
            if (p.x < x.min || p.x > x.max || std::isnan(p.y)) continue;
            r.min = std::min(r.min, p.y);
            r.max = std::max(r.max, p.y);
        }
    }
    return r.min > r.max ? Span{0, 1} : r;
}

std::vector<int> DataModel::order(int series, bool descending) const {
    std::vector<int> idx(categories_.size());
    std::iota(idx.begin(), idx.end(), 0);
    if (series < 0 || series >= static_cast<int>(series_.size())) return idx;
    const auto& v = series_[static_cast<std::size_t>(series)].values;
    const auto value = [&](int i) {
        const double x = static_cast<std::size_t>(i) < v.size() ? v[static_cast<std::size_t>(i)] : kNoValue;
        return std::isnan(x) ? (descending ? -1e300 : 1e300) : x;  // i valori assenti vanno in fondo
    };
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return descending ? value(a) > value(b) : value(a) < value(b); });
    return idx;
}

std::vector<Point> DataModel::decimate(const std::vector<Point>& points, Span x, int columns) {
    const auto cmp = [](const Point& p, double v) { return p.x < v; };
    auto first = std::lower_bound(points.begin(), points.end(), x.min, cmp);
    auto last = std::lower_bound(first, points.end(), x.max, cmp);
    // Un punto oltre ogni bordo, perche' la linea prosegua fino al margine.
    if (first != points.begin()) --first;
    if (last != points.end()) ++last;
    if (last - first <= 2LL * columns || columns <= 0 || x.length() <= 0) return {first, last};

    std::vector<Point> out;
    out.reserve(static_cast<std::size_t>(columns) * 2 + 4);
    const double width = x.length() / columns;
    for (auto it = first; it != last;) {
        const double column = std::floor((it->x - x.min) / width);
        auto lo = it, hi = it;
        bool gap = false;
        for (; it != last && std::floor((it->x - x.min) / width) == column; ++it) {
            if (std::isnan(it->y)) { gap = true; continue; }
            if (std::isnan(lo->y) || it->y < lo->y) lo = it;
            if (std::isnan(hi->y) || it->y > hi->y) hi = it;
        }
        if (std::isnan(lo->y)) { out.push_back(*lo); continue; }
        out.push_back(lo <= hi ? *lo : *hi);
        if (lo != hi) out.push_back(lo <= hi ? *hi : *lo);
        if (gap) out.push_back({out.back().x, kNoValue});
    }
    return out;
}

double niceStep(double range, int ticks) {
    if (!(range > 0) || ticks < 1) return 1;
    const double raw = range / ticks, mag = std::pow(10.0, std::floor(std::log10(raw)));
    const double n = raw / mag;
    return (n <= 1 ? 1 : n <= 2 ? 2 : n <= 5 ? 5 : 10) * mag;
}

}  // namespace im::charts

#include "charts/ChartInteraction.h"

#include <algorithm>

namespace im::charts {

void Interaction::setBounds(Span b, double minLength) {
    if (b.length() <= 0) b.max = b.min + 1;
    bounds_ = b;
    minLength_ = std::min(minLength, b.length());
    if (view_) apply(*view_);  // lo zoom dell'utente sopravvive agli aggiornamenti
}

void Interaction::apply(Span s) {
    if (s.max < s.min) std::swap(s.min, s.max);
    double length = std::clamp(s.length(), minLength_, bounds_.length());
    if (length >= bounds_.length() * 0.999) { view_.reset(); return; }
    double min = s.min + (s.length() - length) / 2;
    min = std::clamp(min, bounds_.min, bounds_.max - length);
    view_ = Span{min, min + length};
}

void Interaction::zoomAt(double anchor, double factor) {
    const Span v = view();
    const double length = std::clamp(v.length() * factor, minLength_, bounds_.length());
    const double ratio = std::clamp((anchor - v.min) / v.length(), 0.0, 1.0);
    const double min = anchor - ratio * length;
    apply({min, min + length});
}

void Interaction::zoomTo(Span primary, std::optional<Span> secondary) {
    apply(primary);
    if (secondary && secondary->length() > 0) secondary_ = secondary;
}

void Interaction::panFrom(Span start, double delta) {
    if (view_) apply({start.min + delta, start.max + delta});
}

void Interaction::reset() {
    view_.reset();
    secondary_.reset();
}

}  // namespace im::charts

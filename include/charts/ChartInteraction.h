#pragma once
#include <optional>

#include "charts/ChartDataModel.h"

namespace im::charts {

enum class DragMode { Pan, ZoomRect, SelectInterval };

// Stato di navigazione di un grafico: finestra visibile, zoom, pan. Non dipende
// da FLTK, quindi e' verificabile con test unitari. L'asse primario e' quello
// del tempo o delle categorie, il secondario quello dei valori.
class Interaction {
public:
    void setBounds(Span primary, double minLength);
    Span bounds() const { return bounds_; }
    Span view() const { return view_.value_or(bounds_); }
    std::optional<Span> secondary() const { return secondary_; }
    bool zoomed() const { return view_.has_value() || secondary_.has_value(); }

    // factor < 1 ingrandisce mantenendo fermo il punto `anchor`.
    void zoomAt(double anchor, double factor);
    void zoomTo(Span primary, std::optional<Span> secondary = std::nullopt);
    void panFrom(Span start, double delta);
    void reset();

private:
    void apply(Span s);
    Span bounds_{0, 1};
    double minLength_ = 1e-9;
    std::optional<Span> view_;
    std::optional<Span> secondary_;
};

}  // namespace im::charts

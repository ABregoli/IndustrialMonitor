#pragma once
#include <functional>
#include <vector>

#include "charts/BaseChart.h"
#include "charts/ChartFilterManager.h"

namespace im::charts {

// Punto di accesso al modulo: registra i grafici e li collega fra loro
// (mirino sincronizzato, selezione di intervalli, evidenziazione, esportazione).
class ChartEngine {
public:
    explicit ChartEngine(FilterManager& filters);

    enum class Items { None, Machines, Lines };
    // `items` indica che cosa rappresentano le voci cliccabili; `timeAxis` abilita
    // mirino condiviso e selezione dell'intervallo globale.
    void attach(BaseChart& chart, Items items = Items::None, bool timeAxis = false);

    void setExportHandler(std::function<void(BaseChart&, ExportKind)> handler) { export_ = std::move(handler); }
    void setTheme(const ChartTheme& theme);
    std::size_t count() const { return charts_.size(); }

private:
    struct Entry { BaseChart* chart; Items items; bool timeAxis; };
    void syncSelection(const FilterState& s);
    void shareCursor(BaseChart& source, std::optional<double> t);

    FilterManager& filters_;
    std::vector<Entry> charts_;
    std::function<void(BaseChart&, ExportKind)> export_;
};

}  // namespace im::charts

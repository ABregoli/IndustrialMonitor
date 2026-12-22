#pragma once
#include "charts/BaseChart.h"

namespace im::charts {

// Serie temporali: x in millisecondi dall'epoch.
class LineChart : public BaseChart {
public:
    using BaseChart::BaseChart;
    // Asse dei valori fisso (es. 0..1); senza chiamata si adatta ai dati partendo da zero.
    void setValueRange(double min, double max) { fixed_ = Span{min, max}; }
    void setValueFormat(std::function<std::string(double)> f) { format_ = std::move(f); }
    void setData(std::vector<Series> series, Span time, double pointInterval);

    void setLinkedCursor(std::optional<double> t) override;
    void writeCsv(CsvWriter& csv) const override;
    bool empty() const override;

protected:
    void layoutPlot(Rect area) override;
    void drawPlot() override;
    std::optional<Tooltip> hover(int mx, int my) override;
    void clearHover() override { cursor_.reset(); }
    bool supportsZoom() const override { return true; }
    bool supportsSecondaryZoom() const override { return true; }
    double secondaryAt(int my) const override;

private:
    Span valueSpan() const;
    int py(double v) const;
    std::string fmt(double v) const { return format_ ? format_(v) : formatNumber(v, valueRange_.length() < 10 ? 1 : 0); }

    std::optional<Span> fixed_;
    std::function<std::string(double)> format_;
    Span valueRange_{0, 1};
    std::optional<double> cursor_, linked_;
};

}  // namespace im::charts

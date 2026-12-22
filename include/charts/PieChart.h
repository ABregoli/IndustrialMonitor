#pragma once
#include "charts/BaseChart.h"

namespace im::charts {

struct Slice { int id = 0; std::string label; double value = 0; Color color = 0; };

// Grafico ad anello con legenda laterale: il clic sulla legenda esclude una
// voce, il clic sullo spicchio la seleziona.
class PieChart : public BaseChart {
public:
    using BaseChart::BaseChart;
    void setData(std::vector<Slice> slices, std::string centerLabel);
    void setValueFormat(std::function<std::string(double)> f) { format_ = std::move(f); }
    void writeCsv(CsvWriter& csv) const override;
    bool empty() const override;

protected:
    void layoutPlot(Rect area) override;
    void drawPlot() override;
    std::optional<Tooltip> hover(int mx, int my) override;
    void clearHover() override { hot_ = -1; }
    void click(int mx, int my) override;
    bool hasLegend() const override { return false; }  // disegnata a lato con i valori

private:
    double total() const;
    int sliceAt(int mx, int my) const;
    int legendAt(int mx, int my) const;
    std::string fmt(double v) const { return format_ ? format_(v) : formatNumber(v); }

    std::vector<Slice> slices_;
    std::vector<bool> visible_;
    std::vector<Rect> rows_;
    std::string centerLabel_;
    std::function<std::string(double)> format_;
    Rect ring_;
    int hot_ = -1;
};

}  // namespace im::charts

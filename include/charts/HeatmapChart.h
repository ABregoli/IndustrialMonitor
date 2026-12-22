#pragma once
#include "charts/BaseChart.h"

namespace im::charts {

struct HeatmapRow { int id = 0; std::string label; std::vector<double> values; };

class HeatmapChart : public BaseChart {
public:
    using BaseChart::BaseChart;
    void setData(std::vector<HeatmapRow> rows, std::vector<std::string> columns, std::string valueName);
    void writeCsv(CsvWriter& csv) const override;
    bool empty() const override;

protected:
    void layoutPlot(Rect area) override;
    void drawPlot() override;
    std::optional<Tooltip> hover(int mx, int my) override;
    void clearHover() override { hotRow_ = hotColumn_ = -1; }
    void click(int mx, int my) override;

private:
    Color ramp(double v) const;
    bool locate(int mx, int my, int& row, int& column) const;

    std::vector<HeatmapRow> rows_;
    std::vector<std::string> columns_;
    std::string valueName_;
    double max_ = 1;
    int hotRow_ = -1, hotColumn_ = -1;
};

}  // namespace im::charts

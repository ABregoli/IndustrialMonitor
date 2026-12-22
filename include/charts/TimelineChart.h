#pragma once
#include "charts/BaseChart.h"

namespace im::charts {

struct TimelineSegment {
    double start = 0, end = 0;
    int kind = 0;          // indice in TimelineKind
    std::string label;     // mostrato nel tooltip
};
struct TimelineRow { int id = 0; std::string label; std::vector<TimelineSegment> segments; };  // segmenti ordinati per inizio
struct TimelineKind { std::string name; Color color = 0; };

class TimelineChart : public BaseChart {
public:
    using BaseChart::BaseChart;
    void setData(std::vector<TimelineRow> rows, std::vector<TimelineKind> kinds, Span time);
    void setLinkedCursor(std::optional<double> t) override;
    void writeCsv(CsvWriter& csv) const override;
    bool empty() const override { return rows_.empty(); }

protected:
    void layoutPlot(Rect area) override;
    void drawPlot() override;
    std::optional<Tooltip> hover(int mx, int my) override;
    void click(int mx, int my) override;
    bool supportsZoom() const override { return true; }

private:
    int rowAt(int my) const;
    bool shown(int kind) const;

    std::vector<TimelineRow> rows_;
    std::vector<TimelineKind> kinds_;
    std::optional<double> linked_;
};

}  // namespace im::charts

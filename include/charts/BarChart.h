#pragma once
#include "charts/BaseChart.h"

namespace im::charts {

// Barre raggruppate o impilate, verticali od orizzontali, su categorie cliccabili.
class BarChart : public BaseChart {
public:
    enum class Orientation { Vertical, Horizontal };
    BarChart(int x, int y, int w, int h, std::string title, Orientation orientation);

    void setStacked(bool stacked) { stacked_ = stacked; }
    void setSortable(bool sortable) { sortable_ = sortable; }
    void setValueMaximum(double max) { fixedMax_ = max; }
    void setValueFormat(std::function<std::string(double)> f) { format_ = std::move(f); }
    void setData(std::vector<Category> categories, std::vector<Series> series);
    // Ordine corrente: indici delle categorie.
    const std::vector<int>& displayOrder() const { return order_; }

    void writeCsv(CsvWriter& csv) const override;
    bool empty() const override;

protected:
    void layoutPlot(Rect area) override;
    void drawPlot() override;
    std::optional<Tooltip> hover(int mx, int my) override;
    void clearHover() override { hot_ = -1; }
    void click(int mx, int my) override;
    bool supportsZoom() const override { return model_.categories().size() > 3; }
    bool supportsSort() const override { return sortable_; }
    void cycleSort() override;
    std::string sortHint() const override;
    double primaryAt(int mx, int my) const override;
    Rect selectionRect(int x0, int y0, int x1, int y1) const override;

private:
    bool horizontal() const { return orientation_ == Orientation::Horizontal; }
    int categoryAt(int mx, int my) const;  // posizione in order_, -1 se nessuna
    double value(std::size_t series, int category) const;
    double maximum() const;
    std::string fmt(double v) const { return format_ ? format_(v) : formatNumber(v); }
    void updateOrder();

    Orientation orientation_;
    bool stacked_ = false, sortable_ = false;
    std::optional<double> fixedMax_;
    std::function<std::string(double)> format_;
    int sort_ = 0;  // 0 = naturale, poi crescente/decrescente per ogni serie
    std::vector<int> order_;
    int hot_ = -1;
};

}  // namespace im::charts

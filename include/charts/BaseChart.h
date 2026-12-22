#pragma once
#include <FL/Fl_Widget.H>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "charts/ChartDataModel.h"
#include "charts/ChartInteraction.h"
#include "core/Csv.h"

namespace im::charts {

struct ChartTheme {
    Color surface = 0, text = 0, textSecondary = 0, textMuted = 0, grid = 0, accent = 0, critical = 0, tooltip = 0, selection = 0;
    int fontRegular = 0, fontBold = 1;
    int textSize = 12, titleSize = 14;
};

enum class ExportKind { Png, Csv };

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// Comportamento comune a tutti i grafici: titolo, barra strumenti, legenda
// interattiva, zoom, pan, selezione, tooltip. Le classi derivate disegnano
// l'area dati e descrivono cio' che si trova sotto il cursore.
class BaseChart : public Fl_Widget {
public:
    BaseChart(int x, int y, int w, int h, std::string title);

    void setTitle(std::string title) { title_ = std::move(title); redraw(); }
    const std::string& title() const { return title_; }
    void setSubtitle(std::string s) { subtitle_ = std::move(s); redraw(); }
    void setEmptyText(std::string s) { emptyText_ = std::move(s); }
    static void setTheme(const ChartTheme& theme) { theme_ = theme; }
    static const ChartTheme& theme() { return theme_; }

    DataModel& model() { return model_; }
    const DataModel& model() const { return model_; }
    Interaction& interaction() { return interaction_; }
    const Interaction& interaction() const { return interaction_; }
    void setDragMode(DragMode m) { dragMode_ = m; redraw(); }
    DragMode dragMode() const { return dragMode_; }
    void setSelectedId(int id) { if (selectedId_ != id) { selectedId_ = id; redraw(); } }
    int selectedId() const { return selectedId_; }
    void resetZoom();

    std::function<void(int id)> onItemClicked;
    std::function<void(double from, double to)> onIntervalSelected;  // abilita la modalita' intervallo
    std::function<void(BaseChart&, ExportKind)> onExport;
    std::function<void(BaseChart&, std::optional<double>)> onHoverPrimary;

    // Mirino mostrato quando il cursore e' su un altro grafico temporale.
    virtual void setLinkedCursor(std::optional<double>) {}
    virtual void writeCsv(CsvWriter& csv) const = 0;
    virtual bool empty() const = 0;

    int handle(int event) override;
    Rect plotRect() const { return plot_; }  // valido dopo il primo disegno

    static std::string formatNumber(double v, int decimals = 0);

protected:
    struct TooltipRow { Color color; std::string label, value; };
    struct Tooltip { std::string header; std::vector<TooltipRow> rows; };

    void draw() override;
    virtual void layoutPlot(Rect area) = 0;  // assegna plot_
    virtual void drawPlot() = 0;
    virtual std::optional<Tooltip> hover(int mx, int my) = 0;  // aggiorna l'elemento evidenziato
    virtual void clearHover() {}
    virtual void click(int, int) {}
    virtual bool supportsZoom() const { return false; }
    virtual bool supportsSecondaryZoom() const { return false; }
    virtual bool supportsSort() const { return false; }
    virtual void cycleSort() {}
    virtual std::string sortHint() const { return {}; }
    virtual bool hasLegend() const { return model_.series().size() > 1; }
    virtual double primaryAt(int mx, int my) const;
    virtual double secondaryAt(int my) const;
    virtual Rect selectionRect(int x0, int y0, int x1, int y1) const;

    void text(const std::string& s, int x, int y, Color c, int size = 0, bool bold = false) const;
    int textWidth(const std::string& s, int size = 0, bool bold = false) const;
    std::string fit(const std::string& s, int width, int size = 0) const;
    static Color blend(Color a, Color b, double weightA);
    // Linee guida e etichette del tempo; restituisce il formato usato.
    void drawTimeAxis(Span view) const;
    int px(double primary) const;

    DataModel model_;
    Interaction interaction_;
    Rect plot_;
    int selectedId_ = 0;

private:
    enum class Tool { Pan, Zoom, Interval, Sort, Reset, Png, Csv };
    struct ToolButton { Tool tool; Rect rect; const char* hint; };
    struct LegendItem { std::size_t index; Rect rect; };

    void layoutTools();
    void drawTools() const;
    int drawLegend(int y);
    void drawTooltip(const Tooltip& t) const;
    void activate(Tool t);
    int beginDrag();
    int endDrag();

    static ChartTheme theme_;
    std::string title_, subtitle_, emptyText_ = "Nessun dato nel periodo selezionato";
    std::string sortHint_;
    DragMode dragMode_ = DragMode::Pan;
    std::vector<ToolButton> tools_;
    std::vector<LegendItem> legend_;
    std::optional<Tooltip> tooltip_;
    int mouseX_ = 0, mouseY_ = 0;
    int hotTool_ = -1;

    enum class Drag { None, Pan, Rect, Interval } drag_ = Drag::None;
    int dragX_ = 0, dragY_ = 0;
    bool dragMoved_ = false;
    Span dragView_;
};

}  // namespace im::charts

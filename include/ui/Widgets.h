#pragma once
// Componenti grafici riutilizzabili. Tutti leggono colori e metriche da Theme.
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Widget.H>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "charts/BaseChart.h"
#include "ui/Theme.h"

namespace im::ui {

// Domanda modale con due pulsanti. Falso con Annulla, Esc o chiudendo la finestra.
bool confirm(const std::string& question, const std::string& accept);

class CustomButton : public Fl_Button {
public:
    enum class Kind { Primary, Secondary, Toggle };
    CustomButton(int x, int y, int w, int h, std::string label, std::function<void()> action, Kind kind = Kind::Secondary);
    void setText(std::string s) { text_ = std::move(s); redraw(); }
    void setOn(bool on) { if (on != on_) { on_ = on; redraw(); } }
    bool isOn() const { return on_; }
    int preferredWidth() const;
    int handle(int event) override;

protected:
    void draw() override;

private:
    std::string text_;
    std::function<void()> action_;
    Kind kind_;
    bool on_ = false, hot_ = false;
};

class CustomChoice : public Fl_Choice {
public:
    CustomChoice(int x, int y, int w, int h, std::function<void(int id)> changed);
    // Ricostruisce le voci solo se cambiano, conservando la selezione.
    void setItems(std::vector<std::pair<int, std::string>> items);
    void select(int id);
    int selected() const;

protected:
    void draw() override;

private:
    std::vector<std::pair<int, std::string>> items_;
    std::function<void(int)> changed_;
};

class CustomInput : public Fl_Input {
public:
    CustomInput(int x, int y, int w, int h, std::string placeholder, std::function<void()> submitted, bool onChange = false);
    void setInvalid(bool invalid);
    void setPlaceholder(std::string s) { placeholder_ = std::move(s); redraw(); }
    void draw() override;

private:
    std::string placeholder_;
    std::function<void()> submitted_;
};

// Pannello con titolo opzionale; i figli vanno disposti dentro content*().
class CustomCard : public Fl_Group {
public:
    CustomCard(int x, int y, int w, int h, std::string title = {});
    void setTitle(std::string t) { if (t != title_) { title_ = std::move(t); redraw(); } }
    int contentX() const { return x() + Theme::padding; }
    int contentY() const { return y() + (title_.empty() ? Theme::padding : 38); }
    int contentW() const { return w() - 2 * Theme::padding; }
    int contentH() const { return y() + h() - Theme::padding - contentY(); }
    void resize(int x, int y, int w, int h) override;

protected:
    virtual void layout() {}
    virtual void drawContent() {}
    void draw() override;
    std::string title_;
};

// Scheda che ospita un grafico di ChartEngine.
class CustomChart : public CustomCard {
public:
    CustomChart(charts::BaseChart* chart);  // ne assume la proprieta'
    charts::BaseChart& chart() { return *chart_; }

protected:
    void layout() override { chart_->resize(contentX(), contentY() - 2, contentW(), contentH() + 6); }

private:
    charts::BaseChart* chart_;
};

// Arco a 240 gradi con tacca del target.
class CustomGauge : public Fl_Widget {
public:
    CustomGauge(int x, int y, int w, int h) : Fl_Widget(x, y, w, h) {}
    void set(std::optional<double> value, double target, Fl_Color color);

protected:
    void draw() override;

private:
    std::optional<double> value_;
    double target_ = 0;
    Fl_Color color_ = 0;
};

struct Delta { std::string label; std::optional<double> points; };  // differenza in punti percentuali (0.01 = 1)

class KpiCard : public CustomCard {
public:
    KpiCard(std::string title);
    void set(std::optional<double> value, double target, Fl_Color color, std::string state, Delta shift, Delta period);

protected:
    void layout() override;
    void drawContent() override;

private:
    CustomGauge* gauge_;
    double target_ = 0;
    Fl_Color color_ = 0;
    std::string state_;
    Delta shift_, period_;
};

// Valore singolo con etichetta e nota.
class StatTile : public Fl_Widget {
public:
    explicit StatTile(std::string label) : Fl_Widget(0, 0, 10, 10), label_(std::move(label)) {}
    void set(std::string value, std::string note = {}, Fl_Color marker = 0);

protected:
    void draw() override;

private:
    std::string label_, value_ = "-", note_;
    Fl_Color marker_ = 0;
};

// Pastiglia colorata con testo: lo stato non e' mai affidato al solo colore.
class StatusIndicator : public Fl_Widget {
public:
    StatusIndicator() : Fl_Widget(0, 0, 100, 20) {}
    void set(MachineStatus s) { if (s != status_) { status_ = s; redraw(); } }
    static int drawPill(int x, int y, int h, const std::string& text, Fl_Color c);  // restituisce la larghezza

protected:
    void draw() override;

private:
    MachineStatus status_ = MachineStatus::Offline;
};

// Conteggio allarmi con gravita' massima.
class AlarmIndicator : public Fl_Widget {
public:
    AlarmIndicator() : Fl_Widget(0, 0, 100, 20) {}
    void set(int active, int unacknowledged, std::optional<AlarmSeverity> worst);
    std::function<void()> onClick;
    int handle(int event) override;

protected:
    void draw() override;

private:
    int active_ = 0, unack_ = 0;
    std::optional<AlarmSeverity> worst_;
};

// Testo su una o piu' righe sullo sfondo di una scheda.
class Label : public Fl_Widget {
public:
    explicit Label(std::string text = {}, bool strong = false) : Fl_Widget(0, 0, 10, 10), text_(std::move(text)), strong_(strong) {}
    void set(std::string s) { if (s != text_) { text_ = std::move(s); redraw(); } }
    void setBackground(Fl_Color c) { background_ = c; }  // fuori dalle schede

protected:
    void draw() override;

private:
    std::string text_;
    bool strong_;
    std::optional<Fl_Color> background_;
};

struct TableColumn { std::string title; double weight = 1; bool right = false; bool sortable = false; };
struct TableCell { std::string text; Fl_Color color = 0; bool pill = false; };
struct TableRow { std::int64_t id = 0; std::vector<TableCell> cells; };

class CustomTable : public Fl_Widget {
public:
    CustomTable(std::vector<TableColumn> columns);
    void setRows(std::vector<TableRow> rows);
    void setSort(int column, bool descending) { sortColumn_ = column; descending_ = descending; redraw(); }
    void setSelected(std::int64_t id) { if (selected_ != id) { selected_ = id; redraw(); } }
    std::int64_t selected() const { return selected_; }
    void reveal(std::int64_t id);  // scorre quanto basta per mostrare la riga
    void setEmptyText(std::string s) { empty_ = std::move(s); }
    std::function<void(int column)> onSort;
    std::function<void(std::int64_t id)> onRow;
    int handle(int event) override;
    void resize(int x, int y, int w, int h) override;
    static constexpr int kRowHeight = 28, kHeaderHeight = 30;

protected:
    void draw() override;

private:
    int bodyHeight() const { return h() - kHeaderHeight; }
    int maxScroll() const;
    std::vector<int> columnEdges() const;

    std::vector<TableColumn> columns_;
    std::vector<TableRow> rows_;
    std::string empty_ = "Nessun elemento";
    int scroll_ = 0, hot_ = -1, sortColumn_ = -1, grab_ = -1;
    bool descending_ = true;
    std::int64_t selected_ = 0;
};

}  // namespace im::ui

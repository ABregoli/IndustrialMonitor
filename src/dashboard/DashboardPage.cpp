#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <stdexcept>

#include "core/Time.h"
#include "dashboard/Pages.h"
#include "oee/OeeCalculator.h"

namespace im::dashboard {
using ui::Theme;
using Items = charts::ChartEngine::Items;
namespace draw = ui::draw;

// ---- KpiRow -----------------------------------------------------------------

void KpiRow::create(Fl_Group& parent) {
    static constexpr std::array<const char*, 4> names{"OEE", "Availability", "Performance", "Quality"};
    for (std::size_t i = 0; i < cards.size(); ++i) parent.add(cards[i] = new ui::KpiCard(names[i]));
}

std::vector<std::pair<Fl_Widget*, double>> KpiRow::items() const {
    std::vector<std::pair<Fl_Widget*, double>> out;
    for (auto* c : cards) out.push_back({c, 1});
    return out;
}

void KpiRow::update(const AnalyticsResult& r, const AppConfig& c) {
    const auto pick = [](const OeeValue& v) { return std::array{v.oee, v.availability, v.performance, v.quality}; };
    const auto now = pick(oee::compute(r.total)), before = pick(oee::compute(r.previousPeriod));
    const auto shift = pick(oee::compute(r.currentShift)), lastShift = pick(oee::compute(r.previousShift));
    const std::array targets{averageTarget(c, r.scope, &OeeParameters::targetOee), averageTarget(c, r.scope, &OeeParameters::targetAvailability),
                             averageTarget(c, r.scope, &OeeParameters::targetPerformance), averageTarget(c, r.scope, &OeeParameters::targetQuality)};
    const auto diff = [](const std::optional<double>& a, const std::optional<double>& b) { return a && b ? std::optional(*a - *b) : std::nullopt; };
    for (std::size_t i = 0; i < cards.size(); ++i) {
        const Fl_Color level = Theme::get().level(now[i], c.thresholdGood, c.thresholdWarning);
        const std::string state = !now[i] ? "Nessun dato" : *now[i] >= c.thresholdGood ? "Buono" : *now[i] >= c.thresholdWarning ? "Attenzione" : "Critico";
        cards[i]->set(now[i], targets[i], level, state, {"turno su prec.", diff(shift[i], lastShift[i])}, {"periodo su prec.", diff(now[i], before[i])});
    }
}

// ---- MachineCard ------------------------------------------------------------

MachineCard::MachineCard(const MachineConfig& config, std::function<void(int)> open)
    : CustomCard(0, 0, 100, 100), config_(config), open_(std::move(open)) {}

void MachineCard::set(const MachineLive& live, double good, double warning) {
    live_ = live;
    good_ = good;
    warning_ = warning;
    redraw();
}

int MachineCard::handle(int event) {
    switch (event) {
        case FL_ENTER: hot_ = true; fl_cursor(FL_CURSOR_HAND); redraw(); return 1;
        case FL_LEAVE: hot_ = false; fl_cursor(FL_CURSOR_DEFAULT); redraw(); return 1;
        case FL_PUSH: return 1;
        case FL_RELEASE: if (Fl::event_inside(this)) open_(config_.id); return 1;
        default: return CustomCard::handle(event);
    }
}

void MachineCard::drawContent() {
    const auto& t = Theme::get();
    if (hot_) draw::panel(x(), y(), w(), h(), t.surfaceAlt, t.accent);
    const int left = x() + 14, right = x() + w() - 14;
    fl_color(t.status(live_.status));
    fl_rounded_rectf(x() + 1, y() + 12, 3, h() - 24, 1);
    draw::textIn(config_.name, left, y() + 10, right - left - 118, 18, t.textPrimary, t.sizeNormal, FL_ALIGN_LEFT, true);
    draw::textIn(config_.code, left, y() + 28, 60, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
    const std::string status(toString(live_.status));
    const int pill = draw::width(status, t.sizeSmall - 1, true) + 26;
    ui::StatusIndicator::drawPill(right - pill, y() + 11, 20, status, t.status(live_.status));

    draw::textIn(ui::percent(live_.oee.oee), left, y() + 46, 110, 30, t.textPrimary, 22, FL_ALIGN_LEFT, true);
    draw::textIn("OEE turno", left + 86, y() + 54, 90, 18, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
    const int bar = right - left, by = y() + 80;
    fl_color(t.grid);
    fl_rounded_rectf(left, by, bar, 5, 2);
    if (live_.oee.oee) {
        fl_color(t.level(live_.oee.oee, good_, warning_));
        fl_rounded_rectf(left, by, std::max(5, static_cast<int>(bar * std::clamp(*live_.oee.oee, 0.0, 1.0))), 5, 2);
    }
    const int tx = left + static_cast<int>(bar * config_.oee.targetOee);
    fl_color(t.textPrimary);
    fl_rectf(tx, by - 3, 2, 11);

    const int column = (right - left + 28) / 2;
    const auto stat = [&](int c, int r, const char* label, const std::string& value, Fl_Color color) {
        const int sx = left + c * column, sy = y() + 94 + r * 19;
        draw::textIn(label, sx, sy, column - 28, 16, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        draw::textIn(value, sx, sy, column - 28, 16, color, t.sizeSmall, FL_ALIGN_RIGHT, true);
    };
    stat(0, 0, "Prodotti", ui::number(live_.shift.total), t.textPrimary);
    stat(1, 0, "Scarti", ui::number(live_.shift.scrap), t.textPrimary);
    stat(0, 1, "Pezzi/min", ui::number(live_.speedPpm, 1), t.textPrimary);
    stat(1, 1, "Allarmi", std::to_string(live_.activeAlarms), live_.worstSeverity ? t.severity(*live_.worstSeverity) : t.textPrimary);
}

// ---- InsightsCard -----------------------------------------------------------

InsightsCard::InsightsCard(std::function<void(int)> select) : CustomCard(0, 0, 100, 100, "Priorità di intervento"), select_(std::move(select)) {}

void InsightsCard::set(const std::vector<Insight>& insights) {
    insights_ = insights;
    redraw();
}

int InsightsCard::rowHeight() const { return std::clamp(contentH() / 4, 44, 72); }

int InsightsCard::handle(int event) {
    if (event == FL_ENTER || event == FL_PUSH) return 1;
    if (event == FL_RELEASE && Fl::event_inside(this)) {
        const int i = (Fl::event_y() - contentY()) / rowHeight();
        if (Fl::event_y() >= contentY() && i < static_cast<int>(insights_.size()) && insights_[static_cast<std::size_t>(i)].machineId)
            select_(insights_[static_cast<std::size_t>(i)].machineId);
        return 1;
    }
    return CustomCard::handle(event);
}

void InsightsCard::drawContent() {
    const auto& t = Theme::get();
    if (insights_.empty()) {
        draw::textIn("Nessuna perdita rilevante nel periodo.", contentX(), contentY(), contentW(), 30, t.textMuted, t.sizeNormal, FL_ALIGN_LEFT);
        return;
    }
    const int row = rowHeight();
    fl_push_clip(contentX(), contentY(), contentW(), contentH());
    int ly = contentY();
    for (const auto& i : insights_) {
        if (ly + row > contentY() + contentH() + 4) break;
        const std::string gain = "+" + ui::number(i.oeeGain * 100, 1) + " pt";
        const int gw = 74;
        draw::textIn(gain, contentX(), ly + 2, gw, 20, t.good, t.sizeTitle, FL_ALIGN_LEFT, true);
        draw::textIn("OEE stimati", contentX(), ly + 22, gw, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        const int lx = contentX() + gw + 8, lw = contentW() - gw - 8;
        draw::textIn(i.title, lx, ly + 2, lw, 20, t.textPrimary, t.sizeNormal, FL_ALIGN_LEFT, true);
        draw::textIn(i.detail, lx, ly + 21, lw, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
        ly += row;
    }
    fl_pop_clip();
}

// ---- WidgetBar --------------------------------------------------------------

WidgetBar::WidgetBar(const WidgetInfo& info, Actions actions) : Fl_Group(0, 0, 100, kHeight), info_(info), actions_(std::move(actions)) {
    back_ = new ui::CustomButton(0, 0, 28, 24, "‹", [this] { actions_.move(-1); });
    forward_ = new ui::CustomButton(0, 0, 28, 24, "›", [this] { actions_.move(1); });
    width_ = new ui::CustomChoice(0, 0, 78, 24, [this](int units) { actions_.resize(units); });
    width_->setItems({{2, "1/3"}, {3, "1/2"}, {4, "2/3"}, {6, "Intera"}});
    remove_ = new ui::CustomButton(0, 0, 58, 24, "Togli", [this] { actions_.remove(); });
    end();
    back_->tooltip("Sposta prima");
    forward_->tooltip("Sposta dopo");
    width_->tooltip("Larghezza del widget");
    if (info_.fixed) width_->hide();
    resizable(nullptr);
}

void WidgetBar::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    int right = X + W - 4;
    const auto place = [&](Fl_Widget* o, int width) { right -= width; o->resize(right, Y + 4, width, 24); right -= 4; };
    place(remove_, 58);
    if (!info_.fixed) place(width_, 78);
    place(forward_, 28);
    place(back_, 28);
}

int WidgetBar::handle(int event) {
    if (Fl_Group::handle(event) && event != FL_ENTER && event != FL_MOVE) return 1;
    const bool title = Fl::event_x() < back_->x();
    switch (event) {
        case FL_ENTER:
        case FL_MOVE: fl_cursor(title ? FL_CURSOR_MOVE : FL_CURSOR_DEFAULT); return 1;
        case FL_LEAVE: fl_cursor(FL_CURSOR_DEFAULT); return 1;
        case FL_PUSH: dragging_ = title; return 1;
        case FL_DRAG: if (dragging_) actions_.drag(false); return 1;
        case FL_RELEASE:
            if (dragging_) { dragging_ = false; actions_.drag(true); }
            return 1;
        default: return 0;
    }
}

void WidgetBar::draw() {
    const auto& t = Theme::get();
    draw::panel(x(), y(), w(), h(), target_ ? t.surfaceHover : t.surfaceAlt, target_ ? t.accent : t.border);
    draw::textIn(info_.title, x() + 12, y(), back_->x() - x() - 18, h(), t.textPrimary, t.sizeSmall, FL_ALIGN_LEFT, true);
    draw_children();
}

// ---- DashboardPage ----------------------------------------------------------

namespace {
// Tabella che riempie la propria scheda.
class TableCard : public ui::CustomCard {
public:
    TableCard(std::string title, ui::CustomTable* table) : CustomCard(0, 0, 100, 100, std::move(title)), table_(table) { add(table); }

protected:
    void layout() override { table_->resize(contentX(), contentY(), contentW(), contentH()); }

private:
    ui::CustomTable* table_;
};
}  // namespace

DashboardPage::DashboardPage(UiContext& ctx) : Page(ctx) {
    add(owner_ = new ui::Label);
    owner_->setBackground(Theme::get().background);
    add(edit_ = new ui::CustomButton(0, 0, 10, 28, "Personalizza", [this] { edit(); }));
    edit_->tooltip("Scegliere, spostare e ridimensionare i widget della propria Dashboard");
    add(panel_ = new ui::CustomCard(0, 0, 100, 100, "Personalizza la tua Dashboard"));
    panel_->add(choice_ = new ui::CustomChoice(0, 0, 10, 30, [](int) {}));
    panel_->add(add_ = new ui::CustomButton(0, 0, 10, 30, "Aggiungi widget", [this] {
        if (const int i = choice_->selected(); i >= 0 && i < static_cast<int>(widgetCatalog().size())) addWidget(widgetCatalog()[static_cast<std::size_t>(i)].id);
    }));
    panel_->add(reset_ = new ui::CustomButton(0, 0, 10, 30, "Disposizione iniziale", [this] { layout_ = DashboardLayout::standard(); apply(); }));
    panel_->add(cancel_ = new ui::CustomButton(0, 0, 10, 30, "Annulla", [this] { cancel(); }));
    panel_->add(save_ = new ui::CustomButton(0, 0, 10, 30, "Salva", [this] { save(); }, ui::CustomButton::Kind::Primary));
    panel_->add(hint_ = new ui::Label("Un nuovo widget compare in cima. Per spostarlo trascinare il suo titolo su un altro widget, oppure usare le frecce. Vale solo per il tuo accesso."));
    add(empty_ = new ui::Label("Nessun widget: premere Personalizza per aggiungerne."));
    empty_->setBackground(Theme::get().background);
    apply();
}

DashboardPage::Widget DashboardPage::create(std::string_view id) {
    using charts::BarChart;
    using charts::LineChart;
    using charts::PieChart;
    using charts::TimelineChart;
    constexpr auto kVertical = BarChart::Orientation::Vertical, kHorizontal = BarChart::Orientation::Horizontal;
    const std::string title = findWidget(id)->title;
    const auto chart = [](charts::BaseChart* c, auto update) { return Widget{{card(c)}, std::move(update)}; };
    const auto line = [&](auto show) {
        auto* c = addChart<LineChart>(title, Items::None, true);
        return chart(c, [c, show](const AnalyticsResult& r, const AppConfig& cfg) { show(*c, r, cfg); });
    };
    const auto bars = [&](Items items, BarChart::Orientation o, auto show) {
        auto* c = addChart<BarChart>(title, items, false, o);
        return chart(c, [c, show](const AnalyticsResult& r, const AppConfig& cfg) { show(*c, r, cfg); });
    };
    const auto pie = [&](auto show) {
        auto* c = addChart<PieChart>(title, Items::None, false);
        return chart(c, [c, show](const AnalyticsResult& r, const AppConfig&) { show(*c, r); });
    };
    const auto timeline = [&](auto show) {
        auto* c = addChart<TimelineChart>(title, Items::Machines, true);
        return chart(c, [c, show](const AnalyticsResult& r, const AppConfig& cfg) { show(*c, r, cfg); });
    };
    // Un clic su un turno lo seleziona come filtro.
    const auto shifts = [&](auto show) {
        auto* c = addChart<BarChart>(title, Items::None, false, kVertical);
        c->onItemClicked = [this](int shift) { ctx_.filters.selectShift(ctx_.filters.state().shiftId == shift ? 0 : shift); };
        return chart(c, [c, show](const AnalyticsResult& r, const AppConfig& cfg) { show(*c, r, cfg); c->setSelectedId(r.filter.shiftId); });
    };
    const auto comparison = [&](Items items, GroupBy by) {
        auto w = bars(items, kVertical, [by](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showOeeComparison(c, r, cfg, by); });
        static_cast<BarChart&>(static_cast<ui::CustomChart*>(w.parts[0])->chart()).setSortable(true);
        return w;
    };

    if (id == "kpi") {
        kpi_.create(*this);
        return {{kpi_.cards.begin(), kpi_.cards.end()}, [this](const AnalyticsResult& r, const AppConfig& c) { kpi_.update(r, c); }};
    }
    if (id == "tiles") {
        static constexpr std::array<const char*, 9> names{"Macchine totali", "In produzione", "Ferme", "In allarme", "In manutenzione", "Offline",
                                                          "Produzione totale", "Pezzi buoni", "Pezzi scartati"};
        for (std::size_t i = 0; i < tiles_.size(); ++i) add(tiles_[i] = new ui::StatTile(names[i]));
        return {{tiles_.begin(), tiles_.end()}, {}};
    }
    if (id == "periods") {
        periods_.create(*this);
        return {{periods_.tiles.begin(), periods_.tiles.end()}, [this](const AnalyticsResult& r, const AppConfig& c) { periods_.update(r, c); }};
    }
    if (id == "machines") return {};  // le schede nascono con i dati: rebuildMachines
    if (id == "insights") {
        auto* c = new InsightsCard([this](int machine) { ctx_.filters.selectMachine(machine); });
        add(c);
        return {{c}, [c](const AnalyticsResult& r, const AppConfig&) { c->set(r.insights); }};
    }
    if (id == "active_alarms") {
        alarms_ = new ui::CustomTable({{"Da", .8}, {"Macchina", .8}, {"Ordine", .7}, {"Allarme", 3}, {"Gravità", 1}});
        alarms_->setEmptyText("Nessun allarme attivo");
        alarms_->onRow = [this](std::int64_t machine) {
            ctx_.filters.selectMachine(static_cast<int>(machine));
            ctx_.navigate(ui::PageId::Machines);
        };
        auto* c = new TableCard(title, alarms_);
        add(c);
        return {{c}, {}};
    }
    if (id == "trend") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showOeeTrend(c, r, cfg); });
    if (id == "production") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig&) { showProductionTrend(c, r); });
    if (id == "speed") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showSpeedTrend(c, r, cfg); });
    if (id == "cycle") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showCycleTrend(c, r, cfg); });
    if (id == "mttr") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showReliabilityTrend(c, r, cfg, true); });
    if (id == "mtbf") return line([](LineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showReliabilityTrend(c, r, cfg, false); });
    if (id == "comparison") return comparison(Items::Machines, GroupBy::Machine);
    if (id == "lines") return comparison(Items::Lines, GroupBy::Line);
    if (id == "shifts") return shifts([](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showOeeComparison(c, r, cfg, GroupBy::Shift); });
    if (id == "line_production") return bars(Items::Lines, kVertical, [](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showLineProduction(c, r, cfg); });
    if (id == "machine_stops") return bars(Items::Machines, kHorizontal, [](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showStops(c, r, cfg, GroupBy::Machine); });
    if (id == "line_stops") return bars(Items::Lines, kHorizontal, [](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showStops(c, r, cfg, GroupBy::Line); });
    if (id == "top_alarms") return bars(Items::None, kHorizontal, [](BarChart& c, const AnalyticsResult& r, const AppConfig&) { showTopAlarms(c, r); });
    if (id == "top_machines") return bars(Items::Machines, kHorizontal, [](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showTopMachines(c, r, cfg); });
    if (id == "categories") return bars(Items::None, kHorizontal, [](BarChart& c, const AnalyticsResult& r, const AppConfig&) { showCategories(c, r); });
    if (id == "alarm_shifts") return shifts([](BarChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showAlarmsByShift(c, r, cfg); });
    if (id == "alarm_hours") return bars(Items::None, kVertical, [](BarChart& c, const AnalyticsResult& r, const AppConfig&) { showAlarmsByHour(c, r); });
    if (id == "losses") return pie([](PieChart& c, const AnalyticsResult& r) { showLosses(c, r); });
    if (id == "states") return pie([](PieChart& c, const AnalyticsResult& r) { showStates(c, r); });
    if (id == "severity") return pie([](PieChart& c, const AnalyticsResult& r) { showSeverity(c, r); });
    if (id == "stop_timeline") return timeline([](TimelineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showStopTimeline(c, r, cfg); });
    if (id == "alarm_timeline") return timeline([](TimelineChart& c, const AnalyticsResult& r, const AppConfig& cfg) { showAlarmTimeline(c, r, cfg); });
    if (id == "heatmap") {
        auto* c = addChart<charts::HeatmapChart>(title, Items::Machines, false);
        return chart(c, [c](const AnalyticsResult& r, const AppConfig& cfg) { showHeatmap(*c, r, cfg); });
    }
    throw std::logic_error("widget senza realizzazione: " + std::string(id));
}

DashboardPage::Widget& DashboardPage::widget(const WidgetInfo& info) {
    if (const auto it = widgets_.find(info.id); it != widgets_.end()) return it->second;
    Widget w = create(info.id);
    w.bar = new WidgetBar(info, {[this, &info](int step) { layout_.move(info.id, layout_.position(info.id) + step); apply(); },
                                 [this, &info](int units) { layout_.setUnits(info.id, units); apply(); },
                                 [this, &info] { layout_.remove(info.id); apply(); },
                                 [this, &info](bool released) { drag(info, released); }});
    add(w.bar);
    return widgets_[info.id] = std::move(w);
}

void DashboardPage::apply() {
    const auto set = [](Fl_Widget* o, bool on) { if (on != (o->visible() != 0)) on ? o->show() : o->hide(); };
    bool created = false;
    for (const auto& i : layout_.items()) {
        created |= !widgets_.contains(i.widget->id);
        widget(*i.widget).bar->setUnits(i.units);
    }
    for (auto& [id, w] : widgets_) {
        const bool on = layout_.contains(id);
        // Un riquadro che torna visibile puo' avere dati vecchi.
        for (auto* o : w.parts) { created |= on && !o->visible(); set(o, on); }
        set(w.bar, on && editing_);
    }
    set(edit_, !editing_);
    set(owner_, !editing_);
    set(panel_, editing_);
    set(empty_, layout_.items().empty() && !editing_);
    loaded_ ? edit_->activate() : edit_->deactivate();

    std::vector<std::pair<int, std::string>> missing;
    const auto& catalog = widgetCatalog();
    for (std::size_t i = 0; i < catalog.size(); ++i) if (!layout_.contains(catalog[i].id)) missing.push_back({static_cast<int>(i), catalog[i].title});
    missing.empty() ? add_->deactivate() : add_->activate();
    if (missing.empty()) missing.push_back({-1, "Tutti i widget sono già presenti"});
    const int before = choice_->selected();
    choice_->setItems(missing);
    if (std::none_of(missing.begin(), missing.end(), [&](const auto& m) { return m.first == before; })) choice_->select(missing.front().first);
    relayout();
    // All'accesso la finestra non e' ancora visibile, ma i dati ci sono gia'.
    if (created && loaded_) ctx_.refresh();
}

void DashboardPage::load() {
    const int generation = ++generation_;
    editing_ = loaded_ = false;
    layout_ = saved_ = DashboardLayout::standard();
    owner_->set("Dashboard di " + ctx_.user.name);
    scroll_to(0, 0);
    apply();
    ctx_.dashboards->requestDashboard([this, generation](std::string text, const std::string& error) {
        if (generation != generation_) return;
        if (!error.empty()) ctx_.notify("Dashboard letta dalla copia su questo PC: " + error, true);
        loaded_ = true;
        layout_ = saved_ = DashboardLayout::parse(text);
        apply();
    });
}

void DashboardPage::edit() {
    if (!loaded_ || editing_) return;
    editing_ = true;
    scroll_to(0, 0);
    apply();
}

void DashboardPage::addWidget(std::string_view id) {
    layout_.addFirst(id);
    apply();
}

void DashboardPage::cancel() {
    editing_ = false;
    layout_ = saved_;
    apply();
}

void DashboardPage::save() {
    save_->deactivate();
    ctx_.dashboards->saveDashboard(layout_.text(), [this, generation = generation_, wanted = layout_](const std::string& error) {
        save_->activate();
        if (generation != generation_) return;
        if (!error.empty()) { ctx_.notify("Dashboard non salvata: " + error, true); return; }
        saved_ = wanted;
        ctx_.notify(ctx_.dashboards->savedMessage(), false);
        if (layout_ == wanted) editing_ = false;  // altrimenti e' cambiata nell'attesa
        apply();
    });
}

void DashboardPage::drag(const WidgetInfo& info, bool released) {
    const int mx = Fl::event_x(), my = Fl::event_y();
    const WidgetInfo* target = nullptr;
    if (Fl::event_inside(this))
        for (const auto& a : areas_) if (mx >= a.x && mx < a.x + a.w && my >= a.y && my < a.y + a.h) target = a.widget;
    if (target == &info) target = nullptr;
    for (auto& [id, w] : widgets_) w.bar->setTarget(!released && target && id == target->id);
    if (!released || !target) return;
    layout_.move(info.id, layout_.position(target->id));
    apply();
}

void DashboardPage::rebuildMachines(const PlantSnapshot& s, const AppConfig& c) {
    std::vector<int> ids;
    for (const auto& m : s.machines) if (c.machine(m.machineId)) ids.push_back(m.machineId);
    const auto current = ctx_.app.config();
    if (ids == machineIds_ && current == config_) return;
    config_ = current;
    machineIds_ = ids;
    auto& parts = widgets_.at("machines").parts;
    for (auto* m : parts) { remove(m); Fl::delete_widget(m); }
    parts.clear();
    for (int id : ids) {
        parts.push_back(new MachineCard(*c.machine(id), [this](int machine) {
            ctx_.filters.selectMachine(machine);
            ctx_.navigate(ui::PageId::Machines);
        }));
        add(parts.back());
    }
    relayout();
}

void DashboardPage::onSnapshot(const PlantSnapshot& s) {
    const auto c = ctx_.app.config();
    if (layout_.contains("machines")) {
        rebuildMachines(s, *c);
        const auto& cards = widgets_.at("machines").parts;
        std::size_t k = 0;
        for (const auto& m : s.machines) if (c->machine(m.machineId)) static_cast<MachineCard*>(cards[k++])->set(m, c->thresholdGood, c->thresholdWarning);
    }
    if (layout_.contains("tiles")) showTiles(s, *c);
    if (layout_.contains("active_alarms")) showActiveAlarms(s, *c);
}

void DashboardPage::showTiles(const PlantSnapshot& s, const AppConfig& c) {
    const auto& t = Theme::get();
    const auto n = [&](MachineStatus st) { return s.statusCounts[static_cast<std::size_t>(st)]; };
    const int warnings = n(MachineStatus::Warning);
    tiles_[0]->set(std::to_string(s.machines.size()), std::to_string(c.lines.size()) + " linee");
    tiles_[1]->set(std::to_string(n(MachineStatus::Running) + warnings), warnings ? std::to_string(warnings) + " con avviso" : "nessun avviso", t.good);
    tiles_[2]->set(std::to_string(n(MachineStatus::Stopped)), "STOPPED", t.status(MachineStatus::Stopped));
    tiles_[3]->set(std::to_string(n(MachineStatus::Alarm)), "ALARM", t.status(MachineStatus::Alarm));
    tiles_[4]->set(std::to_string(n(MachineStatus::Maintenance)), "MAINTENANCE", t.status(MachineStatus::Maintenance));
    tiles_[5]->set(std::to_string(n(MachineStatus::Offline)), "OFFLINE", t.status(MachineStatus::Offline));
    const auto& p = s.plantShift;
    tiles_[6]->set(ui::number(p.total), "turno, piano " + ui::number(p.plannedCount));
    tiles_[7]->set(ui::number(p.good), p.total > 0 ? ui::percent(p.good / p.total) + " del totale" : "turno in corso");
    tiles_[8]->set(ui::number(p.scrap), p.total > 0 ? ui::percent(p.scrap / p.total) + " del totale" : "turno in corso");
}

void DashboardPage::showActiveAlarms(const PlantSnapshot& s, const AppConfig& c) {
    const auto& t = Theme::get();
    auto alarms = s.activeAlarms;
    // Per macchina, poi la causa e le conseguenze in ordine di arrivo.
    std::sort(alarms.begin(), alarms.end(), [](const auto& a, const auto& b) { return std::pair(a.machineId, a.id) < std::pair(b.machineId, b.id); });
    std::vector<ui::TableRow> rows;
    for (const auto& e : alarms) {
        const auto* m = c.machine(e.machineId);
        const Fl_Color text = e.isCause() ? t.textPrimary : t.textSecondary;
        rows.push_back({e.machineId, {{timeutil::format(e.start, "%H:%M:%S")}, {m ? m->code : "?"}, {e.isCause() ? "Causa" : std::to_string(e.sequence) + "°", text},
                                      {std::to_string(e.code) + " " + e.description, text}, {std::string(toString(e.severity)), t.severity(e.severity), true}}});
    }
    alarms_->setRows(std::move(rows));
}

void DashboardPage::onAnalytics(const AnalyticsResult& r) {
    const auto c = ctx_.app.config();
    for (const auto& i : layout_.items())
        if (const auto& w = widgets_.at(i.widget->id); w.update) w.update(r, *c);
}

int DashboardPage::layoutContent(int x, int y, int w, int) {
    const int gap = Theme::gap;
    areas_.clear();
    if (editing_) {
        panel_->resize(x, y, w, 108);
        const int cy = panel_->contentY(), left = panel_->contentX(), right = left + panel_->contentW();
        choice_->resize(left, cy, 330, 30);
        add_->resize(left + 338, cy, 130, 30);
        save_->resize(right - 90, cy, 90, 30);
        cancel_->resize(right - 188, cy, 90, 30);
        reset_->resize(right - 356, cy, 160, 30);
        hint_->resize(left, cy + 34, panel_->contentW(), 22);
        y += 108 + gap;
    } else {
        owner_->resize(x, y + 5, w - 130, 20);
        edit_->resize(x + w - 118, y, 118, 28);
        y += 28 + gap;
    }
    if (layout_.items().empty()) {
        empty_->resize(x, y, w, 40);
        return y + 40 + gap;
    }
    for (const auto& items : layout_.rows(w <= 1100)) {
        const int top = y;
        const auto& first = *items.front().widget;
        auto& single = widgets_.at(first.id);
        int units = 0;
        std::vector<std::pair<Fl_Widget*, double>> bars, cards;
        for (const auto& i : items) {
            const auto& it = widgets_.at(i.widget->id);
            units += i.units;
            bars.push_back({it.bar, i.units});
            if (!first.fixed) cards.push_back({it.parts[0], i.units});
        }
        const int width = (w + gap) * units / DashboardLayout::kFull - gap;
        if (editing_) y = row(x, y, width, WidgetBar::kHeight, bars) - gap + 4;
        if (!first.fixed) y = row(x, y, width, 310, cards);
        else if (first.id == "kpi") y = row(x, y, w, 176, kpi_.items());
        else if (first.id == "machines") y = grid(x, y, w, 140, 270, single.parts);
        else y = grid(x, y, w, 84, first.id == "tiles" ? 130 : 180, single.parts);
        if (editing_)
            for (const auto& i : items) {
                const auto* bar = widgets_.at(i.widget->id).bar;
                areas_.push_back({i.widget, bar->x(), top, bar->w(), std::max<int>(WidgetBar::kHeight, y - gap - top)});
            }
    }
    return y;
}

}  // namespace im::dashboard

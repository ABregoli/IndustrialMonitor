#pragma once
#include <array>
#include <map>

#include "communication/PlcDataProvider.h"
#include "dashboard/DashboardLayout.h"
#include "dashboard/Page.h"
#include "dashboard/Presenter.h"

namespace im::dashboard {

// I quattro indicatori OEE con confronto fra turni e fra periodi.
struct KpiRow {
    std::array<ui::KpiCard*, 4> cards{};
    void create(Fl_Group& parent);
    void update(const AnalyticsResult& r, const AppConfig& c);
    std::vector<std::pair<Fl_Widget*, double>> items() const;
};

// OEE dell'ultima ora, del turno e dei periodi piu' lunghi.
struct PeriodTiles {
    std::array<ui::StatTile*, 6> tiles{};
    void create(Fl_Group& parent);
    void update(const AnalyticsResult& r, const AppConfig& c);
};

class MachineCard : public ui::CustomCard {
public:
    MachineCard(const MachineConfig& config, std::function<void(int)> open);
    void set(const MachineLive& live, double good, double warning);
    int handle(int event) override;

protected:
    void drawContent() override;

private:
    MachineConfig config_;
    MachineLive live_;
    double good_ = .85, warning_ = .65;
    std::function<void(int)> open_;
    bool hot_ = false;
};

class InsightsCard : public ui::CustomCard {
public:
    InsightsCard(std::function<void(int machineId)> select);
    void set(const std::vector<Insight>& insights);
    int handle(int event) override;

protected:
    void drawContent() override;

private:
    std::vector<Insight> insights_;
    std::function<void(int)> select_;
    int rowHeight() const;
};

// Barra sopra un riquadro durante la personalizzazione. Si trascina dal titolo.
class WidgetBar : public Fl_Group {
public:
    struct Actions {
        std::function<void(int step)> move;
        std::function<void(int units)> resize;
        std::function<void()> remove;
        std::function<void(bool released)> drag;
    };
    WidgetBar(const WidgetInfo& info, Actions actions);
    void setUnits(int units) { width_->select(units); }
    void setTarget(bool on) { if (on != target_) { target_ = on; redraw(); } }
    void resize(int x, int y, int w, int h) override;
    int handle(int event) override;
    static constexpr int kHeight = 32;

protected:
    void draw() override;

private:
    const WidgetInfo& info_;
    Actions actions_;
    ui::CustomButton *back_, *forward_, *remove_;
    ui::CustomChoice* width_;
    bool target_ = false, dragging_ = false;
};

// Pagina composta da ogni utente con i riquadri di widgetCatalog().
class DashboardPage : public Page {
public:
    explicit DashboardPage(UiContext& ctx);
    void load();  // disposizione dell'utente appena entrato
    void onSnapshot(const PlantSnapshot& s) override;
    void onAnalytics(const AnalyticsResult& r) override;

    void edit();
    void addWidget(std::string_view id);
    void save();
    void cancel();
    const DashboardLayout& dashboardLayout() const { return layout_; }
    bool editing() const { return editing_; }

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    // Creato la prima volta che serve, poi nascosto o mostrato.
    struct Widget {
        std::vector<Fl_Widget*> parts;
        std::function<void(const AnalyticsResult&, const AppConfig&)> update;
        WidgetBar* bar = nullptr;
    };
    Widget create(std::string_view id);
    Widget& widget(const WidgetInfo& info);
    void apply();  // dopo ogni modifica di layout_ o editing_
    void drag(const WidgetInfo& info, bool released);
    void rebuildMachines(const PlantSnapshot& s, const AppConfig& c);
    void showTiles(const PlantSnapshot& s, const AppConfig& c);
    void showActiveAlarms(const PlantSnapshot& s, const AppConfig& c);

    DashboardLayout layout_ = DashboardLayout::standard(), saved_ = layout_;
    bool editing_ = false, loaded_ = false;
    int generation_ = 0;  // le risposte per un utente precedente si ignorano
    std::map<std::string_view, Widget> widgets_;
    struct Area { const WidgetInfo* widget; int x, y, w, h; };
    std::vector<Area> areas_;  // posizioni sullo schermo, per il trascinamento

    ui::Label *owner_, *hint_, *empty_;
    ui::CustomButton *edit_, *add_, *reset_, *cancel_, *save_;
    ui::CustomCard* panel_;
    ui::CustomChoice* choice_;

    KpiRow kpi_;
    PeriodTiles periods_;
    std::array<ui::StatTile*, 9> tiles_{};
    ui::CustomTable* alarms_ = nullptr;
    std::vector<int> machineIds_;
    std::shared_ptr<const AppConfig> config_;  // quella delle schede mostrate
};

class MachinesPage : public Page {
public:
    explicit MachinesPage(UiContext& ctx);
    void onSnapshot(const PlantSnapshot& s) override;
    void onAnalytics(const AnalyticsResult& r) override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    void updateVisibility();
    int machineId() const { return ctx_.filters.state().machineId; }

    ui::CustomButton* back_;
    ui::CustomTable* table_;
    ui::CustomCard* tableCard_;
    ui::CustomCard* info_;
    ui::StatusIndicator* status_;
    ui::Label* infoText_;
    KpiRow kpi_;
    std::array<ui::StatTile*, 8> tiles_{};
    charts::BarChart *comparison_, *stops_;
    charts::LineChart *trend_, *production_, *speed_, *cycle_;
    charts::PieChart *states_, *losses_;
    charts::TimelineChart *stopTimeline_, *alarmTimeline_;
    int shown_ = -1;
};

class LineCard : public ui::CustomCard {
public:
    LineCard(const LineConfig& config, std::function<void(int)> select);
    void setLive(const PlantSnapshot& s, const AppConfig& c);
    void setAnalytics(const AnalyticsResult& r, const AppConfig& c);
    int handle(int event) override;
    int id() const { return config_.id; }

protected:
    void drawContent() override;

private:
    LineConfig config_;
    std::function<void(int)> select_;
    std::array<int, kStatusCount> counts_{};
    int machines_ = 0;
    OeeSums sums_;
    StopStat stops_;
    Fl_Color level_ = 0;
    bool selected_ = false;
};

class LinesPage : public Page {
public:
    explicit LinesPage(UiContext& ctx);
    void onSnapshot(const PlantSnapshot& s) override;
    void onAnalytics(const AnalyticsResult& r) override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    void rebuildCards();
    std::vector<LineCard*> cards_;
    std::shared_ptr<const AppConfig> config_;
    charts::BarChart *comparison_, *production_, *stops_;
    charts::LineChart* trend_;
};

class OeePage : public Page {
public:
    explicit OeePage(UiContext& ctx);
    void onAnalytics(const AnalyticsResult& r) override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    PeriodTiles periods_;
    charts::LineChart *trend_, *production_;
    charts::BarChart *machines_, *lines_, *shifts_;
    charts::PieChart* losses_;
    InsightsCard* insights_;
};

class AlarmsPage : public Page {
public:
    explicit AlarmsPage(UiContext& ctx);
    void onAnalytics(const AnalyticsResult& r) override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    std::array<ui::StatTile*, 8> tiles_{};
    charts::BarChart *top_, *machines_, *categories_, *shifts_, *hours_;
    charts::PieChart* severity_;
    charts::HeatmapChart* heatmap_;
    charts::TimelineChart* timeline_;
    charts::LineChart *mttr_, *mtbf_;
    ui::CustomCard* tableCard_;
    ui::CustomTable* table_;
};

class EventsPage : public Page {
public:
    explicit EventsPage(UiContext& ctx);
    void onAnalytics(const AnalyticsResult& r) override;
    void onShow() override { refresh(); }

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    static constexpr int kPageSize = 50;
    void refresh();
    void show(const AlarmPage& page);
    void restart() { offset_ = 0; refresh(); }

    ui::CustomCard* card_;
    ui::CustomInput* search_;
    ui::CustomChoice *severity_, *state_, *role_;
    ui::CustomButton *acknowledge_, *previous_, *next_;
    ui::Label* counter_;
    ui::CustomTable* table_;
    AlarmQuery query_;
    int offset_ = 0, total_ = 0;
    std::vector<AlarmEvent> events_;
};

class ReportsPage : public Page {
public:
    explicit ReportsPage(UiContext& ctx);

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    void create(ReportType type, bool pdf);
    struct Entry { ui::CustomCard* card; ui::Label* text; ui::CustomButton *pdf, *csv; };
    std::vector<Entry> entries_;
    ui::CustomCard* folderCard_;
    ui::Label* folder_;
    ui::CustomButton* open_;
};

// Collega le variabili OPC UA di un PLC ai dati di una macchina.
class MappingPage : public Page {
public:
    explicit MappingPage(UiContext& ctx);
    ~MappingPage() override;
    void onShow() override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    struct Draft {
        MachineMapping saved;  // con le modifiche in corso
        std::array<PlcDataProvider::StatusCodes, kPlcProtocols.size()> allCodes;
        std::size_t protocol = 0;  // mostrato, indice in kPlcProtocols
        bool dirty = false;
        PlcMapping& map() { return saved.*kPlcProtocols[protocol].mapping; }
        PlcDataProvider::StatusCodes& codes() { return allCodes[protocol]; }
    };
    static void onTimer(void* data);
    Draft* draft();
    int fieldCount();
    std::string* selectedNode();
    std::string fieldLabel(int index);
    void load();
    void selectMachine(int id);
    void selectProtocol(std::size_t protocol);
    void forgetPlc();
    std::string address();  // completo di protocollo
    void selectField(int index);
    void clearField();
    void connectPlc();
    void open(const std::string& address);  // cartella in cima a stack_
    void back();
    void pick(std::size_t index);
    void changed();
    void refreshValues();
    void showStatus();
    void showNodes();
    void showFields();
    void save();

    ui::CustomCard *plcCard_, *nodesCard_, *fieldsCard_, *codesCard_;
    ui::CustomChoice *machine_, *protocol_, *alarm_;
    ui::CustomInput *endpoint_, *search_, *node_;
    ui::CustomButton *connect_, *save_, *back_, *clear_, *addAlarm_;
    ui::Label *status_, *path_, *hint_, *codesHint_;
    ui::CustomTable *nodes_, *fields_;
    std::array<ui::Label*, kStatusCount> codeLabels_{};
    std::array<ui::CustomInput*, kStatusCount> codes_{};

    std::vector<Draft> drafts_;
    int machineId_ = 0, field_ = 0;
    std::string connected_;  // vuoto = non collegato
    std::vector<std::pair<std::string, std::string>> stack_{{"", "PLC"}};  // nodo e nome delle cartelle aperte
    std::vector<PlcClient::Node> list_;
    std::map<std::string, PlcClient::Value> fieldValues_;
    int generation_ = 0;  // scarta le risposte superate
    bool reading_ = false;
};

class SettingsPage : public Page {
public:
    explicit SettingsPage(UiContext& ctx);
    void onSnapshot(const PlantSnapshot& s) override;
    void onShow() override { load(); }

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    struct Field { ui::CustomInput* input = nullptr; ui::Label* label = nullptr; double min = 0, max = 0; int decimals = 0; };
    void load();
    void applySimulation();
    void applyThresholds();
    void saveNetwork(bool client);
    bool networkEdited_ = false;  // salvato ma non ancora attivo
    bool read(Field& f, double& out);
    void switchMode(RunMode mode);

    ui::CustomCard *modeCard_, *simulationCard_, *thresholdCard_, *databaseCard_, *networkCard_;
    ui::CustomButton *simulation_, *live_, *applySim_, *applyThresholds_, *backup_, *standalone_, *client_;
    ui::CustomInput *server_, *port_;
    ui::CustomChoice* scenario_;
    ui::Label *modeText_, *scenarioLabel_, *databaseText_, *networkText_;
    std::array<Field, 7> sim_;
    std::array<Field, 2> thresholds_;
};

// Macchine, linee, allarmi, turni, operatori e dati generali: solo amministratori.
class SetupPage : public Page {
public:
    explicit SetupPage(UiContext& ctx);
    void onShow() override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    enum Section : int { Machines, Lines, Alarms, Shifts, Operators, General, kSections };
    class DayPicker;
    // load porta il valore dall'elemento in modifica al campo, store viceversa (falso = non valido).
    struct Field { ui::Label* label; Fl_Widget* widget; std::function<void()> load; std::function<bool()> store; };

    void field(Section s, const char* label, Fl_Widget* widget, std::function<void()> load, std::function<bool()> store);
    ui::CustomInput* input(const char* placeholder);
    void text(Section s, const char* label, std::string& target, const char* placeholder = "");
    template <typename T>
    Fl_Widget* number(Section s, const char* label, T& target, double min, double max, int decimals = 0, double scale = 1);
    void choice(Section s, const char* label, std::vector<std::pair<int, std::string>> items, std::function<int()> get, std::function<void(int)> set);
    void flag(Section s, const char* label, bool& target, const char* yes, const char* no);

    bool discard();  // falso = l'utente vuole conservare le modifiche
    void load();
    std::vector<std::int64_t> ids(Section s) const;
    void showLists();
    void open(Section s);
    void edit(std::int64_t id);  // 0 = nuovo
    void showForm(const std::string& title);
    std::string freeCode() const;
    void duplicate();
    void showModbus();
    void save();
    void remove();
    void send(PlantSetup next, const std::string& done, std::int64_t select, bool newest);

    std::array<ui::CustomButton*, kSections> tabs_{};
    std::array<ui::CustomTable*, kSections - 1> tables_{};
    std::array<std::vector<Field>, kSections> fields_;
    ui::CustomCard *listCard_, *formCard_;
    ui::Label *denied_, *help_;
    ui::CustomButton *save_, *new_, *copy_, *remove_;
    ui::CustomChoice *lineChoice_, *protocolChoice_;
    std::array<Fl_Widget*, 4> modbus_{};

    PlantSetup setup_;  // come salvata
    // Elemento in modifica, uno per sezione.
    MachineSetup machine_;
    LineConfig line_;
    AlarmDefinition alarm_;
    ShiftConfig shift_;
    OperatorConfig operator_;
    PlantSetup plant_;

    Section section_ = Machines;
    std::array<std::int64_t, kSections> selected_{};
    bool dirty_ = false, newest_ = false;
    int user_ = -1;
};

class UsersPage : public Page {
public:
    explicit UsersPage(UiContext& ctx);
    void onShow() override;

protected:
    int layoutContent(int x, int y, int w, int h) override;

private:
    void refresh();
    void edit(int id);
    void save();
    void changePassword();

    ui::CustomCard *listCard_, *editCard_, *passwordCard_;
    ui::CustomTable* table_;
    ui::CustomInput *username_, *name_, *password_, *current_, *next_, *repeat_;
    ui::CustomChoice *role_, *active_;
    ui::CustomButton *save_, *new_, *change_;
    ui::Label *help_, *offline_;
    std::vector<User> users_;
    int editing_ = 0;
};

}  // namespace im::dashboard

#include "dashboard/MainWindow.h"

#include <FL/Fl.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_draw.H>

#include <algorithm>

#include "charts/ChartExport.h"
#include "core/Path.h"
#include "core/Time.h"
#include "logging/Log.h"

namespace im::dashboard {
using ui::Theme;

class MainWindow::LoadingOverlay : public Fl_Widget {
public:
    LoadingOverlay() : Fl_Widget(0, 0, 10, 10) {}
    void set(std::string s, bool error) { text_ = std::move(s); error_ = error; redraw(); }

protected:
    void draw() override {
        const auto& t = Theme::get();
        fl_color(t.background);
        fl_rectf(x(), y(), w(), h());
        ui::drawIcon(error_ ? ui::Icon::Bell : ui::Icon::Refresh, x() + w() / 2, y() + h() / 2 - 34, error_ ? t.critical : t.accent);
        ui::draw::textIn(text_, x() + 40, y() + h() / 2 - 14, w() - 80, 28, error_ ? t.critical : t.textPrimary, t.sizeTitle, FL_ALIGN_CENTER, true);
    }

private:
    std::string text_ = "Avvio in corso...";
    bool error_ = false;
};

MainWindow::MainWindow(PlantService& app, UserService* users, int w, int h)
    : Fl_Double_Window(w, h, "Industrial Monitor"),
      app_(app),
      filters_([this](int machine) { const auto c = app_.config(); const auto* m = c->machine(machine); return m ? m->lineId : 0; }),
      charts_(filters_),
      context_{app, filters_, charts_, [this](ui::PageId id) { navigate(id); }, [this](const std::string& m, bool e) { statusBar_->setMessage(m, e); },
               [this](const std::string& reason) { logout(reason); }, users, nullptr, [this] { updateVisiblePage(); }, {}} {
    color(Theme::get().background);
    charts_.setTheme(Theme::get().chartTheme());
    charts_.setExportHandler([this](charts::BaseChart& c, charts::ExportKind k) { exportChart(c, k); });
    const auto config = app_.config();
    const QuickRange range = quickRangeFromString(config->defaultRange);

    sidebar_ = new ui::CustomSidebar([this](ui::PageId id) { navigate(id); }, [this] { logout(""); });
    header_ = new ui::CustomHeader([this] { navigate(ui::PageId::Alarms); });
    filterBar_ = new ui::FilterBar(filters_, range);
    statusBar_ = new ui::StatusBar;
    overlay_ = new LoadingOverlay;
    pages_ = {new DashboardPage(context_), new MachinesPage(context_), new LinesPage(context_), new OeePage(context_),
              new AlarmsPage(context_), new EventsPage(context_), new ReportsPage(context_), new MappingPage(context_), new SettingsPage(context_), new SetupPage(context_), new UsersPage(context_)};
    for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{sidebar_, header_, filterBar_, statusBar_, overlay_}) add(o);
    for (auto* p : pages_) add(p);
    end();
    resizable(this);
    size_range(kMinWidth, kMinHeight);
    header_->setPlant(*config);
    filterBar_->setConfig(*config);
    filters_.setQuickRange(range);
    layout();

    filters_.subscribe([this](const FilterState&) { requestAnalytics(); });
    app_.onSnapshot = [this](PlantSnapshotPtr s) { onSnapshot(std::move(s)); };
    app_.onStatus = [this](const std::string& m, bool r) { onStatus(m, r); };
    app_.onNotice = [this](const std::string& m, bool e) { statusBar_->setMessage(m, e); };
    app_.onSessionEnded = [this](const std::string& reason) { logout(reason); };
    Fl::add_timeout(1.0, onTimer, this);
}

MainWindow::~MainWindow() {
    Fl::remove_timeout(onTimer, this);
    app_.onSnapshot = nullptr;
    app_.onStatus = nullptr;
    app_.onNotice = nullptr;
    app_.onSessionEnded = nullptr;
}

void MainWindow::setUser(const User& user, const std::string& location, DashboardStore& dashboards) {
    context_.user = user;
    context_.dashboards = &dashboards;
    loggedOut_ = false;
    logoutReason_.clear();
    sidebar_->setAvailable(ui::PageId::Setup, user.can(Permission::ManagePlant));
    sidebar_->setUser(user.name, std::string(toString(user.role)), location);
    navigate(ui::PageId::Dashboard);
    static_cast<DashboardPage&>(page(ui::PageId::Dashboard)).load();
}

void MainWindow::logout(const std::string& reason) {
    loggedOut_ = true;
    logoutReason_ = reason;
    hide();
}

int MainWindow::handle(int event) {
    // Esc non deve chiudere un sistema di supervisione.
    if (event == FL_SHORTCUT && Fl::event_key() == FL_Escape) return 1;
    return Fl_Double_Window::handle(event);
}

void MainWindow::resize(int X, int Y, int W, int H) {
    const bool changed = W != w() || H != h();
    Fl_Double_Window::resize(X, Y, W, H);
    if (changed) layout();
}

void MainWindow::layout() {
    const int side = w() < 1300 ? 176 : 206, head = 62, filter = 48, status = 26;
    const int cx = side, cw = w() - side, top = head + filter, ch = h() - top - status;
    sidebar_->resize(0, 0, side, h());
    header_->resize(cx, 0, cw, head);
    filterBar_->resize(cx, head, cw, filter);
    statusBar_->resize(cx, h() - status, cw, status);
    overlay_->resize(cx, head, cw, h() - head - status);
    // Solo la pagina visibile viene disposta; le altre quando si aprono.
    pages_[static_cast<std::size_t>(active_)]->resize(cx, top, cw, ch);
    init_sizes();
    redraw();
}

void MainWindow::navigate(ui::PageId id) {
    pages_[static_cast<std::size_t>(active_)]->hide();
    active_ = id;
    sidebar_->setActive(id);
    auto* p = pages_[static_cast<std::size_t>(id)];
    layout();
    if (!overlay_->visible()) p->show();
    p->onShow();
    updateVisiblePage();
}

void MainWindow::updateVisiblePage() {
    auto* p = pages_[static_cast<std::size_t>(active_)];
    if (snapshot_) p->onSnapshot(*snapshot_);
    if (analytics_) p->onAnalytics(*analytics_);
}

void MainWindow::onSnapshot(PlantSnapshotPtr s) {
    snapshot_ = std::move(s);
    const auto c = app_.config();
    header_->setSnapshot(*snapshot_, *c);
    sidebar_->setAlarmBadge(static_cast<int>(std::count_if(snapshot_->activeAlarms.begin(), snapshot_->activeAlarms.end(), [](const auto& a) { return !a.ack; })));
    if (visible()) pages_[static_cast<std::size_t>(active_)]->onSnapshot(*snapshot_);
}

void MainWindow::onStatus(const std::string& message, bool ready) {
    const bool error = message.rfind("Errore", 0) == 0;
    auto* p = pages_[static_cast<std::size_t>(active_)];
    if (!ready) {
        analytics_.reset();
        snapshot_.reset();
        p->hide();
        filterBar_->hide();
        overlay_->set(message, error);
        overlay_->show();
        statusBar_->setMessage(message, error);
        return;
    }
    const auto c = app_.config();
    header_->setPlant(*c);
    filterBar_->setConfig(*c);
    if (filters_.state().machineId && !c->machine(filters_.state().machineId)) filters_.selectMachine(0);
    if (filters_.state().lineId && !c->line(filters_.state().lineId)) filters_.selectLine(0);
    if (filters_.state().shiftId && !c->shift(filters_.state().shiftId)) filters_.selectShift(0);
    overlay_->hide();
    filterBar_->show();
    p->show();
    p->onShow();
    statusBar_->setMessage("Sistema pronto");
    requestAnalytics();
    redraw();
}

void MainWindow::requestAnalytics() {
    lastRequest_ = timeutil::now();
    const FilterState wanted = filters_.state();
    app_.requestAnalytics(wanted, [this, wanted](std::shared_ptr<const AnalyticsResult> r) {
        if (!(wanted == filters_.state())) return;  // nel frattempo il filtro e' cambiato
        analytics_ = std::move(r);
        ++analyticsCount_;
        statusBar_->setInfo("Analisi aggiornata alle " + timeutil::format(timeutil::now(), "%H:%M:%S") + "  ·  " + ui::number(analytics_->computeMs) + " ms");
        pages_[static_cast<std::size_t>(active_)]->onAnalytics(*analytics_);
    });
}

void MainWindow::onTimer(void* data) {
    auto* self = static_cast<MainWindow*>(data);
    self->header_->tick();
    // Gli intervalli lunghi cambiano lentamente: si ricalcolano meno spesso.
    const auto& f = self->filters_.state();
    const bool longRange = f.range == QuickRange::Last7Days || f.range == QuickRange::Last30Days;
    const TimeMs period = self->app_.config()->refreshSec * 1000LL * (longRange ? 6 : 1);
    if (self->app_.ready() && f.rolling() && timeutil::now() - self->lastRequest_ >= period) self->requestAnalytics();
    Fl::repeat_timeout(1.0, onTimer, data);
}

void MainWindow::exportChart(charts::BaseChart& chart, charts::ExportKind kind) {
    const bool png = kind == charts::ExportKind::Png;
    std::string name;
    for (char c : chart.title()) if (std::isalnum(static_cast<unsigned char>(c))) name += static_cast<char>(std::tolower(static_cast<unsigned char>(c))); else if (!name.empty() && name.back() != '_') name += '_';
    while (!name.empty() && name.back() == '_') name.pop_back();
    name += "_" + timeutil::format(timeutil::now(), "%Y%m%d_%H%M%S") + (png ? ".png" : ".csv");
    Fl_Native_File_Chooser chooser(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
    chooser.title(png ? "Esporta immagine PNG" : "Esporta dati CSV");
    chooser.filter(png ? "Immagine PNG\t*.png" : "File CSV\t*.csv");
    chooser.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
    const std::string directory = app_.exportDirectory();
    chooser.directory(directory.c_str());
    chooser.preset_file(name.c_str());
    if (chooser.show() != 0) return;
    const std::string path = chooser.filename();
    try {
        if (png) charts::chart_export::png(chart, path); else charts::chart_export::csv(chart, app_.config()->csv, path);
        statusBar_->setMessage("Grafico salvato in " + path);
    } catch (const std::exception& e) {
        statusBar_->setMessage(e.what(), true);
        log::error("export", "grafico non esportato errore={}", e.what());
    }
}

}  // namespace im::dashboard

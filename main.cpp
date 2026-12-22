// Industrial Monitor - punto di ingresso.
#include <windows.h>

#include <FL/Fl.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#include "charts/ChartExport.h"
#include "auth/LocalUsers.h"
#include "core/Application.h"
#include "core/DataDirectory.h"
#include "core/Path.h"
#include "core/Time.h"
#include "dashboard/LoginWindow.h"
#include "dashboard/MainWindow.h"
#include "export/ReportGenerator.h"
#include "logging/Log.h"
#include "network/SignIn.h"
#include "ui/FltkDispatcher.h"
#include "ui/Theme.h"

namespace {
using namespace im;

struct Options {
    std::string screenshots;  // cartella: salva un'immagine per schermata ed esce
    std::string dataDirectory;
    std::string reports;      // cartella: crea tutti i report delle ultime 24 ore ed esce
    std::string user;         // accesso senza finestra, con la password in IM_PASSWORD
    std::string trust;        // impronta del server da accettare
    bool forgetServer = false;
    int width = 0, height = 0;
};

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--screenshots") o.screenshots = next();
        else if (a == "--reports") o.reports = next();
        else if (a == "--data") o.dataDirectory = next();
        else if (a == "--user") o.user = next();
        else if (a == "--trust") o.trust = next();
        else if (a == "--forget-server") o.forgetServer = true;
        else if (a == "--size") sscanf_s(next().c_str(), "%dx%d", &o.width, &o.height);
    }
    return o;
}

template <typename Done>
bool pump(Done&& done, double seconds) {
    const TimeMs end = timeutil::now() + static_cast<TimeMs>(seconds * 1000);
    while (!done() && timeutil::now() < end) Fl::wait(0.05);
    return done();
}

// Cattura di tutte le schermate, usata per la documentazione e il controllo visivo.
int captureScreens(dashboard::MainWindow& window, const std::string& directory) {
    std::filesystem::create_directories(pathFromUtf8(directory));
    window.set_visible();  // disegnabile fuori schermo, senza aprire una finestra
    if (!pump([&] { return window.hasData(); }, 90)) return 2;
    const auto shot = [&](const std::string& name) {
        pump([] { return false; }, 0.4);  // risposte asincrone del registro e ridisegno
        charts::chart_export::widgetPng(window, pathToUtf8(pathFromUtf8(directory) / (name + ".png")));
    };
    const auto filtered = [&](auto&& change) {
        const auto count = window.analyticsCount();
        change();
        pump([&] { return window.analyticsCount() > count; }, 15);
    };
    pump([] { return false; }, 5);  // qualche secondo di dati in tempo reale
    static constexpr const char* names[] = {"dashboard", "macchine", "linee", "oee", "allarmi", "registro", "report", "variabili", "impostazioni", "stabilimento", "utenti"};
    filtered([&] { window.filters().setQuickRange(QuickRange::Last24Hours); });
    for (int i = 0; i < ui::kPageCount; ++i) {
        window.navigate(static_cast<ui::PageId>(i));
        if (static_cast<ui::PageId>(i) == ui::PageId::Mapping) pump([] { return false; }, 2);  // collegamento al PLC
        shot(names[i]);
    }
    auto& board = static_cast<dashboard::DashboardPage&>(window.page(ui::PageId::Dashboard));
    window.navigate(ui::PageId::Dashboard);
    board.edit();
    for (const char* id : {"active_alarms", "stop_timeline"}) board.addWidget(id);
    shot("dashboard_personalizza");
    board.cancel();
    filtered([&] { window.filters().selectMachine(3); });
    window.navigate(ui::PageId::Machines);
    shot("macchina_dettaglio");
    window.navigate(ui::PageId::Alarms);
    shot("allarmi_macchina");
    return 0;
}

int createReports(PlantService& app, const std::string& directory) {
    std::filesystem::create_directories(pathFromUtf8(directory));
    if (!pump([&] { return app.ready(); }, 90)) return 2;
    FilterState filter;
    filter.range = QuickRange::Last24Hours;
    int pending = 0, failures = 0;
    for (int i = 0; i < kReportTypeCount; ++i)
        for (bool pdf : {true, false}) {
            const auto type = static_cast<ReportType>(i);
            ++pending;
            app.requestReport(type, filter, pdf, pathToUtf8(pathFromUtf8(directory) / (report::fileStem(type) + (pdf ? ".pdf" : ".csv"))),
                              [&](const std::string&, const std::string& error) { --pending; if (!error.empty()) ++failures; });
        }
    return pump([&] { return pending == 0; }, 60) && failures == 0 ? 0 : 3;
}

// Password per l'uso senza interfaccia: da variabile d'ambiente, non dalla riga di comando
// che gli altri programmi possono leggere.
std::string environmentPassword() {
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, "IM_PASSWORD") != 0 || !value) return {};
    std::string s = value;
    std::free(value);
    return s;
}

// Sorgente dei dati, finestra e quanto le collega. La postazione autonoma ne usa
// uno solo per tutta l'esecuzione: la registrazione continua anche senza utenti collegati.
class Workspace {
public:
    Workspace(SignInResult* session, const AppConfig& config, const std::string& base, UserStore& store, const Options& options) : store_(store) {
        UserService* users = nullptr;
        if (session && session->status == SignInResult::Status::Server) {
            auto remote = std::make_unique<RemotePlant>(std::move(session->session), config, base, dispatcher_);
            users = remote.get();
            plant_ = std::move(remote);
        } else {
            auto local = std::make_unique<Application>(config, base, dispatcher_);
            local->setUsers(toOperators(store.users()));
            if (!config.network.client) {
                localUsers_ = std::make_unique<LocalUsers>(store, [app = local.get()](const std::vector<User>& u) { app->setUsers(toOperators(u)); });
                users = localUsers_.get();
            }
            plant_ = std::move(local);
        }
        int x, y, w, h;
        Fl::screen_work_area(x, y, w, h);
        const int ww = options.width ? options.width : std::min(1720, w * 94 / 100), wh = options.height ? options.height : std::min(980, h * 92 / 100);
        window_ = std::make_unique<dashboard::MainWindow>(*plant_, users, ww, wh);
        window_->position(x + std::max(0, (w - ww) / 2), y + std::max(28, (h - wh) / 2));
        window_->icon(LoadIconW(GetModuleHandleW(nullptr), L"IDI_APP"));
        plant_->start();
    }
    ~Workspace() {
        window_->hide();
        dispatcher_.close();  // nessuna azione verso widget in distruzione
        plant_->stop();
    }
    void signedIn(const SignInResult& r) {
        if (localUsers_) localUsers_->setCurrent(r.user.id);
        dashboards_ = std::make_unique<LocalDashboards>(store_, r.user.username, dynamic_cast<DashboardStore*>(plant_.get()),
                                                        r.status == SignInResult::Status::Offline ? "Dashboard salvata solo su questo PC: con il server collegato torna quella del server" : "Dashboard salvata");
        window_->setUser(r.user, r.status == SignInResult::Status::Server    ? "Server collegato"
                                 : r.status == SignInResult::Status::Offline ? "Locale: server assente"
                                                                             : "Postazione autonoma",
                         *dashboards_);
    }
    dashboard::MainWindow& window() { return *window_; }
    PlantService& plant() { return *plant_; }

private:
    ui::FltkDispatcher dispatcher_;
    std::unique_ptr<PlantService> plant_;
    UserStore& store_;
    std::unique_ptr<LocalUsers> localUsers_;
    std::unique_ptr<LocalDashboards> dashboards_;
    std::unique_ptr<dashboard::MainWindow> window_;  // distrutta per prima: usa tutto il resto
};

// Accesso per --reports e --screenshots, senza finestre.
SignInResult automaticSignIn(SignIn& signIn, const Options& options, bool client) {
    SignInResult r;
    if (options.user.empty() && !client) {
        r.status = SignInResult::Status::Local;
        r.user.name = "Riga di comando";
        r.user.role = Role::Administrator;
        return r;
    }
    const std::string password = environmentPassword();
    r = signIn.attempt(options.user, password);
    if (r.status == SignInResult::Status::TrustRequired && r.fingerprint == options.trust) {
        signIn.trust(r.fingerprint);
        r = signIn.attempt(options.user, password);
    }
    if (r.status == SignInResult::Status::TrustRequired) r.message = "Server sconosciuto: indicare l'impronta con --trust";
    if (r.status == SignInResult::Status::TrustRequired || r.status == SignInResult::Status::CreateUser) r.status = SignInResult::Status::Failed;
    return r;
}

int run(int argc, char** argv) {
    const Options options = parse(argc, argv);
    const auto exe = executableDirectory();
    const auto baseDir = prepareDataDirectory(options.dataDirectory);
    const std::string base = pathToUtf8(baseDir);
    const AppConfig config = loadConfig(pathToUtf8(baseDir / "config"));
    log::initialize({pathToUtf8(baseDir / pathFromUtf8(config.logPath)), config.logLevel, static_cast<std::size_t>(config.logMaxFileSizeMb), static_cast<std::size_t>(config.logMaxFiles)});
    log::info("app", "avvio versione={} modalita={}", IM_VERSION, config.network.client ? "client" : "autonoma");
    ui::Theme::load(pathToUtf8(exe / "resources" / "themes" / (config.theme + ".json")));

    const bool client = config.network.client;
    const auto dataDir = baseDir / pathFromUtf8(config.dataPath);
    std::filesystem::create_directories(dataDir);
    UserStore store(pathToUtf8(dataDir / SignIn::storeName(client)));
    SignIn signIn(config, store);
    if (options.forgetServer) {
        store.setSetting(SignIn::trustKey(signIn.address()), "");
        log::info("app", "impronta del server dimenticata server={}", signIn.address().label());
        log::shutdown();
        return 0;
    }

    int result = 0;
    std::string message;
    std::unique_ptr<Workspace> workspace;
    if (!client) workspace = std::make_unique<Workspace>(nullptr, config, base, store, options);
    if (!options.screenshots.empty() || !options.reports.empty()) {
        SignInResult r = automaticSignIn(signIn, options, client);
        if (r.status == SignInResult::Status::Failed) {
            log::error("app", "accesso non riuscito: {}", r.message);
            result = 4;
        } else {
            if (!workspace) workspace = std::make_unique<Workspace>(&r, config, base, store, options);
            workspace->signedIn(r);
            if (!options.reports.empty()) result = createReports(workspace->plant(), options.reports);
            if (result == 0 && !options.screenshots.empty()) {
                result = captureScreens(workspace->window(), options.screenshots);
                dashboard::LoginWindow login(signIn, store, client, "");
                login.set_visible();
                const auto directory = pathFromUtf8(options.screenshots);
                charts::chart_export::widgetPng(login, pathToUtf8(directory / "accesso.png"));
                login.showCreate("Primo avvio: creare l'amministratore di questa postazione. Gli altri utenti si aggiungono dalla pagina Utenti.");
                charts::chart_export::widgetPng(login, pathToUtf8(directory / "primo_utente.png"));
            }
        }
    } else {
        for (;;) {
            SignInResult r;
            if (!dashboard::LoginWindow(signIn, store, client, message).run(r)) break;
            if (!workspace) workspace = std::make_unique<Workspace>(&r, config, base, store, options);
            workspace->signedIn(r);
            auto& window = workspace->window();
            window.show();
            Fl::run();
            if (!window.loggedOut()) break;
            message = window.logoutReason();
            if (client) workspace.reset();
        }
    }
    workspace.reset();
    log::shutdown();
    return result;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        im::log::error("app", "errore fatale: {}", e.what());
        im::log::shutdown();
        fl_alert("Industrial Monitor non può avviarsi.\n\n%s", e.what());
        return 1;
    }
}

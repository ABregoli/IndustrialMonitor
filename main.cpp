// Industrial Monitor - punto di ingresso.
#include <windows.h>

#include <FL/Fl.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include "charts/ChartExport.h"
#include "core/Application.h"
#include "core/Path.h"
#include "core/Time.h"
#include "dashboard/MainWindow.h"
#include "export/ReportGenerator.h"
#include "logging/Log.h"
#include "ui/FltkDispatcher.h"
#include "ui/Theme.h"

namespace {
using namespace im;

std::filesystem::path executableDirectory() {
    std::wstring buffer(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(n);
    return std::filesystem::path(buffer).parent_path();
}

// Dati accanto all'eseguibile (installazione portatile) oppure, se la cartella
// non e' scrivibile (es. Programmi), in %LOCALAPPDATA%.
std::filesystem::path writableDirectory(const std::filesystem::path& preferred) {
    const auto probe = preferred / ".write_test";
    {
        std::ofstream out(probe);
        if (out) {
            out.close();
            std::error_code ec;
            std::filesystem::remove(probe, ec);
            return preferred;
        }
    }
    wchar_t local[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return preferred;
    const auto dir = std::filesystem::path(local) / "IndustrialMonitor";
    std::filesystem::create_directories(dir);
    return dir;
}

struct Options {
    std::string screenshots;  // cartella: salva un'immagine per schermata ed esce
    std::string dataDirectory;
    std::string reports;      // cartella: crea tutti i report delle ultime 24 ore ed esce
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
    static constexpr const char* names[] = {"dashboard", "macchine", "linee", "oee", "allarmi", "registro", "report", "impostazioni"};
    filtered([&] { window.filters().setQuickRange(QuickRange::Last24Hours); });
    for (int i = 0; i < ui::kPageCount; ++i) {
        window.navigate(static_cast<ui::PageId>(i));
        shot(names[i]);
    }
    filtered([&] { window.filters().selectMachine(3); });
    window.navigate(ui::PageId::Machines);
    shot("macchina_dettaglio");
    window.navigate(ui::PageId::Alarms);
    shot("allarmi_macchina");
    return 0;
}

int createReports(Application& app, const std::string& directory) {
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

int run(int argc, char** argv) {
    const Options options = parse(argc, argv);
    const auto exe = executableDirectory();
    const auto base = std::filesystem::absolute(options.dataDirectory.empty() ? writableDirectory(exe) : pathFromUtf8(options.dataDirectory)).make_preferred();

    // Al primo avvio la configurazione di fabbrica viene copiata nella cartella dati.
    const auto configDir = base / "config";
    if (configDir != exe / "config") {
        std::filesystem::create_directories(configDir);
        std::filesystem::copy(exe / "config", configDir, std::filesystem::copy_options::skip_existing);
    }
    AppConfig config = loadConfig(pathToUtf8(configDir));
    log::initialize({pathToUtf8(base / pathFromUtf8(config.logPath)), config.logLevel, static_cast<std::size_t>(config.logMaxFileSizeMb), static_cast<std::size_t>(config.logMaxFiles)});
    log::info("app", "avvio versione={}", IM_VERSION);
    ui::Theme::load(pathToUtf8(exe / "resources" / "themes" / (config.theme + ".json")));

    int result = 0;
    {
        ui::FltkDispatcher dispatcher;
        Application app(std::move(config), pathToUtf8(base), dispatcher);
        int x, y, w, h;
        Fl::screen_work_area(x, y, w, h);
        const int ww = options.width ? options.width : std::min(1720, w * 94 / 100), wh = options.height ? options.height : std::min(980, h * 92 / 100);
        dashboard::MainWindow window(app, ww, wh);
        window.position(x + std::max(0, (w - ww) / 2), y + std::max(28, (h - wh) / 2));
        window.icon(LoadIconW(GetModuleHandleW(nullptr), L"IDI_APP"));
        const bool interactive = options.screenshots.empty() && options.reports.empty();
        if (interactive) window.show();
        app.start();
        if (interactive) result = Fl::run();
        if (!options.reports.empty()) result = createReports(app, options.reports);
        if (result == 0 && !options.screenshots.empty()) result = captureScreens(window, options.screenshots);
        window.hide();
        dispatcher.close();  // nessuna azione verso widget in distruzione
        app.stop();
    }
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

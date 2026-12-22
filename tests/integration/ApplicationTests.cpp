#include <gtest/gtest.h>

#include <fstream>

#include "../TestSupport.h"
#include "core/Application.h"
#include "oee/OeeCalculator.h"

using namespace im;

namespace {
class FakeLiveProvider : public IDataProvider {
public:
    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override { return "Fake"; }
    void connect() override {}
    void disconnect() override {}
    AcquisitionSnapshot read() override {
        AcquisitionSnapshot s{timeutil::now(), true, {}};
        MachineSample m;
        m.machineId = 1; m.online = true; m.status = MachineStatus::Running;
        m.goodCount = m.totalCount = ++count_;
        s.samples.push_back(m);
        return s;
    }

private:
    std::uint64_t count_ = 0;
};

struct ApplicationTest : ::testing::Test {
    test::TempDir dir;
    test::QueueDispatcher ui;
    AppConfig config;
    PlantSnapshotPtr last;
    bool ready = false;
    std::string message;

    void SetUp() override {
        std::filesystem::create_directory(pathFromUtf8(dir.file("config")));
        std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.file("config")));
        config = loadConfig(dir.file("config"));
        config.simulation.historyDays = 2;
        config.simulation.updateIntervalMs = 50;
        config.pollIntervalMs = 50;
        config.liveIntervalSec = 5;
    }
    std::unique_ptr<Application> make() {
        ready = false;
        auto a = std::make_unique<Application>(config, dir.str(), ui, [](const AppConfig&) { return std::make_unique<FakeLiveProvider>(); });
        a->onSnapshot = [this](PlantSnapshotPtr s) { last = s; };
        a->onStatus = [this](const std::string& m, bool r) { message = m; ready = r; };
        a->start();
        return a;
    }
    std::shared_ptr<const AnalyticsResult> analyse(Application& a, const FilterState& f) {
        std::shared_ptr<const AnalyticsResult> r;
        a.requestAnalytics(f, [&](auto x) { r = x; });
        EXPECT_TRUE(ui.waitUntil([&] { return r != nullptr; }));
        return r;
    }
};
}  // namespace

TEST_F(ApplicationTest, SimulationEndToEnd) {
    auto app = make();
    ASSERT_TRUE(ui.waitUntil([&] { return ready && last; })) << message;
    EXPECT_EQ(last->machines.size(), 10u);
    EXPECT_TRUE(last->connected);

    const auto r = analyse(*app, {.range = QuickRange::Last24Hours});
    EXPECT_GT(r->trend.size(), 50u);
    EXPECT_GT(*oee::compute(r->total).oee, 0.4);
    EXPECT_GT(r->alarms.total, 10);
    EXPECT_FALSE(r->insights.empty());
    // Senza filtri, la somma delle macchine e delle linee coincide con il totale.
    OeeSums m, l;
    for (const auto& [id, s] : r->byMachine) m += s;
    for (const auto& [id, s] : r->byLine) l += s;
    EXPECT_NEAR(m.total, r->total.total, 0.1);
    EXPECT_NEAR(l.operatingS, r->total.operatingS, 0.1);

    for (int t = 0; t < kReportTypeCount; ++t)
        for (bool pdf : {true, false}) {
            std::string error = "?";
            const auto path = dir.file("report" + std::to_string(t) + (pdf ? ".pdf" : ".csv"));
            app->requestReport(static_cast<ReportType>(t), {.range = QuickRange::Last24Hours}, pdf, path, [&](const auto&, const auto& e) { error = e; });
            ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
            EXPECT_EQ(error, "");
            EXPECT_GT(std::filesystem::file_size(pathFromUtf8(path)), 200u);
        }

    bool saved = false;
    app->backupDatabase(dir.file("copia.db"), [&](const auto&, const auto& e) { saved = e.empty(); });
    EXPECT_TRUE(ui.waitUntil([&] { return saved; }));
    app->stop();
}

TEST_F(ApplicationTest, RestartResumesWithoutDuplicatingHistory) {
    make()->stop();  // arresto durante l'avvio: non deve bloccarsi
    std::int64_t before = 0;
    double shiftTotal = 0;
    {
        auto app = make();
        ASSERT_TRUE(ui.waitUntil([&] { return ready && last; }));
        for (const auto& m : last->machines) shiftTotal += m.shift.total;
        app->stop();
        Database db(app->databasePath(RunMode::Simulation), Database::Access::ReadOnly);
        before = Repository(db).productionRecordCount();
        auto st = db.prepare("SELECT (SELECT COUNT(*) FROM MachineStates WHERE ts_end IS NULL)+(SELECT COUNT(*) FROM AlarmEvents WHERE ts_end IS NULL)");
        ASSERT_TRUE(st.step());
        EXPECT_EQ(st.integer(0), 0);  // un arresto regolare chiude tutti gli eventi
    }
    last.reset();
    auto app = make();
    ASSERT_TRUE(ui.waitUntil([&] { return ready && last; }));
    double resumed = 0;
    for (const auto& m : last->machines) resumed += m.shift.total;
    app->stop();
    Database db(app->databasePath(RunMode::Simulation), Database::Access::ReadOnly);
    EXPECT_LT(Repository(db).productionRecordCount() - before, 100);
    // Uguaglianza esatta non attesa solo se fra i due avvii cambia il turno.
    EXPECT_GE(resumed + 1, shiftTotal);
}

TEST_F(ApplicationTest, SwitchingToLiveUsesADifferentSourceAndDatabase) {
    auto app = make();
    ASSERT_TRUE(ui.waitUntil([&] { return ready && last; }));
    app->setMode(RunMode::Live);
    ASSERT_TRUE(ui.waitUntil([&] { return last->mode == RunMode::Live && last->plantShift.total > 5; }));
    EXPECT_EQ(last->statusCounts[static_cast<int>(MachineStatus::Offline)], 9);
    app->stop();
    Database db(app->databasePath(RunMode::Live), Database::Access::ReadOnly);
    auto st = db.prepare("SELECT COUNT(DISTINCT machine_id),SUM(total_count) FROM ProductionRecords WHERE total_count>0");
    ASSERT_TRUE(st.step());
    EXPECT_EQ(st.integer(0), 1);  // nessun dato simulato nel database reale
    EXPECT_EQ(loadConfig(dir.file("config")).mode, RunMode::Live);
}

TEST_F(ApplicationTest, AcknowledgeAndLiveParameterChange) {
    config.simulation.alarmRateMultiplier = 100;
    config.simulation.machineCount = 60;  // con 10 macchine a volte nessun allarme compariva entro il tempo massimo
    config.simulation.historyDays = 0;    // lo storico di 60 macchine in Debug occupava quasi tutto il tempo massimo
    auto app = make();
    ASSERT_TRUE(ui.waitUntil([&] {
        if (!ready || !last) return false;
        for (const auto& a : last->activeAlarms) if (!a.ack) return true;
        return false;
    }));
    std::int64_t id = 0;
    for (const auto& a : last->activeAlarms) if (!a.ack) id = a.id;
    app->acknowledgeAlarm(id, 4);
    EXPECT_TRUE(ui.waitUntil([&] {
        for (const auto& a : last->activeAlarms) if (a.id == id) return a.ack.has_value() && a.operatorId > 0;
        return true;  // risolto nel frattempo
    }));
    auto sim = app->config()->simulation;
    sim.machineCount = 12;
    app->setSimulation(sim);
    EXPECT_TRUE(ui.waitUntil([&] { return last->machines.size() == 12; }));
    app->stop();
}

TEST_F(ApplicationTest, PlantSetupIsUsedAtOnce) {
    config.simulation.historyDays = 0;
    auto app = make();
    ASSERT_TRUE(ui.waitUntil([&] { return ready && last; })) << message;
    const auto fetch = [&] {
        std::optional<PlantSetup> s;
        app->requestSetup([&](PlantSetup x, const std::string&) { s = std::move(x); });
        EXPECT_TRUE(ui.waitUntil([&] { return s.has_value(); }));
        return *s;
    };
    const auto save = [&](const PlantSetup& s) {
        std::string error = "?";
        app->saveSetup(s, [&](const std::string& e) { error = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return error != "?"; }));
        return error;
    };
    const auto original = fetch();
    auto s = original;
    s.lines.push_back({0, "Linea D", ""});
    auto m = s.machines[0];
    m.config.id = 0;
    m.config.code = "N1";
    s.machines.push_back(m);
    s.machines.erase(s.machines.begin() + 1);
    ASSERT_EQ(save(s), "");
    ASSERT_TRUE(ui.waitUntil([&] { return last->machines.size() == 10 && last->machines.back().machineId == 11; }));
    EXPECT_EQ(app->config()->machine(2), nullptr);
    EXPECT_EQ(app->config()->lines.size(), 4u);

    // Chi parte da dati superati non cancella le modifiche di un altro.
    EXPECT_NE(save(original).find("nel frattempo"), std::string::npos);
    // Un protocollo senza variabili fermerebbe la modalita' LIVE.
    s = fetch();
    s.machines[0].config.protocol = "opc_ua";
    EXPECT_NE(save(s).find("Variabili PLC"), std::string::npos);
    EXPECT_EQ(app->config()->machines.size(), 10u);

    // Lo storico delle macchine rimaste resta leggibile e il riavvio riparte dagli stessi dati.
    EXPECT_FALSE(analyse(*app, {.range = QuickRange::Last24Hours})->byMachine.contains(2));
    app->stop();
    EXPECT_NE(loadConfig(config.directory).machine(11), nullptr);
}

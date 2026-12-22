#include <gtest/gtest.h>

#include <thread>

#include "../TestSupport.h"
#include "analytics/Analytics.h"
#include "database/DatabaseWorker.h"

using namespace im;
using timeutil::fromLocal;

namespace {
struct DatabaseTest : ::testing::Test {
    test::TempDir dir;
    std::string path = dir.file("prova à.db");  // percorso non ASCII
    AppConfig config = loadConfig(IM_CONFIG_DIR);
    std::unique_ptr<Database> db = std::make_unique<Database>(path, Database::Access::ReadWrite);
    void SetUp() override {
        migrate(*db);
        Repository(*db).syncConfiguration(config, config.machines);
    }
    ProductionRecord record(int machine, TimeMs start, double good = 10, double scrap = 1) const {
        ProductionRecord r;
        r.machineId = machine; r.shiftId = 1; r.shiftDate = 20260311; r.start = start; r.end = start + 60'000;
        r.sums.plannedS = 60; r.sums.operatingS = 50; r.sums.stoppedS = 10; r.sums.idealS = 44;
        r.sums.good = good; r.sums.scrap = scrap; r.sums.total = good + scrap;
        return r;
    }
    AlarmEvent alarm(std::int64_t id, int machine, int code, TimeMs start) const {
        AlarmEvent e;
        e.id = id; e.machineId = machine; e.code = code; e.start = start; e.shiftId = 1;
        for (const auto& d : config.alarms) if (d.code == code) { e.description = d.description; e.category = d.category; e.severity = d.severity; e.causesStop = d.causesStop; }
        return e;
    }
    TimeMs t0 = fromLocal(2026, 3, 11, 8);
};
}  // namespace

TEST_F(DatabaseTest, MigrationsAreIdempotent) {
    EXPECT_EQ(migrate(*db), latestSchemaVersion());
    db->exec("PRAGMA user_version=999");
    EXPECT_THROW(migrate(*db), DatabaseError);
}

TEST_F(DatabaseTest, HourlyRollupMatchesRawRecords) {
    Repository repo(*db);
    for (int m = 1; m <= 3; ++m) for (int i = 0; i < 150; ++i) repo.insertProduction(record(m, t0 + i * 60'000, i % 7, i % 3));
    const auto total = [&](bool hourly) { OeeSums s; for (const auto& g : repo.groupedSums(t0, t0 + timeutil::kDay, timeutil::kHour, 0, hourly)) s += g.sums; return s; };
    EXPECT_DOUBLE_EQ(total(false).total, total(true).total);
    EXPECT_DOUBLE_EQ(total(false).operatingS, total(true).operatingS);
    auto st = db->prepare("SELECT availability,quality FROM OEERecords LIMIT 1");
    ASSERT_TRUE(st.step());
    EXPECT_NEAR(st.real(0), 50.0 / 60.0, 1e-9);
}

TEST_F(DatabaseTest, InvalidRecordsAreRejected) {
    Repository repo(*db);
    auto r = record(1, t0);
    r.sums.total = 99;
    EXPECT_THROW(repo.insertProduction(r), std::invalid_argument);
    r = record(1, t0);
    r.end = r.start;
    EXPECT_THROW(repo.insertProduction(r), std::invalid_argument);
    EXPECT_THROW(db->exec("INSERT INTO MachineStates(machine_id,status,ts_start) VALUES(9999,0,1)"), DatabaseError);  // chiave esterna
}

TEST_F(DatabaseTest, TransactionRollsBackOnError) {
    EXPECT_THROW(db->transaction([&] {
        Repository(*db).insertProduction(record(1, t0));
        throw std::runtime_error("x");
    }), std::runtime_error);
    EXPECT_EQ(Repository(*db).productionRecordCount(), 0);
}

TEST_F(DatabaseTest, WorkerKeepsValidRecordsOfABadBatch) {
    DatabaseWorker w(std::move(db), 50);
    w.write(record(1, t0));
    w.write(record(1, t0));  // duplicato: viola UNIQUE
    w.write(record(1, t0 + 60'000));
    w.stop();
    EXPECT_EQ(w.failedWrites(), 1u);
    Database r(path, Database::Access::ReadOnly);
    EXPECT_EQ(Repository(r).productionRecordCount(), 2);
}

TEST_F(DatabaseTest, ReaderWorksWhileWriterIsActive) {
    DatabaseWorker w(std::move(db), 10);
    std::thread writer([&] { for (int i = 0; i < 3000; ++i) w.write(record(1 + i % 10, t0 + i / 10 * 60'000)); });
    Database r(path, Database::Access::ReadOnly);
    Repository repo(r);
    std::int64_t last = 0;
    for (int i = 0; i < 50; ++i) {
        const auto n = repo.productionRecordCount();
        EXPECT_GE(n, last);
        last = n;
    }
    writer.join();
    w.stop();
    EXPECT_EQ(repo.productionRecordCount(), 3000);
}

TEST_F(DatabaseTest, DanglingEventsAreClosedAtLastRecord) {
    Repository repo(*db);
    repo.insertProduction(record(1, t0));
    repo.upsertState({1, 1, MachineStatus::Running, StopReason::None, t0 - 1000, std::nullopt});
    repo.upsertAlarm(alarm(1, 1, 105, t0 + 120'000));
    repo.closeDangling();
    EXPECT_EQ(repo.states(t0 - 5000, t0 + timeutil::kHour)[0].end, t0 + 60'000);
    EXPECT_EQ(repo.alarms(t0, t0 + timeutil::kHour, 0)[0].end, t0 + 120'000);
}

TEST_F(DatabaseTest, AlarmPageFiltersSortsAndPages) {
    Repository repo(*db);
    for (int i = 0; i < 25; ++i) {
        auto e = alarm(i + 1, 1 + i % 3, i % 2 ? 105 : 113, t0 + i * 1000);
        if (i < 20) e.end = e.start + (i + 1) * 1000;
        if (i < 22) { e.ack = e.start; e.operatorId = 2; }
        repo.upsertAlarm(e);
    }
    AlarmQuery q;
    q.from = t0; q.to = t0 + timeutil::kDay; q.limit = 10;
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 25);
    EXPECT_EQ(repo.alarmPage(q, q.to).events.front().id, 25);
    q.offset = 20;
    EXPECT_EQ(repo.alarmPage(q, q.to).events.size(), 5u);
    q.offset = 0;
    q.text = "inceppamento";
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 12);
    q.text = "M02";
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 8);
    q.text = "100%";  // i caratteri jolly sono testo
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 0);
    q.text.clear();
    q.state = 0;
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 3);
    q.state = 2; q.sort = AlarmSort::Duration; q.descending = true;
    EXPECT_EQ(repo.alarmPage(q, q.to).events.front().id, 20);
    for (int s = 0; s <= static_cast<int>(AlarmSort::Operator); ++s) { q.sort = static_cast<AlarmSort>(s); EXPECT_NO_THROW(repo.alarmPage(q, q.to)); }
}

TEST_F(DatabaseTest, BackupIsACompleteDatabase) {
    Repository(*db).insertProduction(record(1, t0));
    const auto copy = dir.file("copia.db");
    db->backupTo(copy);
    Database b(copy, Database::Access::ReadOnly);
    EXPECT_EQ(b.integrityCheck(), "ok");
    EXPECT_EQ(Repository(b).productionRecordCount(), 1);
    EXPECT_THROW(db->backupTo(dir.file("manca/copia.db")), DatabaseError);
}

TEST_F(DatabaseTest, PurgeRemovesOnlyOldData) {
    Repository repo(*db);
    repo.insertProduction(record(1, t0));
    repo.insertProduction(record(1, t0 + 10 * timeutil::kDay));
    repo.purgeBefore(t0 + timeutil::kDay);
    EXPECT_EQ(repo.productionRecordCount(), 1);
}

// Requisito: 100.000 record storici senza compromettere la fluidita'.
TEST_F(DatabaseTest, AnalyticsOn100kRecordsIsFast) {
    constexpr int kSteps = 10'000;
    const TimeMs end = fromLocal(2026, 3, 11, 8), start = end - kSteps * 300'000LL;
    db->transaction([&] {
        Repository repo(*db);
        for (int i = 0; i < kSteps; ++i)
            for (int m = 1; m <= 10; ++m) { auto r = record(m, start + i * 300'000LL); r.end = r.start + 300'000; repo.insertProduction(r); }
    });
    Repository repo(*db);
    ASSERT_EQ(repo.productionRecordCount(), 100'000);
    FilterState f;
    f.range = QuickRange::Last30Days;
    const auto r = analytics::compute(repo, config, ShiftCalendar(config.shifts), f, end);
    EXPECT_LE(r.trend.size(), 131u);
    EXPECT_EQ(r.total.total, 30 * 288 * 10 * 11);
#ifdef NDEBUG
    EXPECT_LT(r.computeMs, 500);
#endif
    RecordProperty("computeMs", static_cast<int>(r.computeMs));
}

TEST_F(DatabaseTest, FilterDimensionsAreConsistent) {
    Repository repo(*db);
    for (int m = 1; m <= 10; ++m) for (int i = 0; i < 60; ++i) repo.insertProduction(record(m, t0 + i * 60'000));
    FilterState f;
    f.range = QuickRange::Custom;
    f.customFrom = t0; f.customTo = t0 + timeutil::kHour;
    const ShiftCalendar cal(config.shifts);
    const auto all = analytics::compute(repo, config, cal, f, f.customTo);
    EXPECT_EQ(all.byMachine.size(), 10u);
    EXPECT_EQ(all.total.total, 6600);
    f.machineId = 3;
    const auto one = analytics::compute(repo, config, cal, f, f.customTo);
    EXPECT_EQ(one.total.total, 660);
    EXPECT_EQ(one.byMachine.size(), 10u);  // il confronto continua a mostrare le altre macchine
    f = {.lineId = 2, .range = QuickRange::Custom, .customFrom = t0, .customTo = t0 + timeutil::kHour};
    EXPECT_EQ(analytics::compute(repo, config, cal, f, f.customTo).total.total, 1980);
    f.shiftId = 2;
    EXPECT_EQ(analytics::compute(repo, config, cal, f, f.customTo).total.total, 0);
}

TEST_F(DatabaseTest, AlarmChainsStayTogetherAndInOrder) {
    Repository repo(*db);
    const auto add = [&](std::int64_t id, int machine, std::int64_t cause, int sequence) {
        auto e = alarm(id, machine, 105, t0 + id * 1000);
        e.causeId = cause;
        e.sequence = sequence;
        repo.upsertAlarm(e);
    };
    add(1, 1, 0, 1); add(2, 2, 0, 1); add(3, 1, 1, 2); add(4, 2, 2, 2); add(5, 1, 1, 3);
    AlarmQuery q;
    q.from = t0; q.to = t0 + timeutil::kHour;
    const auto ids = [&] { std::vector<std::int64_t> v; for (const auto& e : repo.alarmPage(q, q.to).events) v.push_back(e.id); return v; };
    EXPECT_EQ(ids(), (std::vector<std::int64_t>{2, 4, 1, 3, 5}));
    q.descending = false;
    EXPECT_EQ(ids(), (std::vector<std::int64_t>{1, 3, 5, 2, 4}));
    q.causesOnly = true;
    EXPECT_EQ(repo.alarmPage(q, q.to).totalCount, 2);
    const auto stored = repo.alarms(t0, q.to, 0);
    EXPECT_EQ(stored[4].causeId, 1);
    EXPECT_EQ(stored[4].sequence, 3);
}

TEST_F(DatabaseTest, AlarmsOfAnOlderVersionBecomeCauses) {
    db->exec("ALTER TABLE AlarmEvents DROP COLUMN cause_id; ALTER TABLE AlarmEvents DROP COLUMN sequence; PRAGMA user_version=2;"
             "INSERT INTO AlarmEvents(id,machine_id,code,description,category,severity,causes_stop,shift_id,ts_start) VALUES(7,1,105,'x','y',1,1,1," + std::to_string(t0) + ")");
    EXPECT_EQ(migrate(*db), latestSchemaVersion());
    const auto stored = Repository(*db).alarms(t0, t0 + 1, 0);
    ASSERT_EQ(stored.size(), 1u);
    EXPECT_TRUE(stored[0].isCause());
    EXPECT_EQ(stored[0].sequence, 1);
}

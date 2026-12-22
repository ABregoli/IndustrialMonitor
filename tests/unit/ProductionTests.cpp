#include <gtest/gtest.h>

#include "../TestSupport.h"
#include "core/DataProcessor.h"
#include "core/Time.h"
#include "database/Repository.h"
#include "production/ProductionManager.h"

using namespace im;
using timeutil::fromLocal;

namespace {
MachineSample sample(MachineStatus st, std::uint64_t good, std::uint64_t scrap = 0) {
    MachineSample s;
    s.machineId = 1;
    s.online = st != MachineStatus::Offline;
    s.status = st;
    s.goodCount = good;
    s.scrapCount = scrap;
    s.totalCount = good + scrap;
    return s;
}

struct Fixture : ::testing::Test {
    ShiftCalendar calendar{test::threeShifts()};
    std::vector<ProductionRecord> records;
    ProductionManager make(MachineConfig m = test::machine(1)) {
        return ProductionManager({std::move(m)}, calendar, 60, 15, [this](const auto& r) { records.push_back(r); });
    }
    OeeSums sum() const { OeeSums s; for (const auto& r : records) s += r.sums; return s; }
    TimeMs t0 = fromLocal(2026, 3, 11, 8);
};
using Production = Fixture;
}  // namespace

TEST_F(Production, AccumulatesTimeAndPieces) {
    auto p = make();
    for (int i = 0; i <= 12; ++i) p.process(sample(MachineStatus::Running, 100 + static_cast<std::uint64_t>(i), 5), t0 + i * 10'000);
    p.flushAll();
    ASSERT_EQ(records.size(), 2u);
    EXPECT_DOUBLE_EQ(sum().plannedS, 120);
    EXPECT_DOUBLE_EQ(sum().operatingS, 120);
    EXPECT_DOUBLE_EQ(sum().total, 12);  // il valore iniziale dei contatori non e' produzione
    EXPECT_DOUBLE_EQ(sum().idealS, 120);
    for (const auto& r : records) EXPECT_EQ(validate(r), "");
}

TEST_F(Production, CounterResetKeepsNewPieces) {
    auto p = make();
    p.process(sample(MachineStatus::Running, 5000), t0);
    p.process(sample(MachineStatus::Running, 3), t0 + 10'000);
    p.flushAll();
    EXPECT_DOUBLE_EQ(sum().total, 3);
}

TEST_F(Production, ImplausibleJumpAndIncoherentCountersAreRejected) {
    auto p = make();
    p.process(sample(MachineStatus::Running, 0), t0);
    p.process(sample(MachineStatus::Running, 1'000'000), t0 + 10'000);
    auto bad = sample(MachineStatus::Running, 1'000'001);
    bad.totalCount = 7;
    p.process(bad, t0 + 20'000);
    p.process(sample(MachineStatus::Running, 1'000'002), t0 + 30'000);
    p.flushAll();
    EXPECT_DOUBLE_EQ(sum().total, 2);
}

TEST_F(Production, LongGapIsMissingDataNotRunTime) {
    auto p = make();
    p.process(sample(MachineStatus::Running, 0), t0);
    p.process(sample(MachineStatus::Running, 0), t0 + 600'000);
    p.flushAll();
    EXPECT_DOUBLE_EQ(sum().plannedS, 0);
    EXPECT_DOUBLE_EQ(sum().offlineS, 600);
}

TEST_F(Production, OfflineCanCountAsDowntime) {
    auto m = test::machine(1);
    m.oee.offlineIsDowntime = true;
    auto p = make(m);
    p.process(sample(MachineStatus::Offline, 0), t0);
    p.process(sample(MachineStatus::Offline, 0), t0 + 10'000);
    p.flushAll();
    EXPECT_DOUBLE_EQ(sum().plannedS, 10);
    EXPECT_DOUBLE_EQ(sum().operatingS, 0);
}

TEST_F(Production, MaintenanceFollowsMachineSetting) {
    for (bool planned : {true, false}) {
        records.clear();
        auto m = test::machine(1);
        m.oee.maintenanceIsPlanned = planned;
        auto p = make(m);
        p.process(sample(MachineStatus::Maintenance, 0), t0);
        p.process(sample(MachineStatus::Maintenance, 0), t0 + 10'000);
        p.flushAll();
        EXPECT_DOUBLE_EQ(sum().plannedS, planned ? 0 : 10);
        EXPECT_DOUBLE_EQ(sum().maintenanceS, 10);
    }
}

TEST_F(Production, ShiftChangeSplitsRecordAndResetsTotals) {
    auto p = make();
    const TimeMs change = fromLocal(2026, 3, 11, 14);
    p.process(sample(MachineStatus::Running, 0), change - 4'000);
    p.process(sample(MachineStatus::Running, 0), change + 6'000);
    p.flushAll();
    ASSERT_EQ(records.size(), 2u);
    EXPECT_EQ(records[0].shiftId, 1);
    EXPECT_DOUBLE_EQ(records[0].sums.operatingS, 4);
    EXPECT_EQ(records[1].shiftId, 2);
    EXPECT_DOUBLE_EQ(p.shiftSums(1).operatingS, 6);
}

TEST_F(Production, PlannedCountReachesTargetOverTheShift) {
    auto p = make();
    const TimeMs start = fromLocal(2026, 3, 11, 6);
    for (TimeMs t = start; t < start + 8 * timeutil::kHour; t += 10'000) p.process(sample(MachineStatus::Running, 0), t);
    EXPECT_NEAR(p.shiftSums(1).plannedCount, 1000, 1);
}

TEST_F(Production, IgnoresBackwardClock) {
    auto p = make();
    p.process(sample(MachineStatus::Running, 0), t0);
    p.process(sample(MachineStatus::Running, 1), t0 - 5'000);
    p.process(sample(MachineStatus::Running, 1), t0 + 10'000);
    p.flushAll();
    EXPECT_DOUBLE_EQ(sum().operatingS, 10);
    EXPECT_DOUBLE_EQ(sum().total, 1);
}

TEST(MachineManager, EmitsOnlyTransitions) {
    std::vector<StateRecord> out;
    MachineManager m({test::machine(1)}, 1, [&](const auto& r) { out.push_back(r); });
    m.update(1, MachineStatus::Running, StopReason::None, 1000);
    m.update(1, MachineStatus::Running, StopReason::None, 2000);
    m.update(1, MachineStatus::Stopped, StopReason::MicroStop, 3000);
    m.closeAll(5000);
    ASSERT_EQ(out.size(), 4u);
    EXPECT_EQ(out[1].end, 3000);
    EXPECT_EQ(out[3].id, out[2].id);
    EXPECT_EQ(out[3].end, 5000);
}

TEST(DataProcessor, SourceLossTurnsEverythingOffline) {
    AppConfig c;
    c.shifts = test::threeShifts();
    c.machines = {test::machine(1), test::machine(2)};
    DataProcessor p(c, 60, 1, 1, {[](const auto&) {}, [](const auto&) {}, [](const auto&) {}});
    auto s = sample(MachineStatus::Running, 1);
    s.alarms = {{105, 0}};
    const TimeMs t0 = fromLocal(2026, 3, 11, 8);
    p.process({t0, true, {s}});
    auto snap = p.plantSnapshot(RunMode::Live, "x");
    EXPECT_EQ(snap->statusCounts[static_cast<int>(MachineStatus::Running)], 1);
    EXPECT_EQ(snap->statusCounts[static_cast<int>(MachineStatus::Offline)], 1);  // macchina assente dal campione
    p.process({t0 + 1000, false, {}});
    snap = p.plantSnapshot(RunMode::Live, "x");
    EXPECT_FALSE(snap->connected);
    EXPECT_EQ(snap->statusCounts[static_cast<int>(MachineStatus::Offline)], 2);
    EXPECT_EQ(snap->activeAlarms.size(), 1u);  // stato ignoto: l'allarme non viene dato per risolto
}

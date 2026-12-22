#include <gtest/gtest.h>

#include "alarms/AlarmManager.h"
#include "alarms/AlarmStatistics.h"
#include "core/Time.h"

using namespace im;

namespace {
AlarmDefinition def(int code, bool stop) { return {code, "Allarme " + std::to_string(code), "Meccanico", AlarmSeverity::High, stop, 1, 60}; }
AlarmEvent event(int machine, int code, TimeMs start, double seconds, bool stop = true) {
    AlarmEvent e;
    e.machineId = machine; e.code = code; e.start = start; e.causesStop = stop; e.category = "Meccanico";
    if (seconds >= 0) e.end = start + static_cast<TimeMs>(seconds * 1000);
    return e;
}
}  // namespace

TEST(AlarmManager, FullLifecycle) {
    std::vector<AlarmEvent> out;
    AlarmManager m({def(105, true)}, 10, [&](const auto& e) { out.push_back(e); });
    m.update(1, {{105, 0}}, 2, 1000);
    m.update(1, {{105, 0}}, 2, 2000);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].id, 10);
    EXPECT_TRUE(out[0].causesStop);
    EXPECT_TRUE(m.acknowledge(10, 3, 3000));
    EXPECT_FALSE(m.acknowledge(10, 4, 3500));
    m.update(1, {}, 2, 5000);
    ASSERT_EQ(out.size(), 3u);
    EXPECT_EQ(out[2].state(), AlarmState::Resolved);
    EXPECT_EQ(out[2].operatorId, 3);
    EXPECT_EQ(out[2].end, 5000);
    EXPECT_FALSE(m.acknowledge(10, 3, 6000));
    EXPECT_TRUE(m.active().empty());
}

TEST(AlarmManager, MachinesAreIndependentAndUnknownCodesAreKept) {
    std::vector<AlarmEvent> out;
    AlarmManager m({}, 1, [&](const auto& e) { out.push_back(e); });
    m.update(1, {{999, 0}}, 1, 1000);
    m.update(2, {{999, 5}}, 1, 1000);
    m.update(1, {}, 1, 2000);
    EXPECT_EQ(m.active().size(), 1u);
    EXPECT_EQ(m.active(2)[0].operatorId, 5);
    EXPECT_EQ(out[0].category, "Sconosciuto");
}

TEST(AlarmStatistics, MttrMtbfUseOnlyResolvedStops) {
    const std::vector<AlarmEvent> ev{event(1, 105, 0, 60), event(1, 105, 100'000, 180), event(2, 113, 0, 600, false), event(2, 102, 0, -1)};
    const auto s = AlarmStatistics::compute(ev, 7200, 1'000'000);
    EXPECT_EQ(s.total, 4);
    EXPECT_EQ(s.active, 1);
    EXPECT_EQ(s.stopsCaused, 3);
    EXPECT_DOUBLE_EQ(*s.reliability.mttrS(), 120);
    EXPECT_DOUBLE_EQ(*s.reliability.mtbfS(), 3600);
    EXPECT_DOUBLE_EQ(s.meanResolutionS, 280);
    EXPECT_EQ(s.byCode[0].code, 105);
    EXPECT_DOUBLE_EQ(s.byCode[0].meanDurationS, 120);
}

TEST(AlarmStatistics, EmptyInputHasUndefinedReliability) {
    const auto s = AlarmStatistics::compute({}, 0, 0);
    EXPECT_FALSE(s.reliability.mttrS());
    EXPECT_FALSE(s.reliability.mtbfS());
}

TEST(AlarmStatistics, RecurringNeedsRepetitionsWithinADay) {
    std::vector<AlarmEvent> fast, slow;
    for (int i = 0; i < 5; ++i) {
        fast.push_back(event(1, 105, i * timeutil::kHour, 10));
        slow.push_back(event(1, 105, i * timeutil::kDay, 10));
    }
    EXPECT_TRUE(AlarmStatistics::compute(fast, 1, 0).byCode[0].recurring);
    EXPECT_FALSE(AlarmStatistics::compute(slow, 1, 0).byCode[0].recurring);
}

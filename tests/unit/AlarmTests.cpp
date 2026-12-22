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
    m.update(1, {{105, 0}}, false, 2, 1000);
    m.update(1, {{105, 0}}, false, 2, 2000);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].id, 10);
    EXPECT_TRUE(out[0].causesStop);
    EXPECT_TRUE(m.acknowledge(10, 3, 3000));
    EXPECT_FALSE(m.acknowledge(10, 4, 3500));
    m.update(1, {}, false, 2, 5000);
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
    m.update(1, {{999, 0}}, false, 1, 1000);
    m.update(2, {{999, 5}}, false, 1, 1000);
    m.update(1, {}, false, 1, 2000);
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

namespace {
// (codice, causa, ordine, turno) di ogni allarme alla sua attivazione.
struct Chains {
    std::vector<AlarmEvent> events;
    AlarmManager m{{def(101, true), def(102, true), def(113, false)}, 1, [this](const auto& e) {
        for (auto& x : events) if (x.id == e.id) { x = e; return; }
        events.push_back(e);
    }};
    void at(double seconds, bool working, std::vector<int> codes, int machine = 1, int shift = 1) {
        std::vector<ActiveAlarmSignal> a;
        for (int c : codes) a.push_back({c, 0});
        m.update(machine, a, working, shift, static_cast<TimeMs>(seconds * 1000) + 1);
    }
    std::string text() const {
        std::string s;
        for (const auto& e : events) s += std::to_string(e.code) + (e.isCause() ? "*" : "<" + std::to_string(e.causeId) + "#" + std::to_string(e.sequence)) + " ";
        return s;
    }
};
}  // namespace

TEST(AlarmChains, FirstAlarmOfAStopIsTheCause) {
    Chains c;
    c.at(0, true, {});
    c.at(1, false, {102});
    c.at(400, false, {102, 101}, 1, 2);     // molto dopo, ma la macchina e' ancora ferma
    c.at(500, false, {101, 113}, 1, 2);     // la causa e' rientrata, il fermo no
    c.at(505, false, {102, 113}, 1, 2);     // la causa si ripresenta nello stesso fermo
    EXPECT_EQ(c.text(), "102* 101<1#2 113<1#3 102<1#4 ");
    for (const auto& e : c.events) EXPECT_EQ(e.shiftId, 1);
    c.at(600, true, {}, 1, 2);
    c.at(601, false, {101}, 1, 2);  // ripartita: fermo nuovo
    EXPECT_EQ(c.events.back().sequence, 1);
    EXPECT_TRUE(c.events.back().isCause());
    EXPECT_EQ(c.events.back().shiftId, 2);
}

TEST(AlarmChains, SameSampleFollowsTheOrderOfThePlc) {
    Chains c;
    c.at(0, false, {113, 101, 102});
    EXPECT_EQ(c.text(), "113* 101<1#2 102<1#3 ");
}

TEST(AlarmChains, OldWarningDoesNotAbsorbNewFaults) {
    Chains c;
    c.at(0, true, {113});
    c.at(30, false, {113, 101});  // subito dopo: il preavviso e' la causa
    c.at(90, true, {113});        // riparte, il preavviso resta acceso
    c.at(3600, false, {113, 102});
    EXPECT_EQ(c.text(), "113* 101<1#2 102* ");
}

TEST(AlarmChains, MachinesAreSeparateAndOfflineKeepsTheChain) {
    Chains c;
    c.at(0, false, {101}, 1);
    c.at(1, false, {102}, 2);
    c.at(900, false, {101, 102}, 1);  // nessun campione nel frattempo: macchina non raggiungibile
    EXPECT_EQ(c.text(), "101* 102* 102<1#2 ");
    c.at(1000, false, {}, 1);
    c.at(1100, false, {113}, 1);  // ferma da oltre un minuto senza allarmi
    EXPECT_TRUE(c.events.back().isCause());
}

TEST(AlarmStatistics, OnlyCausesCountAndStopsLastUntilTheLastConsequence) {
    std::vector<AlarmEvent> ev{event(1, 113, 0, 5000, false), event(1, 101, 10'000, 50), event(1, 102, 20'000, 100), event(1, 113, 30'000, 9000, false), event(2, 101, 0, 30)};
    for (std::size_t i = 0; i < ev.size(); ++i) ev[i].id = static_cast<std::int64_t>(i) + 1;
    for (int i : {1, 2, 3}) { ev[static_cast<std::size_t>(i)].causeId = 1; ev[static_cast<std::size_t>(i)].sequence = i + 1; }
    auto s = AlarmStatistics::compute(ev, 7200, 100'000'000);
    EXPECT_EQ(s.total, 2);
    EXPECT_EQ(s.consequences, 3);
    EXPECT_EQ(s.stopsCaused, 2);
    ASSERT_EQ(s.byCode.size(), 2u);
    EXPECT_EQ(s.byMachine, (std::vector<std::pair<int, int>>{{1, 1}, {2, 1}}));
    EXPECT_DOUBLE_EQ(*s.reliability.mttrS(), (120 + 30) / 2.0);  // da 0 alla fine del 102
    ev[2].end.reset();  // fermo ancora in corso
    s = AlarmStatistics::compute(ev, 7200, 100'000'000);
    EXPECT_EQ(s.active, 1);
    EXPECT_EQ(s.reliability.failures, 1);
    ev.erase(ev.begin());  // causa fuori dal periodo
    EXPECT_EQ(AlarmStatistics::compute(ev, 7200, 100'000'000).total, 1);
}

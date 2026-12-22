#include <gtest/gtest.h>

#include "../TestSupport.h"
#include "core/DataProcessor.h"
#include "oee/OeeCalculator.h"
#include "simulator/SimulationEngine.h"

using namespace im;

namespace {
struct Outcome { OeeSums sums; int alarms = 0; std::uint64_t lastTotal = 0; };

Outcome run(const std::string& scenario, std::uint64_t seed, int days = 2) {
    AppConfig c = loadConfig(IM_CONFIG_DIR);
    Outcome o;
    SimulationEngine e(c.machines, c.alarms, {1, 2, 3}, seed);
    for (const auto& s : c.scenarios) if (s.id == scenario) e.configure(c.simulation, s);
    DataProcessor p(c, 300, 1, 1, {[&](const auto& r) { o.sums += r.sums; }, [](const auto&) {},
                                   [&](const AlarmEvent& a) { if (a.state() == AlarmState::Resolved) ++o.alarms; }});
    TimeMs t = timeutil::fromLocal(2026, 3, 2);
    for (int i = 0; i < days * 8640; ++i) {
        t += 10'000;
        e.step(t, 10);
        p.process(e.snapshot(t));
    }
    p.finish();
    for (const auto& s : e.snapshot(t).samples) o.lastTotal += s.totalCount;
    return o;
}
}  // namespace

TEST(Simulator, SameSeedSameData) {
    const auto a = run("normal", 7, 1), b = run("normal", 7, 1), c = run("normal", 8, 1);
    EXPECT_EQ(a.lastTotal, b.lastTotal);
    EXPECT_EQ(a.alarms, b.alarms);
    EXPECT_EQ(a.sums.operatingS, b.sums.operatingS);
    EXPECT_NE(a.lastTotal, c.lastTotal);
}

TEST(Simulator, NormalScenarioIsRealistic) {
    const auto o = run("normal", 1, 5);
    const auto v = oee::compute(o.sums);
    EXPECT_GT(*v.oee, 0.60);
    EXPECT_LT(*v.oee, 0.88);
    EXPECT_GT(*v.quality, 0.95);
    EXPECT_GT(o.alarms, 100);
    EXPECT_DOUBLE_EQ(o.sums.good + o.sums.scrap, o.sums.total);
}

TEST(Simulator, ScenariosDifferInTheExpectedDirection) {
    const auto normal = run("normal", 3), optimal = run("optimal", 3), alarms = run("high_alarms", 3), slow = run("low_performance", 3), scrap = run("quality_crisis", 3);
    EXPECT_GT(*oee::compute(optimal.sums).oee, *oee::compute(normal.sums).oee);
    EXPECT_GT(alarms.alarms, 2 * normal.alarms);
    EXPECT_LT(*oee::compute(slow.sums).performance, *oee::compute(normal.sums).performance - 0.1);
    EXPECT_LT(*oee::compute(scrap.sums).quality, *oee::compute(normal.sums).quality - 0.03);
}

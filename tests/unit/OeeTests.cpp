#include <gtest/gtest.h>

#include "../TestSupport.h"
#include "core/Time.h"
#include "oee/OeeCalculator.h"
#include "oee/ShiftCalendar.h"

using namespace im;
using timeutil::fromLocal;

TEST(Oee, StandardFormula) {
    OeeSums s;
    s.plannedS = 28800; s.operatingS = 25200; s.idealS = 22680; s.total = 2268; s.good = 2200; s.scrap = 68;
    const auto v = oee::compute(s);
    EXPECT_NEAR(*v.availability, 0.875, 1e-9);
    EXPECT_NEAR(*v.performance, 0.9, 1e-9);
    EXPECT_NEAR(*v.quality, 2200.0 / 2268.0, 1e-9);
    EXPECT_NEAR(*v.oee, 0.875 * 0.9 * 2200.0 / 2268.0, 1e-9);
}

TEST(Oee, UndefinedWithoutPlannedTime) {
    const auto v = oee::compute({});
    EXPECT_FALSE(v.oee || v.availability || v.performance || v.quality);
}

TEST(Oee, PlannedButNeverOperating) {
    OeeSums s;
    s.plannedS = 3600;
    const auto v = oee::compute(s);
    EXPECT_EQ(v.availability, 0.0);
    EXPECT_FALSE(v.performance);
    EXPECT_FALSE(v.quality);
    EXPECT_EQ(v.oee, 0.0);
}

TEST(Oee, OperatingWithoutPieces) {
    OeeSums s;
    s.plannedS = s.operatingS = 3600;
    const auto v = oee::compute(s);
    EXPECT_EQ(v.performance, 0.0);
    EXPECT_FALSE(v.quality);
    EXPECT_EQ(v.oee, 0.0);
}

TEST(Oee, PerformanceCapIsOptional) {
    OeeSums s;
    s.plannedS = s.operatingS = 100; s.idealS = 120; s.total = s.good = 12;
    EXPECT_EQ(oee::compute(s, true).performance, 1.0);
    EXPECT_NEAR(*oee::compute(s, false).performance, 1.2, 1e-9);
}

TEST(Oee, LossesAccountForTheWholeGap) {
    OeeSums s;
    s.plannedS = 1000; s.operatingS = 800; s.idealS = 700; s.total = 70; s.good = 63; s.scrap = 7;
    const auto l = oee::losses(s);
    EXPECT_NEAR(l.availabilityS, 200, 1e-9);
    EXPECT_NEAR(l.speedS, 100, 1e-9);
    EXPECT_NEAR(l.qualityS, 70, 1e-9);
    EXPECT_NEAR(1.0 - l.total() / s.plannedS, *oee::compute(s).oee, 1e-9);
}

TEST(ShiftCalendar, NightShiftBelongsToStartDay) {
    const ShiftCalendar c(test::threeShifts());
    const auto s = c.resolve(fromLocal(2026, 3, 11, 2, 30));
    EXPECT_EQ(s.shiftId, 3);
    EXPECT_EQ(s.date, 20260310);
    EXPECT_EQ(s.start, fromLocal(2026, 3, 10, 22));
    EXPECT_EQ(s.end, fromLocal(2026, 3, 11, 6));
}

TEST(ShiftCalendar, BoundaryBelongsToNextShift) {
    const ShiftCalendar c(test::threeShifts());
    EXPECT_EQ(c.resolve(fromLocal(2026, 3, 11, 14)).shiftId, 2);
    EXPECT_EQ(c.resolve(fromLocal(2026, 3, 11, 14) - 1).shiftId, 1);
}

TEST(ShiftCalendar, UnplannedPeriodSpansTheGap) {
    // Un solo turno, lunedi'-venerdi'. Il 14/03/2026 e' sabato.
    const ShiftCalendar c({{1, "Giorno", 480, 1020, 0x1F, {}}});
    const auto s = c.resolve(fromLocal(2026, 3, 14, 12));
    EXPECT_EQ(s.shiftId, 0);
    EXPECT_EQ(c.plannedMs(s, s.start, s.end), 0);
    EXPECT_EQ(c.resolve(fromLocal(2026, 3, 13, 20)).start, fromLocal(2026, 3, 13, 17));
}

TEST(ShiftCalendar, PreviousSkipsUnplannedDays) {
    const ShiftCalendar c({{1, "Giorno", 480, 1020, 0x1F, {}}});
    const auto monday = c.resolve(fromLocal(2026, 3, 16, 9));
    EXPECT_EQ(c.previous(monday).date, 20260313);
}

TEST(ShiftCalendar, BreaksAreNotPlanned) {
    const ShiftCalendar c(test::threeShifts());
    const auto night = c.resolve(fromLocal(2026, 3, 11, 1));
    EXPECT_EQ(c.plannedMs(night, night.start, night.end), (8 * 60 - 15) * timeutil::kMinute);
    EXPECT_EQ(c.plannedMs(night, fromLocal(2026, 3, 11, 2, 5), fromLocal(2026, 3, 11, 2, 10)), 0);
}

TEST(ShiftCalendar, DaylightSavingNightIsOneHourShorter) {
    const ShiftCalendar c(test::threeShifts());
    // Ricava il cambio dal fuso del sistema: il test vale anche dove non esiste ora legale.
    const TimeMs a = fromLocal(2026, 3, 28, 22), b = fromLocal(2026, 3, 29, 6);
    const auto s = c.resolve(a + 1000);
    EXPECT_EQ(s.start, a);
    EXPECT_EQ(s.end, b);
}

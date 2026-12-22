#include <gtest/gtest.h>

#include <algorithm>

#include "charts/ChartDataModel.h"
#include "charts/ChartFilterManager.h"
#include "charts/ChartInteraction.h"

using namespace im;
using namespace im::charts;

namespace {
Series xy(std::string id, std::vector<Point> p) {
    Series s;
    s.id = id;
    s.name = id;
    s.points = std::move(p);
    return s;
}
}  // namespace

TEST(ChartDataModel, DecimationKeepsPeaksAndBoundsSize) {
    std::vector<Point> points;
    for (int i = 0; i < 100000; ++i) points.push_back({static_cast<double>(i), 10.0});
    points[54321].y = 99;
    points[12345].y = -5;
    const auto out = DataModel::decimate(points, {0, 100000}, 800);
    EXPECT_LE(out.size(), 4u * 800u);
    EXPECT_TRUE(std::any_of(out.begin(), out.end(), [](auto& p) { return p.y == 99; }));
    EXPECT_TRUE(std::any_of(out.begin(), out.end(), [](auto& p) { return p.y == -5; }));
    EXPECT_TRUE(std::is_sorted(out.begin(), out.end(), [](auto& a, auto& b) { return a.x < b.x; }));
}

TEST(ChartDataModel, HiddenSeriesSurviveDataUpdate) {
    DataModel m;
    m.setSeries({xy("a", {{0, 1}}), xy("b", {{0, 5}})});
    m.toggle(1);
    m.setSeries({xy("b", {{0, 7}}), xy("a", {{0, 2}})});  // anche se cambia l'ordine
    EXPECT_FALSE(m.series()[0].visible);
    EXPECT_TRUE(m.series()[1].visible);
    EXPECT_EQ(m.visibleCount(), 1);
}

TEST(ChartDataModel, OrderByValuePutsMissingLast) {
    DataModel m;
    Series s;
    s.values = {0.5, kNoValue, 0.9, 0.1};
    m.setCategories({{1, "a"}, {2, "b"}, {3, "c"}, {4, "d"}});
    m.setSeries({s});
    EXPECT_EQ(m.order(0, true), (std::vector<int>{2, 0, 3, 1}));
    EXPECT_EQ(m.order(0, false), (std::vector<int>{3, 0, 2, 1}));
}

TEST(ChartDataModel, NiceStep) {
    EXPECT_DOUBLE_EQ(niceStep(100, 5), 20);
    EXPECT_DOUBLE_EQ(niceStep(1, 5), 0.2);
    EXPECT_GT(niceStep(0, 5), 0);
}

TEST(ChartInteraction, ZoomKeepsAnchorAndStaysInBounds) {
    Interaction i;
    i.setBounds({0, 100}, 1);
    i.zoomAt(25, 0.5);
    EXPECT_NEAR(i.view().length(), 50, 1e-9);
    EXPECT_NEAR((25 - i.view().min) / i.view().length(), 0.25, 1e-9);
    for (int k = 0; k < 50; ++k) i.zoomAt(25, 0.5);
    EXPECT_GE(i.view().length(), 1 - 1e-9);
    for (int k = 0; k < 50; ++k) i.zoomAt(25, 2);
    EXPECT_FALSE(i.zoomed());
}

TEST(ChartInteraction, PanIsClampedToBounds) {
    Interaction i;
    i.setBounds({0, 100}, 1);
    i.zoomTo({40, 60});
    i.panFrom(i.view(), 10);
    EXPECT_NEAR(i.view().min, 50, 1e-9);
    i.panFrom(i.view(), 1000);
    EXPECT_NEAR(i.view().max, 100, 1e-9);
    EXPECT_NEAR(i.view().length(), 20, 1e-9);
    i.reset();
    EXPECT_FALSE(i.zoomed());
}

TEST(FilterManager, MachineAndLineStayConsistent) {
    FilterManager f([](int m) { return m <= 4 ? 1 : 2; });
    int calls = 0;
    f.subscribe([&](const FilterState&) { ++calls; });
    f.selectLine(1);
    f.selectMachine(3);
    EXPECT_EQ(f.state().lineId, 1);
    f.selectMachine(7);  // macchina di un'altra linea: la linea incompatibile non resta attiva
    EXPECT_NE(f.state().lineId, 1);
    EXPECT_EQ(calls, 3);
    f.selectMachine(7);  // nessun cambiamento, nessuna notifica
    EXPECT_EQ(calls, 3);
    f.toggleMachine(7);
    EXPECT_EQ(f.state().machineId, 0);
}

TEST(FilterManager, IntervalValidation) {
    FilterManager f([](int) { return 0; });
    EXPECT_FALSE(f.setInterval(100, 100));
    EXPECT_FALSE(f.setInterval(200, 100));
    EXPECT_TRUE(f.setInterval(100, 200));
    EXPECT_EQ(f.state().range, QuickRange::Custom);
    f.reset(QuickRange::Last8Hours);
    EXPECT_EQ(f.state().range, QuickRange::Last8Hours);
}

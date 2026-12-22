// Comportamento dei grafici pilotato con eventi FLTK reali, disegnando fuori schermo.
#include <gtest/gtest.h>

#include <FL/Fl.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_PNG_Image.H>

#include <chrono>
#include <fstream>
#include <iterator>
#include <memory>

#include "../TestSupport.h"
#include "charts/BarChart.h"
#include "charts/ChartEngine.h"
#include "charts/ChartExport.h"
#include "charts/HeatmapChart.h"
#include "charts/LineChart.h"
#include "charts/PieChart.h"
#include "charts/TimelineChart.h"
#include "ui/Theme.h"

using namespace im;
using namespace im::charts;

namespace {
void render(Fl_Widget& w) {
    Fl_Image_Surface surface(w.x() + w.w(), w.y() + w.h());
    Fl_Surface_Device::push_current(&surface);
    surface.draw(&w, w.x(), w.y());
    Fl_Surface_Device::pop_current();
}

int send(BaseChart& c, int event, int x, int y, int state = 0, int dy = 0) {
    Fl::e_x = x;
    Fl::e_y = y;
    Fl::e_state = state;
    Fl::e_dy = dy;
    Fl::e_clicks = 0;
    Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
    const int r = c.handle(event);
    render(c);
    return r;
}

void drag(BaseChart& c, int x0, int y0, int x1, int y1, int state = 0) {
    send(c, FL_PUSH, x0, y0, state);
    send(c, FL_DRAG, (x0 + x1) / 2, (y0 + y1) / 2, state);
    send(c, FL_DRAG, x1, y1, state);
    send(c, FL_RELEASE, x1, y1, state);
}

constexpr double kStart = 1'700'000'000'000.0, kMinuteMs = 60'000.0;

std::vector<Series> line(int points) {
    Series a, b;
    a.id = "a"; a.name = "Serie A"; a.color = 0x338ced00;
    b.id = "b"; b.name = "Serie B"; b.color = 0xe7662400;
    for (int i = 0; i < points; ++i) { a.points.push_back({kStart + i * kMinuteMs, 50.0 + i % 7}); b.points.push_back({kStart + i * kMinuteMs, 20.0 + i % 3}); }
    return {a, b};
}

struct LineFixture : ::testing::Test {
    std::unique_ptr<LineChart> chart = std::make_unique<LineChart>(0, 0, 800, 300, "Prova");
    void SetUp() override {
        chart->setData(line(600), {kStart, kStart + 600 * kMinuteMs}, kMinuteMs);
        render(*chart);
    }
    int cx() const { return chart->plotRect().x + chart->plotRect().w / 2; }
    int cy() const { return chart->plotRect().y + chart->plotRect().h / 2; }
};

std::vector<Category> machines() { return {{1, "M01"}, {2, "M02"}, {3, "M03"}}; }
Series bars() { Series s; s.id = "v"; s.name = "v"; s.color = 0x338ced00; s.values = {10, 30, 20}; return s; }
}  // namespace

TEST_F(LineFixture, WheelZoomsAroundCursorAndResetRestores) {
    const double full = chart->interaction().view().length();
    EXPECT_EQ(send(*chart, FL_MOUSEWHEEL, cx(), cy(), 0, 1), 0);  // vista completa: scorre la pagina
    EXPECT_EQ(send(*chart, FL_MOUSEWHEEL, cx(), cy(), 0, -1), 1);
    EXPECT_NEAR(chart->interaction().view().length(), full * 0.8, 1);
    chart->resetZoom();
    EXPECT_FALSE(chart->interaction().zoomed());
}

TEST_F(LineFixture, DragPansWhenZoomed) {
    chart->interaction().zoomTo({kStart + 200 * kMinuteMs, kStart + 300 * kMinuteMs});
    render(*chart);
    drag(*chart, cx(), cy(), cx() + 100, cy());
    const Span v = chart->interaction().view();
    EXPECT_NEAR(v.length(), 100 * kMinuteMs, 1);
    EXPECT_NEAR(v.min, kStart + (200 - 100.0 * 100 / chart->plotRect().w) * kMinuteMs, kMinuteMs);
}

TEST_F(LineFixture, ShiftDragZoomsRectangle) {
    const auto p = chart->plotRect();
    drag(*chart, p.x + p.w / 4, p.y + 10, p.x + p.w / 2, p.y + p.h / 2, FL_SHIFT);
    EXPECT_TRUE(chart->interaction().zoomed());
    EXPECT_TRUE(chart->interaction().secondary().has_value());
    EXPECT_NEAR(chart->interaction().view().length(), 150 * kMinuteMs, 3 * kMinuteMs);
}

TEST_F(LineFixture, IntervalSelectionUpdatesGlobalFilter) {
    FilterManager filters([](int) { return 1; });
    ChartEngine engine(filters);
    engine.attach(*chart, ChartEngine::Items::None, true);
    render(*chart);
    const auto p = chart->plotRect();
    drag(*chart, p.x + p.w / 4, cy(), p.x + p.w / 2, cy(), FL_CTRL);
    ASSERT_EQ(filters.state().range, QuickRange::Custom);
    EXPECT_NEAR(static_cast<double>(filters.state().customFrom), kStart + 150 * kMinuteMs, 3 * kMinuteMs);
    EXPECT_NEAR(static_cast<double>(filters.state().customTo), kStart + 300 * kMinuteMs, 3 * kMinuteMs);
    EXPECT_FALSE(chart->interaction().zoomed());
}

TEST_F(LineFixture, HoverReportsTimeAndLegendTogglesSeries) {
    std::optional<double> t;
    chart->onHoverPrimary = [&](BaseChart&, std::optional<double> v) { t = v; };
    send(*chart, FL_MOVE, cx(), cy());
    ASSERT_TRUE(t.has_value());
    EXPECT_NEAR(*t, kStart + 300 * kMinuteMs, 3 * kMinuteMs);
    send(*chart, FL_LEAVE, 0, 0);
    EXPECT_FALSE(t.has_value());
    send(*chart, FL_PUSH, 8, 28 + 10);  // prima voce della legenda
    EXPECT_FALSE(chart->model().series()[0].visible);
}

TEST_F(LineFixture, LargeSeriesRendersQuickly) {
    chart->setData(line(100000), {kStart, kStart + 100000 * kMinuteMs}, kMinuteMs);
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) render(*chart);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() / 10;
    RecordProperty("ms_per_frame", std::to_string(ms));
    EXPECT_LT(ms, 100);
}

TEST(ChartWidgets, ClickOnBarSelectsMachineEverywhere) {
    FilterManager filters([](int) { return 2; });
    ChartEngine engine(filters);
    BarChart a(0, 0, 600, 300, "A", BarChart::Orientation::Vertical), b(0, 0, 600, 300, "B", BarChart::Orientation::Vertical);
    for (auto* c : {&a, &b}) { c->setData(machines(), {bars()}); engine.attach(*c, ChartEngine::Items::Machines); render(*c); }
    const auto p = a.plotRect();
    const int x = p.x + p.w * 5 / 6, y = p.y + p.h - 5;  // terza categoria
    send(a, FL_PUSH, x, y);
    send(a, FL_RELEASE, x, y);
    EXPECT_EQ(filters.state().machineId, 3);
    EXPECT_EQ(b.selectedId(), 3);
    send(a, FL_PUSH, x, y);
    send(a, FL_RELEASE, x, y);
    EXPECT_EQ(filters.state().machineId, 0);
}

TEST(ChartWidgets, EmptyDataAndTinySizesDoNotCrash) {
    LineChart l(0, 0, 400, 200, "L");
    BarChart b(0, 0, 400, 200, "B", BarChart::Orientation::Horizontal);
    PieChart p(0, 0, 400, 200, "P");
    HeatmapChart h(0, 0, 400, 200, "H");
    TimelineChart t(0, 0, 400, 200, "T");
    for (BaseChart* c : std::initializer_list<BaseChart*>{&l, &b, &p, &h, &t}) {
        EXPECT_TRUE(c->empty());
        render(*c);
        send(*c, FL_MOVE, 200, 100);
        c->size(30, 12);
        render(*c);
        send(*c, FL_MOVE, 5, 5);
        send(*c, FL_PUSH, 5, 5);
        send(*c, FL_RELEASE, 5, 5);
    }
}

TEST(ChartWidgets, ExportsPngAndCsv) {
    test::TempDir dir;
    BarChart b(0, 0, 640, 320, "Barre", BarChart::Orientation::Vertical);
    b.setData(machines(), {bars()});
    chart_export::png(b, dir.file("è barre.png"));
    chart_export::csv(b, {}, dir.file("barre.csv"));
    Fl_PNG_Image image(dir.file("è barre.png").c_str());
    EXPECT_EQ(image.fail(), 0);
    EXPECT_GE(image.data_w(), 640);
    std::ifstream in(pathFromUtf8(dir.file("barre.csv")));
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    EXPECT_NE(text.find("M02"), std::string::npos);
    EXPECT_NE(text.find("30"), std::string::npos);
    EXPECT_THROW(chart_export::png(b, dir.file("manca/x.png")), std::runtime_error);
}

TEST(Numbers, ReadsWhatPeopleWrite) {
    double v = 0;
    const auto is = [&](const char* text, int decimals, double expected) { return im::ui::parseNumber(text, decimals, v) && v == expected; };
    EXPECT_TRUE(is("0.5", 2, 0.5));
    EXPECT_TRUE(is("0,5", 2, 0.5));
    EXPECT_TRUE(is("1.234,5", 1, 1234.5));
    EXPECT_TRUE(is("3.952", 0, 3952));
    for (const char* bad : {"", "abc", "1,2,3", "0x10", "nan", "1e5", "-"}) EXPECT_FALSE(im::ui::parseNumber(bad, 2, v)) << bad;
    EXPECT_FALSE(im::ui::parseNumber("1,5", 0, v));
}

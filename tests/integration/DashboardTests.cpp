// Dashboard personalizzabile: disposizione e pagina pilotata senza finestra.
#include <gtest/gtest.h>

#include <FL/Fl.H>
#include <FL/Fl_Image_Surface.H>

#include <algorithm>
#include <memory>

#include "../TestSupport.h"
#include "dashboard/Pages.h"
#include "oee/OeeCalculator.h"

using namespace im;
using namespace im::dashboard;

namespace {
std::string ids(const DashboardLayout& l) {
    std::string s;
    for (const auto& i : l.items()) s += std::string(i.widget->id) + ":" + std::to_string(i.units) + " ";
    return s;
}

// Uno stabilimento che risponde solo con la configurazione.
class FakePlant : public PlantService {
public:
    std::shared_ptr<const AppConfig> config_ = std::make_shared<AppConfig>(loadConfig(IM_CONFIG_DIR));
    void start() override {}
    void stop() override {}
    std::shared_ptr<const AppConfig> config() const override { return config_; }
    bool ready() const override { return true; }
    void setMode(RunMode) override {}
    void setSimulation(const SimulationSettings&) override {}
    void setThresholds(double, double) override {}
    void acknowledgeAlarm(std::int64_t, int) override {}
    void requestAnalytics(const FilterState&, std::function<void(std::shared_ptr<const AnalyticsResult>)>) override {}
    void requestAlarmPage(const AlarmQuery&, std::function<void(AlarmPage)>) override {}
    void requestReport(ReportType, const FilterState&, bool, const std::string&, FileCallback) override {}
    void backupDatabase(const std::string&, FileCallback) override {}
    void requestMappings(MappingsCallback) override {}
    void browsePlc(const std::string&, const std::string&, NodesCallback) override {}
    void readPlc(const std::string&, const std::vector<std::string>&, ValuesCallback) override {}
    void saveMapping(int, const PlcMapping&, std::function<void(const std::string&)>) override {}
    void requestSetup(std::function<void(PlantSetup, const std::string&)>) override {}
    void saveSetup(const PlantSetup&, std::function<void(const std::string&)>) override {}
    std::string exportDirectory() const override { return {}; }
    std::string databasePath(RunMode) const override { return {}; }
};

struct FakeStore : DashboardStore {
    std::string text, error;
    std::function<void()> answer;  // se `delayed`, la risposta parte da qui
    bool delayed = false;
    void requestDashboard(std::function<void(std::string, const std::string&)> done) override {
        answer = [t = text, e = error, done] { done(t, e); };
        if (!delayed) answer();
    }
    void saveDashboard(const std::string& layout, DoneCallback done) override {
        if (error.empty()) text = layout;
        done(error);
    }
};

struct DashboardPageTest : ::testing::Test {
    FakePlant plant;
    FakeStore store;
    charts::FilterManager filters{[](int) { return 0; }};
    charts::ChartEngine charts{filters};
    std::string notice;
    int refreshes = 0;
    PlantSnapshot snapshot;
    AnalyticsResult analytics;
    UiContext ctx{plant, filters, charts, [](ui::PageId) {}, [this](const std::string& m, bool) { notice = m; }, [](const std::string&) {}, nullptr, &store,
                  [this] { ++refreshes; page->onSnapshot(snapshot); page->onAnalytics(analytics); }, {}};
    std::unique_ptr<DashboardPage> page;

    void SetUp() override {
        Fl_Group::current(nullptr);
        for (const auto& m : plant.config_->machines) { MachineLive l; l.machineId = m.id; snapshot.machines.push_back(l); analytics.scope.push_back(m.id); }
        AlarmEvent a;
        a.id = 1; a.machineId = 1; a.code = 101; a.start = 1000;
        snapshot.activeAlarms = {a};
        a.causeId = 1; a.id = 2; a.sequence = 2;
        snapshot.activeAlarms.push_back(a);
        analytics.from = 0;
        analytics.to = timeutil::kDay;
        page = std::make_unique<DashboardPage>(ctx);
        page->resize(0, 0, 1500, 900);
        page->show();
    }
    void draw() {
        ctx.refresh();
        Fl_Image_Surface surface(1500, 900);
        Fl_Surface_Device::push_current(&surface);
        surface.draw(page.get());
        Fl_Surface_Device::pop_current();
    }
    // Riquadri visibili sovrapposti: nessuno in una disposizione corretta.
    int overlaps() const {
        std::vector<Fl_Widget*> v;
        for (int i = 0; i < page->children(); ++i)
            if (auto* o = page->child(i); o->visible() && o != &page->scrollbar && o != &page->hscrollbar) v.push_back(o);
        int n = 0;
        for (std::size_t i = 0; i < v.size(); ++i)
            for (std::size_t j = i + 1; j < v.size(); ++j)
                if (v[i]->x() < v[j]->x() + v[j]->w() && v[j]->x() < v[i]->x() + v[i]->w() && v[i]->y() < v[j]->y() + v[j]->h() && v[j]->y() < v[i]->y() + v[i]->h()) ++n;
        return n;
    }
    WidgetBar* bar(int index) const {
        std::vector<WidgetBar*> bars;
        for (int i = 0; i < page->children(); ++i) if (auto* b = dynamic_cast<WidgetBar*>(page->child(i)); b && b->visible()) bars.push_back(b);
        std::sort(bars.begin(), bars.end(), [](auto* a, auto* b) { return std::pair(a->y(), a->x()) < std::pair(b->y(), b->x()); });
        return bars.at(static_cast<std::size_t>(index));
    }
};
}  // namespace

TEST(DashboardLayout, TextRoundTripAndDamagedText) {
    EXPECT_EQ(DashboardLayout::standard().text(), "");
    EXPECT_EQ(DashboardLayout::parse(""), DashboardLayout::standard());
    const auto l = DashboardLayout::parse("1;trend:4,kpi:6,heatmap:2");
    EXPECT_EQ(ids(l), "trend:4 kpi:6 heatmap:2 ");
    EXPECT_EQ(DashboardLayout::parse(l.text()), l);
    EXPECT_EQ(ids(DashboardLayout::parse("1;futuro:3,trend:99,,trend:2,kpi:2,losses")), "trend:3 kpi:6 losses:2 ");
    EXPECT_TRUE(DashboardLayout::parse("1;").items().empty());  // vuota per scelta
    EXPECT_EQ(DashboardLayout::parse("1;").text(), "1;");
    EXPECT_EQ(DashboardLayout::parse("rotto"), DashboardLayout::standard());
}

TEST(DashboardLayout, EditingAndRows) {
    auto l = DashboardLayout::parse("1;kpi:6,trend:3,losses:2,states:2");
    l.move("states", 0);
    EXPECT_EQ(ids(l), "states:2 kpi:6 trend:3 losses:2 ");
    l.move("states", 2);
    l.move("kpi", -5);
    EXPECT_EQ(ids(l), "kpi:6 trend:3 states:2 losses:2 ");
    l.setUnits("trend", 2);
    l.setUnits("kpi", 2);
    l.setUnits("losses", 5);
    l.addFirst("trend");
    ASSERT_EQ(l.rows(false).size(), 2u);
    EXPECT_EQ(l.rows(false)[1].size(), 3u);
    EXPECT_EQ(l.rows(true).size(), 3u);  // un terzo diventa meta'
    l.remove("kpi");
    l.remove("kpi");
    EXPECT_EQ(ids(l), "trend:2 states:2 losses:2 ");
}

TEST_F(DashboardPageTest, EveryWidgetCanBeShownAndEdited) {
    std::string all = "1;";
    for (const auto& w : widgetCatalog()) all += (all.size() > 2 ? "," : "") + std::string(w.id) + ":" + std::to_string(w.units);
    store.text = all;
    page->load();
    EXPECT_EQ(page->dashboardLayout().items().size(), widgetCatalog().size());
    draw();
    EXPECT_EQ(overlaps(), 0);
    page->edit();
    draw();
    EXPECT_EQ(overlaps(), 0);
    page->resize(0, 0, 1080, 600);
    draw();
    EXPECT_EQ(overlaps(), 0);
}

TEST_F(DashboardPageTest, ChangesAreKeptOnlyWhenSaved) {
    page->load();
    page->edit();
    page->addWidget("heatmap");
    draw();
    page->cancel();
    EXPECT_FALSE(page->dashboardLayout().contains("heatmap"));
    page->edit();
    page->addWidget("active_alarms");
    draw();
    store.error = "rete assente";
    page->save();
    EXPECT_TRUE(page->editing());
    EXPECT_NE(notice.find("rete assente"), std::string::npos);
    store.error.clear();
    page->save();
    EXPECT_FALSE(page->editing());
    EXPECT_EQ(DashboardLayout::parse(store.text), page->dashboardLayout());
    page->load();
    EXPECT_EQ(page->dashboardLayout().items()[0].widget->id, "active_alarms");
}

TEST_F(DashboardPageTest, NewWidgetsGetDataEvenBeforeTheWindowIsShown) {
    page->hide();
    store.text = "1;heatmap:3,mttr:3";
    page->load();
    EXPECT_EQ(refreshes, 1);
}

TEST_F(DashboardPageTest, LateAnswerForThePreviousUserIsIgnored) {
    store.delayed = true;
    store.text = "1;heatmap:6";
    page->load();
    page->edit();
    EXPECT_FALSE(page->editing());  // non ancora letta
    const auto late = store.answer;
    store.text = "1;trend:6";
    page->load();
    store.answer();
    late();
    EXPECT_EQ(ids(page->dashboardLayout()), "trend:6 ");
}

TEST_F(DashboardPageTest, DraggingATitleMovesTheWidget) {
    store.text = "1;trend:3,production:3,losses:2";
    page->load();
    page->edit();
    draw();
    auto* first = bar(0);
    const auto* last = bar(2);
    const auto send = [&](int event, int x, int y) { Fl::e_x = x; Fl::e_y = y; Fl::e_keysym = FL_Button + FL_LEFT_MOUSE; return first->handle(event); };
    EXPECT_EQ(send(FL_PUSH, first->x() + 20, first->y() + 10), 1);
    send(FL_DRAG, last->x() + 60, last->y() + 100);
    send(FL_RELEASE, last->x() + 60, last->y() + 100);  // anche sopra il grafico, non solo sul titolo
    EXPECT_EQ(ids(page->dashboardLayout()), "production:3 losses:2 trend:3 ");
}

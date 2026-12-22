#pragma once
#include <FL/Fl_Double_Window.H>

#include <array>
#include <memory>

#include "dashboard/Pages.h"

namespace im::dashboard {

class MainWindow : public Fl_Double_Window {
public:
    MainWindow(Application& app, int w, int h);
    ~MainWindow() override;

    void navigate(ui::PageId id);
    charts::FilterManager& filters() { return filters_; }
    Page& page(ui::PageId id) { return *pages_[static_cast<std::size_t>(id)]; }
    bool hasData() const { return snapshot_ && analytics_; }
    std::uint64_t analyticsCount() const { return analyticsCount_; }
    void resize(int x, int y, int w, int h) override;
    int handle(int event) override;

private:
    class LoadingOverlay;
    void layout();
    void onSnapshot(PlantSnapshotPtr s);
    void onStatus(const std::string& message, bool ready);
    void requestAnalytics();
    void updateVisiblePage();
    void exportChart(charts::BaseChart& chart, charts::ExportKind kind);
    static void onTimer(void* self);

    Application& app_;
    charts::FilterManager filters_;
    charts::ChartEngine charts_;
    UiContext context_;
    ui::CustomSidebar* sidebar_;
    ui::CustomHeader* header_;
    ui::FilterBar* filterBar_;
    ui::StatusBar* statusBar_;
    LoadingOverlay* overlay_;
    std::array<Page*, ui::kPageCount> pages_{};
    ui::PageId active_ = ui::PageId::Dashboard;

    PlantSnapshotPtr snapshot_;
    std::shared_ptr<const AnalyticsResult> analytics_;
    std::uint64_t analyticsCount_ = 0;
    TimeMs lastRequest_ = 0;
};

}  // namespace im::dashboard

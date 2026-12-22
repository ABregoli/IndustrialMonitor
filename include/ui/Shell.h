#pragma once
// Elementi fissi della finestra: barra laterale, intestazione, barra filtri, barra di stato.
#include <FL/Fl_Group.H>

#include <array>

#include "charts/ChartFilterManager.h"
#include "core/Config.h"
#include "ui/Widgets.h"

namespace im::ui {

enum class PageId { Dashboard, Machines, Lines, Oee, Alarms, Events, Reports, Mapping, Settings, Setup, Users };
inline constexpr int kPageCount = 11;

class CustomSidebar : public Fl_Widget {
public:
    CustomSidebar(std::function<void(PageId)> navigate, std::function<void()> logout);
    void setUser(std::string name, std::string role, std::string location);
    void setActive(PageId id) { active_ = id; redraw(); }
    void setAlarmBadge(int count) { if (count != badge_) { badge_ = count; redraw(); } }
    void setAvailable(PageId id, bool available);
    int handle(int event) override;
    static const char* pageTitle(PageId id);

protected:
    void draw() override;

private:
    int itemAt(int my) const;  // kLogout sul pulsante di uscita
    static constexpr int kLogout = 100;
    std::function<void(PageId)> navigate_;
    std::function<void()> logout_;
    std::string user_, role_, location_;
    PageId active_ = PageId::Dashboard;
    std::vector<int> items_;  // pagine mostrate, dall'alto
    int hot_ = -1, badge_ = 0;
};

class CustomHeader : public Fl_Group {
public:
    CustomHeader(std::function<void()> openAlarms);
    void setPlant(const AppConfig& config);
    void setSnapshot(const PlantSnapshot& s, const AppConfig& config);
    void tick() { redraw(); }  // aggiorna l'orologio
    void resize(int x, int y, int w, int h) override;

protected:
    void draw() override;

private:
    AlarmIndicator* alarms_;
    std::string plant_, code_, shift_ = "-", source_ = "-";
    RunMode mode_ = RunMode::Simulation;
    bool connected_ = false;
};

class FilterBar : public Fl_Group {
public:
    FilterBar(charts::FilterManager& filters, QuickRange defaultRange);
    void setConfig(const AppConfig& config);
    void resize(int x, int y, int w, int h) override;

protected:
    void draw() override;

private:
    void sync(const FilterState& s);
    void applyDates();
    void fillMachines();
    charts::FilterManager& filters_;
    AppConfig config_;
    CustomChoice *plant_, *line_, *machine_, *shift_;
    std::array<CustomButton*, 5> quick_{};
    CustomInput *from_, *to_;
    CustomButton *apply_, *reset_;
};

class StatusBar : public Fl_Widget {
public:
    StatusBar() : Fl_Widget(0, 0, 10, 26) {}
    void setMessage(std::string s, bool error = false) { message_ = std::move(s); error_ = error; redraw(); }
    void setInfo(std::string s) { if (s != info_) { info_ = std::move(s); redraw(); } }

protected:
    void draw() override;

private:
    std::string message_ = "Pronto", info_;
    bool error_ = false;
};

}  // namespace im::ui

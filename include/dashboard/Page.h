#pragma once
#include <FL/Fl_Scroll.H>

#include <functional>
#include <initializer_list>
#include <memory>

#include "charts/ChartEngine.h"
#include "auth/Users.h"
#include "core/PlantService.h"
#include "ui/Shell.h"
#include "ui/Widgets.h"

namespace im::dashboard {

struct UiContext {
    PlantService& app;
    charts::FilterManager& filters;
    charts::ChartEngine& charts;
    std::function<void(ui::PageId)> navigate;
    std::function<void(const std::string& message, bool error)> notify;
    std::function<void(const std::string& reason)> logout;
    UserService* users = nullptr;  // nullo: accesso con chiave locale, utenti non modificabili
    DashboardStore* dashboards = nullptr;
    std::function<void()> refresh;  // riporta gli ultimi dati nella pagina visibile
    User user;                     // chi sta usando il programma
};

// Schermata a scorrimento verticale con disposizione ricalcolata a ogni ridimensionamento.
class Page : public Fl_Scroll {
public:
    explicit Page(UiContext& ctx);
    void resize(int x, int y, int w, int h) override;
    void relayout();
    // Chiamati solo sulla pagina visibile e quando la pagina viene aperta.
    virtual void onSnapshot(const PlantSnapshot&) {}
    virtual void onAnalytics(const AnalyticsResult&) {}
    virtual void onShow() {}

protected:
    // Dispone i figli da (x, y) su una larghezza w; h e' l'altezza visibile. Restituisce l'altezza usata.
    virtual int layoutContent(int x, int y, int w, int h) = 0;

    // Affianca i widget in una riga con larghezze proporzionali; restituisce la y successiva.
    // Le righe alte almeno kStretchRow (grafici e tabelle) crescono per riempire gli schermi grandi.
    static constexpr int kStretchRow = 240;
    int row(int x, int y, int w, int h, const std::vector<std::pair<Fl_Widget*, double>>& items);
    static int grid(int x, int y, int w, int itemH, int minItemW, const std::vector<Fl_Widget*>& items);

    template <typename Chart, typename... Args>
    Chart* addChart(std::string title, charts::ChartEngine::Items items, bool timeAxis, Args&&... args) {
        auto* c = new Chart(0, 0, 100, 100, std::move(title), std::forward<Args>(args)...);
        ctx_.charts.attach(*c, items, timeAxis);
        add(new ui::CustomChart(c));
        return c;
    }
    static Fl_Widget* card(charts::BaseChart* c) { return c->parent(); }

    UiContext& ctx_;

private:
    double stretch_ = 1;
    int stretchable_ = 0;
};

}  // namespace im::dashboard

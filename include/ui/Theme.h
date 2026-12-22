#pragma once
#include <FL/Enumerations.H>

#include <string>

#include "charts/BaseChart.h"
#include "core/Types.h"

namespace im::ui {

// Sistema grafico condiviso: colori, caratteri e metriche di tutti i componenti.
struct Theme {
    Fl_Color background, sidebar, header, surface, surfaceAlt, surfaceHover, border;
    Fl_Color textPrimary, textSecondary, textMuted, accent, accentText, grid;
    Fl_Color good, warning, serious, critical, info, neutral;
    Fl_Color seriesOee, seriesAvailability, seriesPerformance, seriesQuality, seriesTarget;

    static constexpr Fl_Font regular = FL_HELVETICA;
    static constexpr Fl_Font bold = FL_HELVETICA_BOLD;
    int sizeSmall = 12, sizeNormal = 13, sizeTitle = 15, sizeLarge = 26;

    static constexpr int gap = 12;      // distanza fra le schede
    static constexpr int padding = 14;  // margine interno delle schede
    static constexpr int radius = 8;

    Fl_Color status(MachineStatus s) const;
    Fl_Color severity(AlarmSeverity s) const;
    // Colore secondo le soglie configurate; neutro se il valore non e' definito.
    Fl_Color level(const std::optional<double>& value, double good, double warning) const;
    charts::ChartTheme chartTheme() const;

    // Legge il tema e lo applica a FLTK. Lancia std::runtime_error se il file non e' valido.
    static void load(const std::string& utf8Path);
    static const Theme& get();
};

// Primitive di disegno comuni.
namespace draw {
void text(const std::string& s, int x, int baseline, Fl_Color c, int size, bool bold = false);
void textIn(const std::string& s, int x, int y, int w, int h, Fl_Color c, int size, Fl_Align align, bool bold = false);  // tronca con "..."
int width(const std::string& s, int size, bool bold = false);
std::string fit(const std::string& s, int maxWidth, int size, bool bold = false);
void panel(int x, int y, int w, int h, Fl_Color fill, Fl_Color border, int radius = Theme::radius);
}  // namespace draw

enum class Icon { Dashboard, Machine, Line, Gauge, Bell, History, Report, Settings, Refresh, Check, Menu, User, Plug };
void drawIcon(Icon icon, int cx, int cy, Fl_Color c);  // dentro un quadrato di 18 px

std::string percent(const std::optional<double>& v, int decimals = 1);
std::string number(double v, int decimals = 0);
// Legge un numero scritto a mano. Con decimali valgono sia la virgola sia il punto;
// senza decimali il punto separa le migliaia, come nei valori mostrati.
bool parseNumber(const std::string& text, int decimals, double& out);

}  // namespace im::ui

#include "ui/Theme.h"

#include <FL/Fl.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/fl_message.H>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "core/Path.h"

namespace im::ui {
namespace {
Theme current;

Fl_Color parseColor(const std::string& s) {
    if (s.size() != 7 || s[0] != '#' || s.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        throw std::runtime_error("colore non valido '" + s + "'");
    const auto v = std::stoul(s.substr(1), nullptr, 16);
    // Il nero assoluto e' indistinguibile da "indice 0" della tavolozza FLTK.
    return v == 0 ? FL_BLACK : fl_rgb_color(static_cast<uchar>(v >> 16), static_cast<uchar>(v >> 8 & 0xFF), static_cast<uchar>(v & 0xFF));
}

// Riquadro piatto usato dai widget nativi (campi, menu) al posto dei bordi 3D.
void flatBox(int x, int y, int w, int h, Fl_Color c) {
    fl_color(c);
    fl_rectf(x, y, w, h);
}
void fieldBox(int x, int y, int w, int h, Fl_Color c) {
    draw::panel(x, y, w, h, c, Theme::get().border, 5);
}
}  // namespace

const Theme& Theme::get() { return current; }

void Theme::load(const std::string& path) {
    std::ifstream in(pathFromUtf8(path));
    if (!in) throw std::runtime_error("Tema non trovato: " + path);
    Theme t{};
    std::string regularFont, semibold;
    try {
        const auto j = nlohmann::json::parse(in);
        const auto& c = j.at("colors");
        const auto col = [&](const char* k) { return parseColor(c.at(k).get<std::string>()); };
        t.background = col("background"); t.sidebar = col("sidebar"); t.header = col("header");
        t.surface = col("surface"); t.surfaceAlt = col("surfaceAlt"); t.surfaceHover = col("surfaceHover"); t.border = col("border");
        t.textPrimary = col("textPrimary"); t.textSecondary = col("textSecondary"); t.textMuted = col("textMuted");
        t.accent = col("accent"); t.accentText = col("accentText"); t.grid = col("grid");
        t.good = col("good"); t.warning = col("warning"); t.serious = col("serious"); t.critical = col("critical");
        t.info = col("info"); t.neutral = col("neutral");
        t.seriesOee = col("seriesOee"); t.seriesAvailability = col("seriesAvailability"); t.seriesPerformance = col("seriesPerformance");
        t.seriesQuality = col("seriesQuality"); t.seriesTarget = col("seriesTarget");
        const auto& f = j.at("fonts");
        regularFont = f.at("regular");
        semibold = f.at("semibold");
        t.sizeSmall = f.value("sizeSmall", t.sizeSmall);
        t.sizeNormal = f.value("sizeNormal", t.sizeNormal);
        t.sizeTitle = f.value("sizeTitle", t.sizeTitle);
        t.sizeLarge = f.value("sizeLarge", t.sizeLarge);
    } catch (const std::exception& e) {
        throw std::runtime_error("Tema non valido (" + path + "): " + e.what());
    }
    current = t;

    // FLTK conserva il puntatore al nome: serve memoria che duri quanto il programma.
    static std::string regularName, boldName;
    regularName = " " + regularFont;
    boldName = " " + semibold;
    Fl::set_font(regular, regularName.c_str());
    Fl::set_font(bold, boldName.c_str());

    uchar r, g, b;
    Fl::get_color(t.surfaceAlt, r, g, b); Fl::background(r, g, b);
    Fl::get_color(t.surfaceAlt, r, g, b); Fl::background2(r, g, b);
    Fl::get_color(t.textPrimary, r, g, b); Fl::foreground(r, g, b);
    Fl::get_color(t.accent, r, g, b); Fl::set_color(FL_SELECTION_COLOR, r, g, b);
    Fl::get_color(t.textMuted, r, g, b); Fl::set_color(FL_INACTIVE_COLOR, r, g, b);
    Fl::set_boxtype(FL_UP_BOX, flatBox, 1, 1, 2, 2);
    Fl::set_boxtype(FL_DOWN_BOX, fieldBox, 6, 2, 12, 4);
    Fl::set_boxtype(FL_THIN_UP_BOX, flatBox, 1, 1, 2, 2);
    Fl::set_boxtype(FL_THIN_DOWN_BOX, flatBox, 1, 1, 2, 2);
    Fl::visible_focus(0);
    FL_NORMAL_SIZE = t.sizeNormal;
    Fl::scrollbar_size(12);
    Fl_Tooltip::color(t.surfaceHover);
    Fl_Tooltip::textcolor(t.textPrimary);
    Fl_Tooltip::font(regular);
    Fl_Tooltip::size(t.sizeSmall);
    Fl_Tooltip::delay(0.5f);
    fl_message_font(regular, t.sizeNormal);
}

Fl_Color Theme::status(MachineStatus s) const {
    switch (s) {
        case MachineStatus::Running: return good;
        case MachineStatus::Stopped: return serious;
        case MachineStatus::Alarm: return critical;
        case MachineStatus::Warning: return warning;
        case MachineStatus::Maintenance: return info;
        case MachineStatus::Offline: return neutral;
    }
    return neutral;
}

Fl_Color Theme::severity(AlarmSeverity s) const {
    switch (s) {
        case AlarmSeverity::Critical: return critical;
        case AlarmSeverity::High: return serious;
        case AlarmSeverity::Medium: return warning;
        case AlarmSeverity::Low: return info;
        case AlarmSeverity::Information: return neutral;
    }
    return neutral;
}

Fl_Color Theme::level(const std::optional<double>& v, double goodAt, double warningAt) const {
    if (!v) return neutral;
    return *v >= goodAt ? good : *v >= warningAt ? warning : critical;
}

charts::ChartTheme Theme::chartTheme() const {
    charts::ChartTheme c;
    c.surface = surface; c.text = textPrimary; c.textSecondary = textSecondary; c.textMuted = textMuted; c.grid = grid;
    c.accent = accent; c.critical = critical; c.tooltip = background; c.selection = surfaceHover;
    c.fontRegular = regular; c.fontBold = bold; c.textSize = sizeSmall; c.titleSize = sizeTitle - 1;
    return c;
}

namespace draw {
void text(const std::string& s, int x, int y, Fl_Color c, int size, bool bold) {
    fl_font(bold ? Theme::bold : Theme::regular, size);
    fl_color(c);
    fl_draw(s.c_str(), static_cast<int>(s.size()), x, y);
}
int width(const std::string& s, int size, bool bold) {
    fl_font(bold ? Theme::bold : Theme::regular, size);
    return static_cast<int>(fl_width(s.c_str(), static_cast<int>(s.size())) + 0.999);
}
std::string fit(const std::string& s, int maxWidth, int size, bool bold) {
    if (width(s, size, bold) <= maxWidth) return s;
    std::string t = s;
    while (!t.empty() && width(t + "…", size, bold) > maxWidth) {
        while (t.size() > 1 && (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80) t.pop_back();
        t.pop_back();
    }
    return t.empty() ? t : t + "…";
}
void textIn(const std::string& s, int x, int y, int w, int h, Fl_Color c, int size, Fl_Align align, bool bold) {
    const std::string t = fit(s, w, size, bold);
    const int tw = width(t, size, bold);
    int tx = x;
    if (align & FL_ALIGN_RIGHT) tx = x + w - tw;
    else if (!(align & FL_ALIGN_LEFT)) tx = x + (w - tw) / 2;
    text(t, tx, y + (h + fl_height()) / 2 - fl_descent(), c, size, bold);
}
void panel(int x, int y, int w, int h, Fl_Color fill, Fl_Color border, int r) {
    fl_color(border);
    fl_rounded_rectf(x, y, w, h, r);
    fl_color(fill);
    fl_rounded_rectf(x + 1, y + 1, w - 2, h - 2, std::max(1, r - 1));
}
}  // namespace draw

void drawIcon(Icon icon, int cx, int cy, Fl_Color c) {
    fl_color(c);
    fl_line_style(FL_SOLID | FL_CAP_ROUND | FL_JOIN_ROUND, 2);
    switch (icon) {
        case Icon::Dashboard:
            fl_rect(cx - 7, cy - 7, 6, 6); fl_rect(cx + 2, cy - 7, 6, 6); fl_rect(cx - 7, cy + 2, 6, 6); fl_rect(cx + 2, cy + 2, 6, 6);
            break;
        case Icon::Machine:
            fl_rect(cx - 8, cy - 1, 17, 9);
            fl_line(cx - 5, cy - 1, cx - 5, cy - 7); fl_line(cx - 5, cy - 7, cx + 1, cy - 7); fl_line(cx + 1, cy - 7, cx + 1, cy - 1);
            fl_line(cx - 4, cy + 4, cx - 3, cy + 4); fl_line(cx + 1, cy + 4, cx + 5, cy + 4);
            break;
        case Icon::Line:
            fl_line(cx - 8, cy + 6, cx + 8, cy + 6);
            fl_rect(cx - 8, cy - 4, 5, 6); fl_rect(cx - 1, cy - 4, 5, 6); fl_line(cx + 7, cy - 4, cx + 7, cy + 1);
            break;
        case Icon::Gauge:
            fl_arc(cx - 8, cy - 7, 17, 17, 0, 180);
            fl_line(cx, cy + 2, cx + 4, cy - 3); fl_line(cx - 8, cy + 6, cx + 8, cy + 6);
            break;
        case Icon::Bell:
            fl_arc(cx - 5, cy - 7, 11, 11, 0, 180);
            fl_line(cx - 5, cy - 2, cx - 6, cy + 4); fl_line(cx + 5, cy - 2, cx + 6, cy + 4); fl_line(cx - 7, cy + 4, cx + 7, cy + 4);
            fl_line(cx - 1, cy + 7, cx + 1, cy + 7);
            break;
        case Icon::History:
            fl_arc(cx - 7, cy - 7, 15, 15, 0, 360);
            fl_line(cx, cy - 4, cx, cy); fl_line(cx, cy, cx + 3, cy + 2);
            break;
        case Icon::Report:
            fl_rect(cx - 6, cy - 8, 13, 17);
            fl_line(cx - 3, cy - 3, cx + 3, cy - 3); fl_line(cx - 3, cy + 1, cx + 3, cy + 1); fl_line(cx - 3, cy + 5, cx, cy + 5);
            break;
        case Icon::Settings:
            for (int i = -1; i <= 1; ++i) fl_line(cx - 7, cy + i * 5, cx + 7, cy + i * 5);
            fl_line(cx - 3, cy - 7, cx - 3, cy - 3); fl_line(cx + 3, cy - 2, cx + 3, cy + 2); fl_line(cx - 1, cy + 3, cx - 1, cy + 7);
            break;
        case Icon::Refresh:
            fl_arc(cx - 6, cy - 6, 13, 13, 60, 360);
            fl_line(cx + 3, cy - 7, cx + 3, cy - 2); fl_line(cx + 3, cy - 2, cx + 7, cy - 3);
            break;
        case Icon::Check:
            fl_line(cx - 5, cy, cx - 1, cy + 4); fl_line(cx - 1, cy + 4, cx + 6, cy - 4);
            break;
        case Icon::Menu:
            for (int i = -1; i <= 1; ++i) fl_line(cx - 7, cy + i * 5, cx + 7, cy + i * 5);
            break;
        case Icon::Plug:  // due nodi collegati
            fl_rect(cx - 8, cy - 7, 6, 6); fl_rect(cx + 3, cy + 2, 6, 6);
            fl_line(cx - 2, cy - 4, cx + 6, cy - 4); fl_line(cx + 6, cy - 4, cx + 6, cy + 2);
            break;
        case Icon::User:
            fl_arc(cx - 4, cy - 8, 8, 8, 0, 360);
            fl_arc(cx - 7, cy + 2, 14, 13, 0, 180);
            break;
    }
    fl_line_style(0);
}

std::string number(double v, int decimals) { return charts::BaseChart::formatNumber(v, decimals); }
bool parseNumber(const std::string& text, int decimals, double& out) {
    std::string s = text;
    s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
    if (decimals == 0 || s.find(',') != std::string::npos) s.erase(std::remove(s.begin(), s.end(), '.'), s.end());
    std::replace(s.begin(), s.end(), ',', '.');
    if (s.empty() || s.find_first_not_of("0123456789.-") != std::string::npos) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return *end == '\0' && std::isfinite(out) && (decimals > 0 || out == std::floor(out));
}
std::string percent(const std::optional<double>& v, int decimals) { return v ? number(*v * 100, decimals) + "%" : "N/D"; }

}  // namespace im::ui

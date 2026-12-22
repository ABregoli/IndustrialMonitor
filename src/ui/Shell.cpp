#include "ui/Shell.h"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>

#include "core/Time.h"

namespace im::ui {
namespace {
constexpr int kItemHeight = 44, kSidebarTop = 78, kFooterHeight = 112;
struct PageInfo { const char* title; Icon icon; };
constexpr std::array<PageInfo, kPageCount> kPages{{{"Dashboard", Icon::Dashboard}, {"Macchine", Icon::Machine}, {"Linee", Icon::Line}, {"Analisi OEE", Icon::Gauge},
                                                   {"Allarmi", Icon::Bell}, {"Registro eventi", Icon::History}, {"Report", Icon::Report}, {"Variabili PLC", Icon::Plug}, {"Impostazioni", Icon::Settings}, {"Stabilimento", Icon::Menu}, {"Utenti", Icon::User}}};
}  // namespace

// ---- CustomSidebar ----------------------------------------------------------

CustomSidebar::CustomSidebar(std::function<void(PageId)> navigate, std::function<void()> logout)
    : Fl_Widget(0, 0, 200, 100), navigate_(std::move(navigate)), logout_(std::move(logout)) {
    for (int i = 0; i < kPageCount; ++i) items_.push_back(i);
}

void CustomSidebar::setAvailable(PageId id, bool available) {
    std::erase(items_, static_cast<int>(id));
    if (available) items_.insert(std::upper_bound(items_.begin(), items_.end(), static_cast<int>(id)), static_cast<int>(id));
    redraw();
}

void CustomSidebar::setUser(std::string name, std::string role, std::string location) {
    user_ = std::move(name);
    role_ = std::move(role);
    location_ = std::move(location);
    redraw();
}

const char* CustomSidebar::pageTitle(PageId id) { return kPages[static_cast<std::size_t>(id)].title; }

int CustomSidebar::itemAt(int my) const {
    if (my >= y() + h() - 42) return my < y() + h() - 8 ? kLogout : -1;
    const int i = (my - y() - kSidebarTop) / kItemHeight;
    return my >= y() + kSidebarTop && i < static_cast<int>(items_.size()) ? items_[static_cast<std::size_t>(i)] : -1;
}

int CustomSidebar::handle(int event) {
    switch (event) {
        case FL_ENTER: return 1;
        case FL_MOVE: if (const int i = itemAt(Fl::event_y()); i != hot_) { hot_ = i; redraw(); } return 1;
        case FL_LEAVE: hot_ = -1; redraw(); return 1;
        case FL_PUSH: if (const int i = itemAt(Fl::event_y()); i == kLogout) logout_(); else if (i >= 0) navigate_(static_cast<PageId>(i)); return 1;
        default: return Fl_Widget::handle(event);
    }
}

void CustomSidebar::draw() {
    const auto& t = Theme::get();
    fl_color(t.sidebar);
    fl_rectf(x(), y(), w(), h());
    fl_color(t.accent);
    fl_rounded_rectf(x() + 16, y() + 18, 32, 32, 7);
    drawIcon(Icon::Gauge, x() + 32, y() + 34, t.accentText);
    draw::text("Industrial", x() + 58, y() + 32, t.textPrimary, t.sizeTitle, true);
    draw::text("Monitor", x() + 58, y() + 49, t.textSecondary, t.sizeNormal);
    for (std::size_t slot = 0; slot < items_.size(); ++slot) {
        const int i = items_[slot];
        const auto& p = kPages[static_cast<std::size_t>(i)];
        const int iy = y() + kSidebarTop + static_cast<int>(slot) * kItemHeight;
        const bool on = static_cast<int>(active_) == i;
        if (on || i == hot_) {
            fl_color(on ? t.surfaceHover : t.surface);
            fl_rounded_rectf(x() + 8, iy + 2, w() - 16, kItemHeight - 4, 6);
        }
        if (on) { fl_color(t.accent); fl_rounded_rectf(x() + 8, iy + 10, 3, kItemHeight - 20, 1); }
        const Fl_Color ink = on ? t.textPrimary : t.textSecondary;
        drawIcon(p.icon, x() + 32, iy + kItemHeight / 2, on ? t.accent : ink);
        draw::textIn(p.title, x() + 54, iy, w() - 90, kItemHeight, ink, t.sizeNormal, FL_ALIGN_LEFT, on);
        if (static_cast<PageId>(i) == PageId::Alarms && badge_ > 0) {
            const std::string s = std::to_string(badge_);
            const int bw = std::max(20, draw::width(s, t.sizeSmall - 1, true) + 12);
            fl_color(t.critical);
            fl_rounded_rectf(x() + w() - bw - 16, iy + kItemHeight / 2 - 9, bw, 18, 9);
            draw::textIn(s, x() + w() - bw - 16, iy + kItemHeight / 2 - 9, bw, 18, FL_WHITE, t.sizeSmall - 1, FL_ALIGN_CENTER, true);
        }
    }
    const int fy = y() + h() - kFooterHeight;
    fl_color(t.border);
    fl_xyline(x() + 16, fy, x() + w() - 17);
    draw::textIn(user_, x() + 16, fy + 8, w() - 32, 18, t.textPrimary, t.sizeNormal, FL_ALIGN_LEFT, true);
    draw::textIn(role_, x() + 16, fy + 26, w() - 32, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
    draw::textIn(location_, x() + 16, fy + 43, w() - 32, 16, t.textMuted, t.sizeSmall, FL_ALIGN_LEFT);
    fl_color(hot_ == kLogout ? t.surfaceHover : t.surface);
    fl_rounded_rectf(x() + 12, y() + h() - 42, w() - 24, 32, 6);
    draw::textIn("Esci", x() + 12, y() + h() - 42, w() - 24, 32, t.textPrimary, t.sizeNormal, FL_ALIGN_CENTER);
    fl_color(t.border);
    fl_yxline(x() + w() - 1, y(), y() + h());
}

// ---- CustomHeader -----------------------------------------------------------

CustomHeader::CustomHeader(std::function<void()> openAlarms) : Fl_Group(0, 0, 100, 60), alarms_(new AlarmIndicator) {
    alarms_->onClick = std::move(openAlarms);
    resizable(nullptr);
    end();
}

void CustomHeader::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    const bool narrow = W < 1250;
    alarms_->resize(X + W - (narrow ? 320 : 480), Y + 18, narrow ? 195 : 210, 24);
}

void CustomHeader::setPlant(const AppConfig& c) {
    plant_ = c.plantName;
    code_ = c.plantCode + (c.company.empty() ? "" : "  ·  " + c.company);
    redraw();
}

void CustomHeader::setSnapshot(const PlantSnapshot& s, const AppConfig& c) {
    int unack = 0;
    std::optional<AlarmSeverity> worst;
    for (const auto& a : s.activeAlarms) {
        if (!a.ack) ++unack;
        if (!worst || a.severity < *worst) worst = a.severity;
    }
    alarms_->set(static_cast<int>(s.activeAlarms.size()), unack, worst);
    const auto* sh = c.shift(s.shift.shiftId);
    shift_ = sh ? sh->name + "  " + timeutil::format(s.shift.start, "%H:%M") + "-" + timeutil::format(s.shift.end, "%H:%M") : "Fuori turno";
    mode_ = s.mode;
    connected_ = s.connected;
    source_ = s.source;
    redraw();
}

void CustomHeader::draw() {
    const auto& t = Theme::get();
    fl_color(t.header);
    fl_rectf(x(), y(), w(), h());
    fl_color(t.border);
    fl_xyline(x(), y() + h() - 1, x() + w());
    draw::text(plant_, x() + 18, y() + 28, t.textPrimary, t.sizeTitle + 2, true);
    draw::text(code_, x() + 18, y() + 46, t.textMuted, t.sizeSmall);
    const bool narrow = w() < 1250;
    int px = x() + (narrow ? 225 : 300);
    draw::text("Turno", px, y() + 24, t.textMuted, t.sizeSmall);
    draw::text(shift_, px, y() + 44, t.textPrimary, t.sizeNormal, true);
    px += narrow ? 165 : 190;
    draw::text("Sorgente dati", px, y() + 24, t.textMuted, t.sizeSmall);
    fl_color(connected_ ? t.good : t.critical);
    fl_pie(px, y() + 35, 9, 9, 0, 360);
    const std::string source = source_ + (connected_ ? " connesso" : " disconnesso");
    draw::text(source, px + 15, y() + 44, t.textPrimary, t.sizeNormal, true);
    px += std::max(narrow ? 175 : 215, 15 + draw::width(source, t.sizeNormal, true) + 14);
    if (px + 105 < alarms_->x()) StatusIndicator::drawPill(px, y() + 19, 22, std::string(toString(mode_)), mode_ == RunMode::Live ? t.good : t.info);
    const TimeMs now = timeutil::now();
    draw::textIn(timeutil::format(now, "%H:%M:%S"), x() + w() - 128, y() + 10, 110, 24, t.textPrimary, t.sizeTitle + 3, FL_ALIGN_RIGHT, true);
    draw::textIn(timeutil::format(now, "%d/%m/%Y"), x() + w() - 128, y() + 34, 110, 16, t.textMuted, t.sizeSmall, FL_ALIGN_RIGHT);
    draw_children();
}

// ---- FilterBar --------------------------------------------------------------

FilterBar::FilterBar(charts::FilterManager& filters, QuickRange defaultRange) : Fl_Group(0, 0, 100, 50), filters_(filters) {
    plant_ = new CustomChoice(0, 0, 10, 30, [](int) {});
    line_ = new CustomChoice(0, 0, 10, 30, [this](int id) { filters_.selectLine(id); });
    machine_ = new CustomChoice(0, 0, 10, 30, [this](int id) { filters_.selectMachine(id); });
    shift_ = new CustomChoice(0, 0, 10, 30, [this](int id) { filters_.selectShift(id); });
    static constexpr std::array<const char*, 5> names{"1 h", "8 h", "24 h", "7 g", "30 g"};
    static constexpr std::array<const char*, 5> hints{"Ultima ora", "Ultime 8 ore", "Ultime 24 ore", "Ultimi 7 giorni", "Ultimi 30 giorni"};
    for (std::size_t i = 0; i < quick_.size(); ++i) {
        quick_[i] = new CustomButton(0, 0, 10, 30, names[i], [this, i] { filters_.setQuickRange(static_cast<QuickRange>(i)); }, CustomButton::Kind::Toggle);
        quick_[i]->tooltip(hints[i]);
    }
    from_ = new CustomInput(0, 0, 10, 30, "gg/mm/aaaa hh:mm", [this] { applyDates(); });
    to_ = new CustomInput(0, 0, 10, 30, "gg/mm/aaaa hh:mm", [this] { applyDates(); });
    from_->tooltip("Data iniziale, Invio per applicare");
    to_->tooltip("Data finale, Invio per applicare");
    apply_ = new CustomButton(0, 0, 10, 30, "Applica", [this] { applyDates(); });
    reset_ = new CustomButton(0, 0, 10, 30, "Azzera filtri", [this, defaultRange] { filters_.reset(defaultRange); });
    resizable(nullptr);
    end();
    filters_.subscribe([this](const FilterState& s) { sync(s); });
}

void FilterBar::setConfig(const AppConfig& c) {
    config_ = c;
    plant_->setItems({{0, c.plantName}});
    std::vector<std::pair<int, std::string>> lines{{0, "Tutte le linee"}}, shifts{{0, "Tutti i turni"}};
    for (const auto& l : c.lines) lines.push_back({l.id, l.name});
    for (const auto& s : c.shifts) shifts.push_back({s.id, s.name});
    line_->setItems(std::move(lines));
    shift_->setItems(std::move(shifts));
    sync(filters_.state());
}

void FilterBar::fillMachines() {
    std::vector<std::pair<int, std::string>> items{{0, "Tutte le macchine"}};
    const int line = filters_.state().lineId;
    for (const auto& m : config_.machines) if (!line || m.lineId == line) items.push_back({m.id, m.code + " " + m.name});
    machine_->setItems(std::move(items));
}

void FilterBar::sync(const FilterState& s) {
    fillMachines();
    line_->select(s.lineId);
    machine_->select(s.machineId);
    shift_->select(s.shiftId);
    for (std::size_t i = 0; i < quick_.size(); ++i) quick_[i]->setOn(static_cast<QuickRange>(i) == s.range);
    const auto r = s.resolve(timeutil::now());
    from_->value(timeutil::format(r.from, "%d/%m/%Y %H:%M").c_str());
    to_->value(timeutil::format(r.to, "%d/%m/%Y %H:%M").c_str());
    from_->setInvalid(false);
    to_->setInvalid(false);
}

void FilterBar::applyDates() {
    const auto from = timeutil::parse(from_->value()), to = timeutil::parse(to_->value());
    const bool ordered = from && to && *to > *from;
    from_->setInvalid(!from || (to && !ordered));
    to_->setInvalid(!to || (from && !ordered));
    if (ordered) filters_.setInterval(*from, *to);
}

void FilterBar::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    const int y0 = Y + (H - 30) / 2, gap = 6;
    // Le larghezze si adattano: sotto i ~1300 px si restringono prima le scelte.
    const int fixed = 5 * 46 + 4 * 2 + 2 * 128 + 72 + 104 + 11 * gap + 24;
    const int choice = std::clamp((W - fixed) / 4, 84, 180);
    int cx = X + 12;
    const auto place = [&](Fl_Widget* o, int width, int after) { o->resize(cx, y0, width, 30); cx += width + after; };
    for (auto* c : {plant_, line_, machine_, shift_}) place(c, choice, gap);
    cx += gap;
    for (auto* b : quick_) place(b, 46, 2);
    cx += gap;
    place(from_, 128, gap);
    place(to_, 128, gap);
    place(apply_, 72, gap);
    place(reset_, 104, 0);
}

void FilterBar::draw() {
    fl_color(Theme::get().background);
    fl_rectf(x(), y(), w(), h());
    draw_children();
}

// ---- StatusBar --------------------------------------------------------------

void StatusBar::draw() {
    const auto& t = Theme::get();
    fl_color(t.header);
    fl_rectf(x(), y(), w(), h());
    fl_color(t.border);
    fl_xyline(x(), y(), x() + w());
    const int info = draw::width(info_, t.sizeSmall);
    draw::textIn(message_, x() + 14, y(), w() - info - 40, h(), error_ ? t.critical : t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
    draw::textIn(info_, x() + w() - info - 14, y(), info + 2, h(), t.textMuted, t.sizeSmall, FL_ALIGN_LEFT);
}

}  // namespace im::ui

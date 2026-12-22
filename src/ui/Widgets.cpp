#include "ui/Widgets.h"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Double_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>

namespace im::ui {

namespace {
class ConfirmWindow : public Fl_Double_Window {
public:
    ConfirmWindow(const std::string& question, const std::string& accept) : Fl_Double_Window(10, 10, "Industrial Monitor"), question_(question) {
        const auto& t = Theme::get();
        for (std::size_t at = 0; (at = question_.find('@', at)) != std::string::npos; at += 2) question_.insert(at, "@");  // '@' per FLTK e' un simbolo
        fl_font(Theme::regular, t.sizeNormal);
        int tw = kTextWidth, th = 0;
        fl_measure(question_.c_str(), tw, th);
        const int width = kTextWidth + 40, height = th + 92;
        color(t.surface);
        auto* text = new Fl_Box(20, 18, kTextWidth + 4, th + 6);
        text->label(question_.c_str());
        text->labelfont(Theme::regular);
        text->labelsize(t.sizeNormal);
        text->labelcolor(t.textPrimary);
        text->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_WRAP);
        auto* ok = new CustomButton(0, height - 50, 10, 32, accept, [this] { accepted_ = true; hide(); }, CustomButton::Kind::Primary);
        const int w = std::max(100, ok->preferredWidth());
        ok->resize(width - 20 - w, height - 50, w, 32);
        new CustomButton(width - 20 - w - 108, height - 50, 100, 32, "Annulla", [this] { hide(); });
        end();
        const auto* owner = Fl::first_window();
        if (owner) resize(owner->x() + (owner->w() - width) / 2, owner->y() + (owner->h() - height) / 2, width, height);
        else size(width, height);
        set_modal();
    }
    int handle(int event) override {
        if (event == FL_KEYBOARD || event == FL_SHORTCUT) {
            if (Fl::event_key() == FL_Escape) { hide(); return 1; }
            if (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter) { accepted_ = true; hide(); return 1; }
        }
        return Fl_Double_Window::handle(event);
    }
    bool ask() {
        show();
        while (shown()) Fl::wait();
        return accepted_;
    }

private:
    static constexpr int kTextWidth = 440;
    std::string question_;
    bool accepted_ = false;
};
}  // namespace

bool confirm(const std::string& question, const std::string& accept) { return ConfirmWindow(question, accept).ask(); }

// ---- CustomButton -----------------------------------------------------------

CustomButton::CustomButton(int x, int y, int w, int h, std::string label, std::function<void()> action, Kind kind)
    : Fl_Button(x, y, w, h), text_(std::move(label)), action_(std::move(action)), kind_(kind) {
    callback([](Fl_Widget* self, void*) { if (auto* b = static_cast<CustomButton*>(self); b->action_) b->action_(); });
}

int CustomButton::preferredWidth() const { return draw::width(text_, Theme::get().sizeNormal, kind_ == Kind::Primary) + 26; }

int CustomButton::handle(int event) {
    if (event == FL_ENTER || event == FL_LEAVE) {
        hot_ = event == FL_ENTER;
        redraw();
        return 1;
    }
    return Fl_Button::handle(event);
}

void CustomButton::draw() {
    const auto& t = Theme::get();
    const bool filled = kind_ == Kind::Primary || (kind_ == Kind::Toggle && on_);
    Fl_Color fill = filled ? t.accent : t.surfaceAlt, border = filled ? t.accent : t.border, ink = filled ? t.accentText : t.textSecondary;
    if (!active_r()) { fill = t.surfaceAlt; border = t.border; ink = t.textMuted; }
    else if (value()) fill = fl_color_average(fill, FL_BLACK, 0.8f);
    else if (hot_) { fill = filled ? fl_color_average(fill, FL_WHITE, 0.88f) : t.surfaceHover; if (!filled) ink = t.textPrimary; }
    draw::panel(x(), y(), w(), h(), fill, border, 5);
    draw::textIn(text_, x() + 6, y(), w() - 12, h(), ink, t.sizeNormal, FL_ALIGN_CENTER, kind_ == Kind::Primary);
}

// ---- CustomChoice -----------------------------------------------------------

CustomChoice::CustomChoice(int x, int y, int w, int h, std::function<void(int)> changed) : Fl_Choice(x, y, w, h), changed_(std::move(changed)) {
    const auto& t = Theme::get();
    color(t.surfaceAlt);
    textcolor(t.textPrimary);
    textfont(Theme::regular);
    textsize(t.sizeNormal);
    selection_color(t.accent);
    callback([](Fl_Widget* self, void*) { if (auto* c = static_cast<CustomChoice*>(self); c->changed_) c->changed_(c->selected()); });
}

void CustomChoice::setItems(std::vector<std::pair<int, std::string>> items) {
    if (items == items_) return;
    const int keep = selected();
    items_ = std::move(items);
    clear();
    for (const auto& [id, label] : items_) {
        std::string escaped;
        for (char c : label) { if (c == '/' || c == '\\' || c == '&' || c == '_') escaped += '\\'; escaped += c; }
        add(escaped.c_str(), 0, nullptr);
    }
    value(0);
    select(keep);
}

void CustomChoice::select(int id) {
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (items_[i].first == id) { if (value() != static_cast<int>(i)) { value(static_cast<int>(i)); redraw(); } return; }
}

int CustomChoice::selected() const {
    const int i = value();
    return i >= 0 && i < static_cast<int>(items_.size()) ? items_[static_cast<std::size_t>(i)].first : 0;
}

void CustomChoice::draw() {
    const auto& t = Theme::get();
    draw::panel(x(), y(), w(), h(), t.surfaceAlt, t.border, 5);
    const int i = value();
    if (i >= 0 && i < static_cast<int>(items_.size()))
        draw::textIn(items_[static_cast<std::size_t>(i)].second, x() + 10, y(), w() - 32, h(), active_r() ? t.textPrimary : t.textMuted, t.sizeNormal, FL_ALIGN_LEFT);
    fl_color(t.textSecondary);
    fl_line_style(FL_SOLID | FL_CAP_ROUND, 2);
    const int cx = x() + w() - 14, cy = y() + h() / 2;
    fl_line(cx - 4, cy - 2, cx, cy + 2);
    fl_line(cx, cy + 2, cx + 4, cy - 2);
    fl_line_style(0);
}

// ---- CustomInput ------------------------------------------------------------

CustomInput::CustomInput(int x, int y, int w, int h, std::string placeholder, std::function<void()> submitted, bool onChange)
    : Fl_Input(x, y, w, h), placeholder_(std::move(placeholder)), submitted_(std::move(submitted)) {
    const auto& t = Theme::get();
    color(t.surfaceAlt);
    textcolor(t.textPrimary);
    textfont(Theme::regular);
    textsize(t.sizeNormal);
    cursor_color(t.textPrimary);
    selection_color(t.accent);
    when(static_cast<uchar>(onChange ? FL_WHEN_CHANGED : FL_WHEN_ENTER_KEY_ALWAYS));
    callback([](Fl_Widget* self, void*) { if (auto* i = static_cast<CustomInput*>(self); i->submitted_) i->submitted_(); });
}

void CustomInput::setInvalid(bool invalid) {
    textcolor(invalid ? Theme::get().critical : Theme::get().textPrimary);
    redraw();
}

void CustomInput::draw() {
    // Ridisegno completo: quello parziale di Fl_Input lascia vuoto il resto del campo
    // quando il contenitore ha appena ripassato lo sfondo.
    clear_damage(static_cast<uchar>(damage() | FL_DAMAGE_ALL));
    Fl_Input::draw();
    if (size() == 0)  // anche con il cursore nel campo: e' la sua unica etichetta
        draw::textIn(placeholder_, x() + 9, y(), w() - 18, h(), Theme::get().textMuted, Theme::get().sizeNormal, FL_ALIGN_LEFT);
}

// ---- CustomCard -------------------------------------------------------------

CustomCard::CustomCard(int x, int y, int w, int h, std::string title) : Fl_Group(x, y, w, h), title_(std::move(title)) {
    resizable(nullptr);
    end();
}

void CustomCard::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    layout();
}

void CustomCard::draw() {
    const auto& t = Theme::get();
    fl_color(t.background);
    fl_rectf(x(), y(), w(), h());
    draw::panel(x(), y(), w(), h(), t.surface, t.border);
    if (!title_.empty()) draw::textIn(title_, x() + Theme::padding, y() + 10, w() - 2 * Theme::padding, 20, t.textPrimary, t.sizeTitle - 1, FL_ALIGN_LEFT, true);
    drawContent();
    draw_children();
}

CustomChart::CustomChart(charts::BaseChart* chart) : CustomCard(0, 0, 100, 100), chart_(chart) { add(chart); }

// ---- CustomGauge / KpiCard --------------------------------------------------

void CustomGauge::set(std::optional<double> value, double target, Fl_Color color) {
    if (value == value_ && target == target_ && color == color_) return;
    value_ = value;
    target_ = target;
    color_ = color;
    redraw();
}

void CustomGauge::draw() {
    const auto& t = Theme::get();
    fl_color(t.surface);
    fl_rectf(x(), y(), w(), h());
    const int thick = std::max(7, w() / 13), d = std::min(w(), h() * 100 / 80) - thick - 4;
    const int gx = x() + (w() - d) / 2, gy = y() + thick / 2 + 2;
    constexpr double start = 210, sweep = 240;
    fl_line_style(FL_SOLID | FL_CAP_FLAT, thick);
    fl_color(t.grid);
    fl_arc(gx, gy, d, d, start - sweep, start);
    if (value_ && *value_ > 0.002) {
        fl_color(color_);
        fl_arc(gx, gy, d, d, start - sweep * std::clamp(*value_, 0.0, 1.0), start);
    }
    fl_line_style(FL_SOLID, 2);
    if (target_ > 0) {
        const double a = (start - sweep * std::clamp(target_, 0.0, 1.0)) * 3.14159265358979 / 180;
        const double cx = gx + d / 2.0, cy = gy + d / 2.0, r0 = d / 2.0 - thick / 2.0 - 2, r1 = d / 2.0 + thick / 2.0 + 2;
        fl_color(t.textPrimary);
        fl_line(static_cast<int>(std::lround(cx + r0 * std::cos(a))), static_cast<int>(std::lround(cy - r0 * std::sin(a))),
                static_cast<int>(std::lround(cx + r1 * std::cos(a))), static_cast<int>(std::lround(cy - r1 * std::sin(a))));
    }
    fl_line_style(0);
    const int size = std::clamp(d / 5, 14, 30);
    draw::textIn(percent(value_), gx + thick, gy + d / 2 - size, d - 2 * thick, size * 2, t.textPrimary, size, FL_ALIGN_CENTER, true);
}

KpiCard::KpiCard(std::string title) : CustomCard(0, 0, 100, 100, std::move(title)), gauge_(new CustomGauge(0, 0, 100, 100)) { add(gauge_); }

void KpiCard::set(std::optional<double> v, double target, Fl_Color color, std::string state, Delta shift, Delta period) {
    gauge_->set(v, target, color);
    target_ = target;
    color_ = color;
    state_ = std::move(state);
    shift_ = std::move(shift);
    period_ = std::move(period);
    redraw();
}

void KpiCard::layout() {
    const int d = std::min(contentH() + 8, contentW() * 46 / 100);
    gauge_->resize(contentX() - 2, contentY() - 2, d, std::min(contentH() + 8, d * 82 / 100));
}

void KpiCard::drawContent() {
    const auto& t = Theme::get();
    const int lx = gauge_->x() + gauge_->w() + 12, right = x() + w() - Theme::padding;
    if (right - lx < 60) return;
    int ly = contentY() - 2;
    if (!state_.empty()) StatusIndicator::drawPill(lx, ly, 20, state_, color_);
    ly += 28;
    draw::textIn("Target " + percent(target_, 0), lx, ly, right - lx, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
    ly += 20;
    for (const auto* d : {&shift_, &period_}) {
        std::string text = "N/D";
        Fl_Color c = t.textMuted;
        if (d->points) {
            const double p = *d->points * 100;
            const bool flat = std::abs(p) < 0.05;
            text = (flat ? "= " : p > 0 ? "▲ +" : "▼ ") + number(flat ? 0 : p, 1) + " pt";
            c = flat ? t.textSecondary : p > 0 ? t.good : t.critical;
        }
        draw::textIn(text, lx, ly, right - lx, 16, c, t.sizeNormal, FL_ALIGN_LEFT, true);
        draw::textIn(d->label, lx, ly + 15, right - lx, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
        ly += 33;
    }
}

// ---- StatTile ---------------------------------------------------------------

void StatTile::set(std::string value, std::string note, Fl_Color marker) {
    if (value == value_ && note == note_ && marker == marker_) return;
    value_ = std::move(value);
    note_ = std::move(note);
    marker_ = marker;
    redraw();
}

void StatTile::draw() {
    const auto& t = Theme::get();
    fl_color(t.background);
    fl_rectf(x(), y(), w(), h());
    draw::panel(x(), y(), w(), h(), t.surface, t.border);
    int lx = x() + 12;
    if (marker_) {
        fl_color(marker_);
        fl_rounded_rectf(lx, y() + 13, 8, 8, 3);
        lx += 14;
    }
    draw::textIn(label_, lx, y() + 9, x() + w() - 8 - lx, 16, t.textSecondary, t.sizeSmall, FL_ALIGN_LEFT);
    const int size = std::min(t.sizeLarge - 4, h() / 3);
    draw::textIn(value_, x() + 12, y() + 26, w() - 20, size + 8, t.textPrimary, size, FL_ALIGN_LEFT, true);
    if (!note_.empty() && h() >= 70) draw::textIn(note_, x() + 12, y() + 34 + size, w() - 20, 14, t.textMuted, t.sizeSmall - 1, FL_ALIGN_LEFT);
}

// ---- Indicatori -------------------------------------------------------------

int StatusIndicator::drawPill(int px, int py, int ph, const std::string& s, Fl_Color c) {
    const auto& t = Theme::get();
    const int size = t.sizeSmall - 1, w = draw::width(s, size, true) + 26;
    fl_color(fl_color_average(c, t.surface, 0.24f));
    fl_rounded_rectf(px, py, w, ph, ph / 2);
    fl_color(c);
    fl_pie(px + 8, py + ph / 2 - 4, 8, 8, 0, 360);
    draw::textIn(s, px + 20, py, w - 24, ph, t.textPrimary, size, FL_ALIGN_LEFT, true);
    return w;
}

void StatusIndicator::draw() {
    fl_color(Theme::get().surface);
    fl_rectf(x(), y(), w(), h());
    drawPill(x(), y(), h(), std::string(toString(status_)), Theme::get().status(status_));
}

void AlarmIndicator::set(int active, int unack, std::optional<AlarmSeverity> worst) {
    if (active == active_ && unack == unack_ && worst == worst_) return;
    active_ = active;
    unack_ = unack;
    worst_ = worst;
    redraw();
}

int AlarmIndicator::handle(int event) {
    if (!onClick) return Fl_Widget::handle(event);
    if (event == FL_ENTER) { fl_cursor(FL_CURSOR_HAND); return 1; }
    if (event == FL_LEAVE) { fl_cursor(FL_CURSOR_DEFAULT); return 1; }
    if (event == FL_PUSH) return 1;
    if (event == FL_RELEASE && Fl::event_inside(this)) { onClick(); return 1; }
    return Fl_Widget::handle(event);
}

void AlarmIndicator::draw() {
    const auto& t = Theme::get();
    fl_color(t.header);
    fl_rectf(x(), y(), w(), h());
    const Fl_Color c = active_ == 0 ? t.textMuted : worst_ ? t.severity(*worst_) : t.warning;
    drawIcon(Icon::Bell, x() + 10, y() + h() / 2, c);
    const std::string s = active_ == 0 ? "Nessun allarme attivo" : std::to_string(active_) + " attivi, " + std::to_string(unack_) + " da riconoscere";
    draw::textIn(s, x() + 26, y(), w() - 26, h(), active_ ? t.textPrimary : t.textSecondary, t.sizeNormal, FL_ALIGN_LEFT, unack_ > 0);
}

void Label::draw() {
    const auto& t = Theme::get();
    fl_color(background_.value_or(t.surface));
    fl_rectf(x(), y(), w(), h());
    int ly = y();
    for (std::size_t from = 0; from <= text_.size();) {
        const auto to = std::min(text_.find('\n', from), text_.size());
        draw::textIn(text_.substr(from, to - from), x(), ly, w(), 20, strong_ ? t.textPrimary : t.textSecondary, t.sizeNormal, FL_ALIGN_LEFT, strong_);
        ly += 21;
        from = to + 1;
    }
}

// ---- CustomTable ------------------------------------------------------------

CustomTable::CustomTable(std::vector<TableColumn> columns) : Fl_Widget(0, 0, 100, 100), columns_(std::move(columns)) {}

int CustomTable::maxScroll() const { return std::max(0, static_cast<int>(rows_.size()) * kRowHeight - bodyHeight()); }

void CustomTable::setRows(std::vector<TableRow> rows) {
    rows_ = std::move(rows);
    scroll_ = std::clamp(scroll_, 0, maxScroll());
    redraw();
}

void CustomTable::reveal(std::int64_t id) {
    for (int r = 0; r < static_cast<int>(rows_.size()); ++r) {
        if (rows_[static_cast<std::size_t>(r)].id != id) continue;
        scroll_ = std::clamp(scroll_, std::max(0, (r + 1) * kRowHeight - bodyHeight()), r * kRowHeight);
        redraw();
        return;
    }
}

void CustomTable::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    scroll_ = std::clamp(scroll_, 0, maxScroll());
}

std::vector<int> CustomTable::columnEdges() const {
    double total = 0;
    for (const auto& c : columns_) total += c.weight;
    std::vector<int> e{x()};
    double at = 0;
    const int width = w() - (maxScroll() > 0 ? 12 : 0);
    for (const auto& c : columns_) e.push_back(x() + static_cast<int>((at += c.weight) / total * width));
    return e;
}

void CustomTable::draw() {
    const auto& t = Theme::get();
    fl_push_clip(x(), y(), w(), h());
    fl_color(t.surface);
    fl_rectf(x(), y(), w(), h());
    const auto e = columnEdges();
    fl_color(t.surfaceAlt);
    fl_rectf(x(), y(), w(), kHeaderHeight);
    for (std::size_t c = 0; c < columns_.size(); ++c) {
        const bool sorted = static_cast<int>(c) == sortColumn_;
        const std::string label = columns_[c].title + (sorted ? (descending_ ? " ▼" : " ▲") : "");
        draw::textIn(label, e[c] + 8, y(), e[c + 1] - e[c] - 16, kHeaderHeight, sorted ? t.textPrimary : t.textSecondary, t.sizeSmall,
                     columns_[c].right ? FL_ALIGN_RIGHT : FL_ALIGN_LEFT, true);
    }
    const int top = y() + kHeaderHeight;
    fl_push_clip(x(), top, w(), bodyHeight());
    if (rows_.empty()) draw::textIn(empty_, x(), top, w(), std::min(80, bodyHeight()), t.textMuted, t.sizeNormal, FL_ALIGN_CENTER);
    for (int r = scroll_ / kRowHeight; r < static_cast<int>(rows_.size()); ++r) {
        const int ry = top + r * kRowHeight - scroll_;
        if (ry >= y() + h()) break;
        const auto& row = rows_[static_cast<std::size_t>(r)];
        if (row.id && row.id == selected_) { fl_color(fl_color_average(t.accent, t.surface, 0.3f)); fl_rectf(x(), ry, w(), kRowHeight); }
        else if (r == hot_ && onRow) { fl_color(t.surfaceHover); fl_rectf(x(), ry, w(), kRowHeight); }
        fl_color(t.grid);
        fl_line(x(), ry + kRowHeight - 1, x() + w(), ry + kRowHeight - 1);
        for (std::size_t c = 0; c < columns_.size() && c < row.cells.size(); ++c) {
            const auto& cell = row.cells[c];
            const int cx = e[c] + 8, cw = e[c + 1] - e[c] - 16;
            if (cell.pill && !cell.text.empty()) {
                fl_color(cell.color);
                fl_pie(cx, ry + kRowHeight / 2 - 4, 8, 8, 0, 360);
                draw::textIn(cell.text, cx + 14, ry, cw - 14, kRowHeight, t.textPrimary, t.sizeSmall, FL_ALIGN_LEFT);
            } else {
                draw::textIn(cell.text, cx, ry, cw, kRowHeight, cell.color ? cell.color : c == 0 ? t.textPrimary : t.textSecondary, t.sizeSmall,
                             columns_[c].right ? FL_ALIGN_RIGHT : FL_ALIGN_LEFT);
            }
        }
    }
    if (const int m = maxScroll(); m > 0) {
        const int thumb = std::max(24, bodyHeight() * bodyHeight() / (m + bodyHeight()));
        fl_color(t.surfaceAlt);
        fl_rectf(x() + w() - 8, top, 8, bodyHeight());
        fl_color(t.textMuted);
        fl_rounded_rectf(x() + w() - 7, top + (bodyHeight() - thumb) * scroll_ / m, 6, thumb, 3);
    }
    fl_pop_clip();
    fl_pop_clip();
}

int CustomTable::handle(int event) {
    const int top = y() + kHeaderHeight, my = Fl::event_y();
    const auto rowAt = [&] {
        const int r = my < top ? -1 : (my - top + scroll_) / kRowHeight;
        return r < static_cast<int>(rows_.size()) ? r : -1;
    };
    const auto scrollTo = [&](int to) { scroll_ = std::clamp(to, 0, maxScroll()); redraw(); };
    switch (event) {
        case FL_ENTER: return 1;
        case FL_MOVE: if (const int r = rowAt(); r != hot_) { hot_ = r; redraw(); } return 1;
        case FL_LEAVE: hot_ = -1; redraw(); return 1;
        case FL_MOUSEWHEEL:
            if (maxScroll() == 0 || Fl::event_dy() == 0) return 0;
            scrollTo(scroll_ + Fl::event_dy() * kRowHeight);
            return 1;
        case FL_PUSH:
            grab_ = -1;
            if (maxScroll() > 0 && Fl::event_x() > x() + w() - 12 && my >= top) { grab_ = 1; return handle(FL_DRAG); }
            return 1;
        case FL_DRAG:
            if (grab_ >= 0) scrollTo((my - top) * (maxScroll() + bodyHeight()) / std::max(1, bodyHeight()) - bodyHeight() / 2);
            return 1;
        case FL_RELEASE: {
            if (grab_ >= 0) { grab_ = -1; return 1; }
            if (!Fl::event_inside(this)) return 1;
            if (my < top) {
                const auto e = columnEdges();
                for (std::size_t c = 0; c < columns_.size(); ++c)
                    if (Fl::event_x() >= e[c] && Fl::event_x() < e[c + 1] && columns_[c].sortable && onSort) onSort(static_cast<int>(c));
            } else if (const int r = rowAt(); r >= 0 && onRow) {
                onRow(rows_[static_cast<std::size_t>(r)].id);
            }
            return 1;
        }
        default: return Fl_Widget::handle(event);
    }
}

}  // namespace im::ui

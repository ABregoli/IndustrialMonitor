#include "charts/BaseChart.h"

#include <FL/Fl.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstdio>

#include "core/Time.h"

namespace im::charts {

ChartTheme BaseChart::theme_;

BaseChart::BaseChart(int x, int y, int w, int h, std::string title) : Fl_Widget(x, y, w, h), title_(std::move(title)) {}

// ---- Utilita' di disegno ----------------------------------------------------

std::string BaseChart::formatNumber(double v, int decimals) {
    if (std::isnan(v)) return "N/D";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    const auto dot = s.find('.');
    std::size_t end = dot == std::string::npos ? s.size() : dot;
    if (dot != std::string::npos) s[dot] = ',';
    const std::size_t begin = s[0] == '-' ? 1 : 0;
    while (end > begin + 3) { end -= 3; s.insert(end, "."); }
    return s;
}

Color BaseChart::blend(Color a, Color b, double w) { return fl_color_average(a, b, static_cast<float>(w)); }

void BaseChart::text(const std::string& s, int x, int y, Color c, int size, bool bold) const {
    fl_font(bold ? theme_.fontBold : theme_.fontRegular, size ? size : theme_.textSize);
    fl_color(c);
    fl_draw(s.c_str(), static_cast<int>(s.size()), x, y);
}

int BaseChart::textWidth(const std::string& s, int size, bool bold) const {
    fl_font(bold ? theme_.fontBold : theme_.fontRegular, size ? size : theme_.textSize);
    return static_cast<int>(fl_width(s.c_str(), static_cast<int>(s.size())) + 0.999);
}

std::string BaseChart::fit(const std::string& s, int width, int size) const {
    if (textWidth(s, size) <= width) return s;
    std::string t = s;
    while (!t.empty() && textWidth(t + "…", size) > width) {
        while (t.size() > 1 && (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80) t.pop_back();
        t.pop_back();
    }
    return t.empty() ? t : t + "…";
}

int BaseChart::px(double primary) const {
    const Span v = interaction_.view();
    return plot_.x + static_cast<int>(std::lround((primary - v.min) / v.length() * plot_.w));
}

double BaseChart::primaryAt(int mx, int) const {
    const Span v = interaction_.view();
    return v.min + (mx - plot_.x) / static_cast<double>(std::max(1, plot_.w)) * v.length();
}
double BaseChart::secondaryAt(int) const { return 0; }

Rect BaseChart::selectionRect(int x0, int y0, int x1, int y1) const {
    const int l = std::clamp(std::min(x0, x1), plot_.x, plot_.x + plot_.w), r = std::clamp(std::max(x0, x1), plot_.x, plot_.x + plot_.w);
    if (drag_ == Drag::Interval || !supportsSecondaryZoom()) return {l, plot_.y, r - l, plot_.h};
    const int t = std::clamp(std::min(y0, y1), plot_.y, plot_.y + plot_.h), b = std::clamp(std::max(y0, y1), plot_.y, plot_.y + plot_.h);
    return {l, t, r - l, b - t};
}

void BaseChart::drawTimeAxis(Span view) const {
    using namespace timeutil;
    const TimeMs from = static_cast<TimeMs>(view.min), to = static_cast<TimeMs>(view.max);
    const int maxTicks = std::max(2, plot_.w / 90);
    TimeMs step = 0;
    for (TimeMs s : {kSecond, 5 * kSecond, 10 * kSecond, 30 * kSecond, kMinute, 2 * kMinute, 5 * kMinute, 10 * kMinute, 15 * kMinute, 30 * kMinute, kHour, 2 * kHour,
                     3 * kHour, 6 * kHour, 12 * kHour, kDay, 2 * kDay, 5 * kDay, 7 * kDay, 14 * kDay, 30 * kDay, 90 * kDay, 365 * kDay}) {
        step = s;
        if ((to - from) / s <= maxTicks) break;
    }
    const char* fmt = step >= kDay ? "%d/%m" : (to - from > kDay ? "%d/%m %H:%M" : (step < kMinute ? "%H:%M:%S" : "%H:%M"));
    const TimeMs offset = utcOffset(from);
    for (TimeMs t = ((from + offset) / step + 1) * step - offset; t <= to; t += step) {
        const int x = px(static_cast<double>(t));
        fl_color(theme_.grid);
        fl_line_style(FL_SOLID, 1);
        fl_line(x, plot_.y, x, plot_.y + plot_.h);
        const std::string label = format(t, fmt);
        const int w = textWidth(label);
        if (x - w / 2 >= plot_.x - 30 && x + w / 2 <= this->x() + this->w() - 4) text(label, x - w / 2, plot_.y + plot_.h + theme_.textSize + 5, theme_.textSecondary);
    }
}

// ---- Barra strumenti --------------------------------------------------------

void BaseChart::layoutTools() {
    tools_.clear();
    sortHint_ = sortHint();
    std::vector<std::pair<Tool, const char*>> wanted;
    if (supportsSort()) wanted.push_back({Tool::Sort, sortHint_.c_str()});
    if (supportsZoom()) {
        wanted.push_back({Tool::Pan, "Trascina per scorrere (rotella: zoom)"});
        wanted.push_back({Tool::Zoom, "Trascina per ingrandire un'area (anche con Maiusc)"});
        if (onIntervalSelected) wanted.push_back({Tool::Interval, "Trascina per filtrare tutti i grafici su un intervallo (anche con Ctrl)"});
        wanted.push_back({Tool::Reset, "Ripristina zoom (doppio clic)"});
    }
    if (onExport) {
        wanted.push_back({Tool::Png, "Esporta immagine PNG"});
        wanted.push_back({Tool::Csv, "Esporta dati CSV"});
    }
    const int size = 24;
    int right = x() + w() - 2;
    for (auto it = wanted.rbegin(); it != wanted.rend(); ++it) {
        right -= size;
        tools_.insert(tools_.begin(), {it->first, {right, y(), size, size}, it->second});
    }
}

void BaseChart::drawTools() const {
    for (std::size_t i = 0; i < tools_.size(); ++i) {
        const auto& [tool, r, hint] = tools_[i];
        const bool on = (tool == Tool::Pan && dragMode_ == DragMode::Pan) || (tool == Tool::Zoom && dragMode_ == DragMode::ZoomRect) ||
                        (tool == Tool::Interval && dragMode_ == DragMode::SelectInterval);
        if (on || static_cast<int>(i) == hotTool_) {
            fl_color(on ? theme_.selection : blend(theme_.selection, theme_.surface, 0.6));
            fl_rounded_rectf(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 4);
        }
        const bool disabled = tool == Tool::Reset && !interaction_.zoomed();
        fl_color(disabled ? theme_.textMuted : on ? theme_.text : theme_.textSecondary);
        fl_line_style(FL_SOLID | FL_CAP_ROUND | FL_JOIN_ROUND, 1);
        const int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
        switch (tool) {
            case Tool::Pan:
                fl_line(cx - 6, cy, cx + 6, cy);
                fl_line(cx, cy - 6, cx, cy + 6);
                for (int s : {-1, 1}) {
                    fl_line(cx + s * 6, cy, cx + s * 4, cy - 2); fl_line(cx + s * 6, cy, cx + s * 4, cy + 2);
                    fl_line(cx, cy + s * 6, cx - 2, cy + s * 4); fl_line(cx, cy + s * 6, cx + 2, cy + s * 4);
                }
                break;
            case Tool::Zoom:
                fl_arc(cx - 6, cy - 6, 9, 9, 0, 360);
                fl_line(cx + 2, cy + 2, cx + 6, cy + 6);
                fl_line(cx - 4, cy - 2, cx, cy - 2);
                fl_line(cx - 2, cy - 4, cx - 2, cy);
                break;
            case Tool::Interval:
                fl_line(cx - 6, cy - 5, cx - 6, cy + 5);
                fl_line(cx + 6, cy - 5, cx + 6, cy + 5);
                fl_line(cx - 4, cy, cx + 4, cy);
                fl_line(cx - 4, cy, cx - 2, cy - 2); fl_line(cx - 4, cy, cx - 2, cy + 2);
                fl_line(cx + 4, cy, cx + 2, cy - 2); fl_line(cx + 4, cy, cx + 2, cy + 2);
                break;
            case Tool::Sort:
                fl_line(cx - 6, cy - 4, cx + 6, cy - 4);
                fl_line(cx - 6, cy, cx + 2, cy);
                fl_line(cx - 6, cy + 4, cx - 2, cy + 4);
                break;
            case Tool::Reset:
                fl_arc(cx - 5, cy - 5, 11, 11, 60, 360);
                fl_line(cx + 3, cy - 6, cx + 3, cy - 2);
                fl_line(cx + 3, cy - 2, cx + 6, cy - 3);
                break;
            case Tool::Png:
                fl_rect(cx - 6, cy - 5, 13, 11);
                fl_line(cx - 5, cy + 3, cx - 2, cy); fl_line(cx - 2, cy, cx, cy + 2); fl_line(cx, cy + 2, cx + 3, cy - 1); fl_line(cx + 3, cy - 1, cx + 5, cy + 2);
                break;
            case Tool::Csv:
                fl_rect(cx - 6, cy - 5, 13, 11);
                fl_line(cx - 6, cy - 1, cx + 6, cy - 1); fl_line(cx - 6, cy + 2, cx + 6, cy + 2); fl_line(cx - 2, cy - 5, cx - 2, cy + 5);
                break;
        }
    }
    fl_line_style(0);
}

int BaseChart::drawLegend(int top) {
    legend_.clear();
    if (!hasLegend()) return top;
    int lx = x();
    const int lineH = theme_.textSize + 8;
    int ly = top;
    for (std::size_t i = 0; i < model_.series().size(); ++i) {
        const auto& s = model_.series()[i];
        const int w = textWidth(s.name) + 32;
        if (lx + w > x() + this->w() && lx > x()) { lx = x(); ly += lineH; }
        const Color c = s.visible ? s.color : theme_.textMuted;
        fl_color(c);
        if (s.style == SeriesStyle::Dashed) {
            fl_line_style(FL_DASH, 2); fl_line(lx, ly + lineH / 2, lx + 14, ly + lineH / 2); fl_line_style(0);
        } else if (s.visible) {
            fl_rounded_rectf(lx + 2, ly + lineH / 2 - 5, 10, 10, 2);
        } else {
            fl_rect(lx + 2, ly + lineH / 2 - 5, 10, 10);
        }
        text(s.name, lx + 18, ly + lineH / 2 + theme_.textSize / 2 - 2, s.visible ? theme_.textSecondary : theme_.textMuted);
        if (!s.visible) fl_line(lx + 18, ly + lineH / 2, lx + w - 14, ly + lineH / 2);
        legend_.push_back({i, {lx, ly, w - 6, lineH}});
        lx += w;
    }
    return ly + lineH + 4;
}

// ---- Disegno ----------------------------------------------------------------

void BaseChart::draw() {
    fl_push_clip(x(), y(), w(), h());
    fl_color(theme_.surface);
    fl_rectf(x(), y(), w(), h());
    layoutTools();
    const int right = tools_.empty() ? x() + w() : tools_.front().rect.x - 8;
    text(fit(title_, std::max(40, right - x()), theme_.titleSize), x(), y() + theme_.titleSize + 3, theme_.text, theme_.titleSize, true);
    int top = y() + 28;
    if (!subtitle_.empty()) {
        text(fit(subtitle_, w()), x(), top + theme_.textSize - 2, theme_.textMuted);
        top += theme_.textSize + 8;
    }
    if (empty()) {
        plot_ = {};
        legend_.clear();
        text(emptyText_, x() + (w() - textWidth(emptyText_)) / 2, y() + h() / 2, theme_.textMuted);
    } else {
        top = drawLegend(top);
        layoutPlot({x(), top, w(), y() + h() - top});
        if (plot_.w > 20 && plot_.h > 20) {
            if (dragMoved_ && (drag_ == Drag::Rect || drag_ == Drag::Interval)) {
                const Rect s = selectionRect(dragX_, dragY_, mouseX_, mouseY_);
                fl_color(blend(theme_.accent, theme_.surface, 0.22));
                fl_rectf(s.x, s.y, s.w, s.h);
            }
            drawPlot();
            if (dragMoved_ && (drag_ == Drag::Rect || drag_ == Drag::Interval)) {
                const Rect s = selectionRect(dragX_, dragY_, mouseX_, mouseY_);
                fl_color(theme_.accent);
                fl_rect(s.x, s.y, std::max(1, s.w), std::max(1, s.h));
            }
        }
    }
    drawTools();
    if (tooltip_ && drag_ == Drag::None) drawTooltip(*tooltip_);
    fl_pop_clip();
}

void BaseChart::drawTooltip(const Tooltip& t) const {
    const int line = theme_.textSize + 7, pad = 9;
    int labels = 0, values = 0;
    for (const auto& r : t.rows) {
        labels = std::max(labels, textWidth(r.label) + (r.color ? 16 : 0));
        values = std::max(values, textWidth(r.value, 0, true));
    }
    const int bw = std::max(textWidth(t.header, 0, true), labels + 18 + values) + 2 * pad;
    const int bh = 2 * pad - 4 + line * (static_cast<int>(t.rows.size()) + (t.header.empty() ? 0 : 1));
    int bx = mouseX_ + 16, by = mouseY_ + 14;
    if (bx + bw > x() + w()) bx = mouseX_ - bw - 12;
    if (by + bh > y() + h()) by = mouseY_ - bh - 10;
    bx = std::clamp(bx, x(), std::max(x(), x() + w() - bw));
    by = std::clamp(by, y(), std::max(y(), y() + h() - bh));
    fl_color(theme_.tooltip);
    fl_rounded_rectf(bx, by, bw, bh, 5);
    fl_color(theme_.textMuted);
    fl_rounded_rect(bx, by, bw, bh, 5);
    int ty = by + pad + theme_.textSize - 3;
    if (!t.header.empty()) { text(t.header, bx + pad, ty, theme_.text, 0, true); ty += line; }
    for (const auto& r : t.rows) {
        int lx = bx + pad;
        if (r.color) { fl_color(r.color); fl_rounded_rectf(lx, ty - 9, 9, 9, 2); lx += 16; }
        text(r.label, lx, ty, theme_.textSecondary);
        text(r.value, bx + bw - pad - textWidth(r.value, 0, true), ty, theme_.text, 0, true);
        ty += line;
    }
}

// ---- Eventi -----------------------------------------------------------------

void BaseChart::resetZoom() {
    interaction_.reset();
    redraw();
}

void BaseChart::activate(Tool t) {
    switch (t) {
        case Tool::Pan: dragMode_ = DragMode::Pan; break;
        case Tool::Zoom: dragMode_ = DragMode::ZoomRect; break;
        case Tool::Interval: dragMode_ = DragMode::SelectInterval; break;
        case Tool::Sort: cycleSort(); break;
        case Tool::Reset: interaction_.reset(); break;
        case Tool::Png: if (onExport) onExport(*this, ExportKind::Png); break;
        case Tool::Csv: if (onExport) onExport(*this, ExportKind::Csv); break;
    }
    redraw();
}

int BaseChart::beginDrag() {
    const int mx = Fl::event_x(), my = Fl::event_y();
    for (const auto& t : tools_) if (t.rect.contains(mx, my)) { activate(t.tool); return 1; }
    for (const auto& l : legend_) if (l.rect.contains(mx, my)) { model_.toggle(l.index); redraw(); return 1; }
    if (!plot_.contains(mx, my)) return 1;
    if (Fl::event_clicks() && supportsZoom()) { Fl::event_clicks(0); resetZoom(); return 1; }
    dragX_ = mouseX_ = mx;
    dragY_ = mouseY_ = my;
    dragMoved_ = false;
    dragView_ = interaction_.view();
    drag_ = Drag::Pan;
    if (supportsZoom()) {
        if (onIntervalSelected && (dragMode_ == DragMode::SelectInterval || Fl::event_ctrl())) drag_ = Drag::Interval;
        else if (dragMode_ == DragMode::ZoomRect || Fl::event_shift() || Fl::event_button() == FL_RIGHT_MOUSE) drag_ = Drag::Rect;
    }
    return 1;
}

int BaseChart::endDrag() {
    const Drag kind = drag_;
    const bool moved = dragMoved_;
    if (kind == Drag::None) return 1;
    if (moved && (kind == Drag::Rect || kind == Drag::Interval)) {
        const Rect s = selectionRect(dragX_, dragY_, mouseX_, mouseY_);
        const bool wide = s.w >= 4 && s.h >= 4;
        Span p{primaryAt(s.x, s.y), primaryAt(s.x + s.w, s.y + s.h)};
        if (p.max < p.min) std::swap(p.min, p.max);
        const Span b = interaction_.bounds();
        p.min = std::max(p.min, b.min);
        p.max = std::min(p.max, b.max);
        if (wide && kind == Drag::Rect) {
            std::optional<Span> sec;
            if (supportsSecondaryZoom()) sec = Span{secondaryAt(s.y + s.h), secondaryAt(s.y)};
            interaction_.zoomTo(p, sec);
        } else if (wide && onIntervalSelected) {
            drag_ = Drag::None;
            dragMoved_ = false;
            interaction_.reset();
            redraw();
            onIntervalSelected(p.min, p.max);
            return 1;
        }
    }
    drag_ = Drag::None;
    dragMoved_ = false;
    redraw();
    if (!moved) click(Fl::event_x(), Fl::event_y());
    return 1;
}

int BaseChart::handle(int event) {
    const int mx = Fl::event_x(), my = Fl::event_y();
    switch (event) {
        case FL_ENTER: return 1;
        case FL_MOVE: {
            mouseX_ = mx;
            mouseY_ = my;
            int hot = -1;
            for (std::size_t i = 0; i < tools_.size(); ++i) if (tools_[i].rect.contains(mx, my)) hot = static_cast<int>(i);
            if (hot != hotTool_) {
                hotTool_ = hot;
                if (hot >= 0) {
                    const auto& t = tools_[static_cast<std::size_t>(hot)];
                    Fl_Tooltip::enter_area(this, t.rect.x, t.rect.y, t.rect.w, t.rect.h, t.hint);
                } else {
                    Fl_Tooltip::enter_area(this, x(), y(), w(), h(), nullptr);
                }
                redraw();
            }
            const bool inside = plot_.contains(mx, my);
            const bool had = tooltip_.has_value();
            tooltip_ = inside ? hover(mx, my) : std::nullopt;
            if (!inside) clearHover();
            if (tooltip_ || had) redraw();
            if (onHoverPrimary) onHoverPrimary(*this, inside ? std::optional(primaryAt(mx, my)) : std::nullopt);
            return 1;
        }
        case FL_LEAVE:
            hotTool_ = -1;
            tooltip_.reset();
            clearHover();
            if (onHoverPrimary) onHoverPrimary(*this, std::nullopt);
            redraw();
            return 1;
        case FL_PUSH: return beginDrag();
        case FL_DRAG:
            if (drag_ == Drag::None) return 1;
            mouseX_ = mx;
            mouseY_ = my;
            if (std::abs(mx - dragX_) + std::abs(my - dragY_) > 3) dragMoved_ = true;
            if (dragMoved_ && drag_ == Drag::Pan && supportsZoom()) {
                // Lo spostamento si misura rispetto alla vista iniziale, senza accumulare errori.
                const Span now = interaction_.view();
                const double perPixel = dragView_.length() / now.length();
                const double delta = (primaryAt(dragX_, dragY_) - primaryAt(mx, my)) * perPixel;
                interaction_.panFrom(dragView_, delta);
            }
            redraw();
            return 1;
        case FL_RELEASE: return endDrag();
        case FL_MOUSEWHEEL:
            if (!supportsZoom() || !plot_.contains(mx, my) || Fl::event_dy() == 0) return 0;  // lascia scorrere la pagina
            // Alla vista completa la rotella verso il basso scorre la pagina.
            if (Fl::event_dy() > 0 && !interaction_.zoomed()) return 0;
            interaction_.zoomAt(primaryAt(mx, my), Fl::event_dy() > 0 ? 1.25 : 0.8);
            tooltip_ = hover(mx, my);
            redraw();
            return 1;
        default: return Fl_Widget::handle(event);
    }
}

}  // namespace im::charts

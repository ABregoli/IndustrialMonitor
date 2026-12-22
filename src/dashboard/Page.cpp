#include "dashboard/Page.h"

#include <algorithm>

namespace im::dashboard {

Page::Page(UiContext& ctx) : Fl_Scroll(0, 0, 100, 100), ctx_(ctx) {
    const auto& t = ui::Theme::get();
    type(Fl_Scroll::VERTICAL);
    box(FL_FLAT_BOX);
    color(t.background);
    scrollbar.color(t.background);
    scrollbar.selection_color(t.surfaceHover);
    scrollbar.slider(FL_FLAT_BOX);
    scrollbar.linesize(40);
    resizable(nullptr);
    end();
    hide();
}

void Page::resize(int X, int Y, int W, int H) {
    Fl_Widget::resize(X, Y, W, H);
    relayout();
}

void Page::relayout() {
    const int gap = ui::Theme::gap, width = w() - Fl::scrollbar_size() - 2 * gap;
    if (width < 50) return;
    // Il contenuto parte esattamente da y(): Fl_Scroll ricava la posizione dal bordo dei figli.
    int offset = std::max(0, yposition());
    stretch_ = 1;
    stretchable_ = 0;
    int used = layoutContent(x() + gap, y() - offset, width, h() - gap) - (y() - offset);
    if (used < h() && stretchable_ > 0) {
        stretch_ = std::min(2.0, 1.0 + static_cast<double>(h() - used) / stretchable_);
        used = layoutContent(x() + gap, y() - offset, width, h() - gap) - (y() - offset);
    }
    if (const int maximum = std::max(0, used - h()); offset > maximum) {
        scroll_to(0, 0);
        offset = maximum;
        layoutContent(x() + gap, y(), width, h() - gap);
        scroll_to(0, offset);
    }
    init_sizes();
    redraw();
}

int Page::row(int x, int y, int w, int h, const std::vector<std::pair<Fl_Widget*, double>>& items) {
    if (h >= kStretchRow) {
        stretchable_ += h;
        h = static_cast<int>(h * stretch_);
    }
    double total = 0;
    for (const auto& [o, weight] : items) total += weight;
    const int usable = w - ui::Theme::gap * (static_cast<int>(items.size()) - 1);
    double at = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int left = static_cast<int>(at / total * usable), right = static_cast<int>((at + items[i].second) / total * usable);
        items[i].first->resize(x + left + static_cast<int>(i) * ui::Theme::gap, y, right - left, h);
        at += items[i].second;
    }
    return y + h + ui::Theme::gap;
}

int Page::grid(int x, int y, int w, int itemH, int minItemW, const std::vector<Fl_Widget*>& items) {
    if (items.empty()) return y;
    const int gap = ui::Theme::gap, n = static_cast<int>(items.size());
    int columns = std::clamp((w + gap) / (minItemW + gap), 1, n);
    // Preferisce righe piene: 10 schede in 5+5 anziche' 6+4.
    const int rows = (n + columns - 1) / columns;
    columns = (n + rows - 1) / rows;
    for (int i = 0; i < n; ++i) {
        const int c = i % columns, r = i / columns;
        const int left = (w + gap) * c / columns, right = (w + gap) * (c + 1) / columns - gap;
        items[static_cast<std::size_t>(i)]->resize(x + left, y + r * (itemH + gap), right - left, itemH);
    }
    return y + rows * (itemH + gap);
}

}  // namespace im::dashboard

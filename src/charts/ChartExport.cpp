#include "charts/ChartExport.h"

#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/Fl_RGB_Image.H>

#include <memory>
#include <stdexcept>

namespace im::charts::chart_export {

void widgetPng(Fl_Widget& widget, const std::string& path) {
    std::unique_ptr<Fl_RGB_Image> image;
    {
        // high_res: usa la densita' dello schermo, cosi' su un 4K l'immagine non perde dettaglio.
        Fl_Image_Surface surface(widget.w(), widget.h(), 1);
        Fl_Surface_Device::push_current(&surface);
        auto* window = widget.as_window();
        if (window && !window->shown()) {
            // Una finestra non mappata non accetta il ridisegno completo: si disegnano i figli uno a uno.
            fl_color(window->color());
            fl_rectf(0, 0, window->w(), window->h());
            for (int i = 0; i < window->children(); ++i) surface.draw(window->child(i), window->child(i)->x(), window->child(i)->y());
        } else {
            surface.draw(&widget, 0, 0);
        }
        image.reset(surface.image());
        Fl_Surface_Device::pop_current();
    }
    if (!image || fl_write_png(path.c_str(), image.get()) != 0) throw std::runtime_error("Impossibile scrivere il file " + path);
}

void png(BaseChart& chart, const std::string& path) { widgetPng(chart, path); }

void csv(const BaseChart& chart, const CsvOptions& options, const std::string& path) {
    CsvWriter w(options);
    chart.writeCsv(w);
    w.save(path);
}

}  // namespace im::charts::chart_export

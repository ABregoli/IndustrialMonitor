#pragma once
#include <string>
#include <vector>

namespace im {

struct PdfColor { double r = 0, g = 0, b = 0; };

// Generatore PDF essenziale (testo Helvetica, linee, rettangoli) senza
// dipendenze. Coordinate in punti, origine in alto a sinistra.
class PdfWriter {
public:
    static constexpr double kA4Width = 595.28, kA4Height = 841.89;

    explicit PdfWriter(bool landscape = false);
    double width() const { return width_; }
    double height() const { return height_; }

    void newPage();
    int pageCount() const { return static_cast<int>(pages_.size()); }
    void selectPage(int index) { current_ = index; }

    void text(double x, double y, const std::string& utf8, double size, bool bold = false, PdfColor color = {});
    void textRight(double right, double y, const std::string& utf8, double size, bool bold = false, PdfColor color = {});
    void line(double x1, double y1, double x2, double y2, double width = 0.5, PdfColor color = {});
    void fillRect(double x, double y, double w, double h, PdfColor color);

    static double textWidth(const std::string& utf8, double size, bool bold = false);
    // Accorcia il testo con "..." perche' stia in maxWidth.
    static std::string fit(const std::string& utf8, double maxWidth, double size, bool bold = false);

    std::string build(const std::string& title) const;
    void save(const std::string& utf8Path, const std::string& title) const;

private:
    double width_, height_;
    std::vector<std::string> pages_;
    int current_ = -1;
};

}  // namespace im

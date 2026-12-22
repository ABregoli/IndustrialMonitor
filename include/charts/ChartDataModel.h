#pragma once
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace im::charts {

using Color = unsigned int;  // Fl_Color
inline constexpr double kNoValue = std::numeric_limits<double>::quiet_NaN();

struct Point { double x = 0; double y = kNoValue; };  // y = kNoValue: interruzione della linea

enum class SeriesStyle { Line, Area, Dashed };

struct Series {
    std::string id;    // identita' stabile fra un aggiornamento e l'altro
    std::string name;
    Color color = 0;
    SeriesStyle style = SeriesStyle::Line;
    std::vector<Point> points;   // grafici XY, ordinati per x
    std::vector<double> values;  // grafici a categorie: un valore per categoria
    bool visible = true;
};

struct Category {
    int id = 0;
    std::string label;
    double target = kNoValue;  // riferito alla prima serie
    Color color = 0;           // 0 = colore della serie
};

struct Span { double min = 0, max = 1; double length() const { return max - min; } };

// Dati di un grafico, indipendenti dal dominio applicativo e dal disegno.
class DataModel {
public:
    // Sostituisce i dati conservando le serie nascoste dall'utente.
    void setSeries(std::vector<Series> series);
    void setCategories(std::vector<Category> categories) { categories_ = std::move(categories); }

    const std::vector<Series>& series() const { return series_; }
    const std::vector<Category>& categories() const { return categories_; }
    void toggle(std::size_t index);
    int visibleCount() const;

    Span xSpan() const;
    // Estremi di y delle serie visibili in [x.min, x.max].
    Span ySpan(Span x) const;
    // Ordine di visualizzazione delle categorie per valore di una serie.
    std::vector<int> order(int series, bool descending) const;

    // Riduce i punti a minimo e massimo per colonna di pixel: i picchi restano visibili.
    static std::vector<Point> decimate(const std::vector<Point>& points, Span x, int columns);

private:
    std::vector<Series> series_;
    std::vector<Category> categories_;
};

// Passo "tondo" (1, 2, 5 x 10^n) per circa `ticks` divisioni.
double niceStep(double range, int ticks);

}  // namespace im::charts

#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace im::dashboard {

// Un riquadro che si puo' mettere nella Dashboard. `id` finisce nel database: non va cambiato.
struct WidgetInfo {
    std::string_view id;
    const char* title;
    int units;   // larghezza iniziale in sesti della pagina
    bool fixed;  // occupa sempre tutta la larghezza
};
const std::vector<WidgetInfo>& widgetCatalog();
const WidgetInfo* findWidget(std::string_view id);

// Riquadri scelti da un utente, in ordine di lettura.
class DashboardLayout {
public:
    static constexpr int kFull = 6;
    static constexpr int kUnits[] = {2, 3, 4, 6};  // un terzo, meta', due terzi, intera
    struct Item {
        const WidgetInfo* widget;
        int units;
        bool operator==(const Item&) const = default;
    };

    static DashboardLayout standard();
    // Testo vuoto = disposizione iniziale. Riquadri sconosciuti (versioni diverse), ripetuti
    // o con larghezze non valide non impediscono di leggere il resto.
    static DashboardLayout parse(std::string_view text);
    std::string text() const;

    const std::vector<Item>& items() const { return items_; }
    bool contains(std::string_view id) const;
    void addFirst(std::string_view id);
    void remove(std::string_view id);
    void setUnits(std::string_view id, int units);
    void move(std::string_view id, int position);  // posizione finale, limitata agli estremi
    int position(std::string_view id) const;       // -1 = assente

    // Riquadri affiancati finche' entrano nella pagina. Con `narrow` un terzo diventa meta'.
    std::vector<std::vector<Item>> rows(bool narrow) const;

    bool operator==(const DashboardLayout&) const = default;

private:
    std::vector<Item> items_;
};

}  // namespace im::dashboard

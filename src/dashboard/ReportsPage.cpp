#include <FL/filename.H>

#include "core/Path.h"
#include "core/Time.h"
#include "dashboard/Pages.h"

namespace im::dashboard {

ReportsPage::ReportsPage(UiContext& ctx) : Page(ctx) {
    static constexpr std::array<const char*, kReportTypeCount> descriptions{
        "OEE, Availability, Performance, Quality e pezzi\nper ogni turno del periodo.",
        "Gli stessi indicatori aggregati per giornata\nproduttiva, con confronto rispetto al target.",
        "Allarmi più frequenti, durate, MTTR, MTBF\ne registro completo degli eventi.",
        "Tempo perso per causa ed elenco cronologico\ndei fermi macchina.",
        "Confronto fra macchine, linee e turni,\ncon l'affidabilità di ogni macchina."};
    for (int i = 0; i < kReportTypeCount; ++i) {
        const auto type = static_cast<ReportType>(i);
        Entry e;
        add(e.card = new ui::CustomCard(0, 0, 100, 100, report::title(type)));
        e.card->add(e.text = new ui::Label(descriptions[static_cast<std::size_t>(i)]));
        e.card->add(e.pdf = new ui::CustomButton(0, 0, 10, 30, "Crea PDF", [this, type] { create(type, true); }, ui::CustomButton::Kind::Primary));
        e.card->add(e.csv = new ui::CustomButton(0, 0, 10, 30, "Crea CSV", [this, type] { create(type, false); }));
        entries_.push_back(e);
    }
    add(folderCard_ = new ui::CustomCard(0, 0, 100, 100, "Destinazione"));
    folderCard_->add(folder_ = new ui::Label("I report usano i filtri attivi nella barra in alto: linea, macchina, turno e periodo.\n" + ctx.app.exportDirectory()));
    folderCard_->add(open_ = new ui::CustomButton(0, 0, 10, 30, "Apri cartella", [this] {
        fl_open_uri(("file:///" + pathToUtf8(pathFromUtf8(ctx_.app.exportDirectory()).generic_string<char8_t>())).c_str());
    }));
}

void ReportsPage::create(ReportType type, bool pdf) {
    const std::string name = report::fileStem(type) + "_" + timeutil::format(timeutil::now(), "%Y%m%d_%H%M%S") + (pdf ? ".pdf" : ".csv");
    const std::string path = pathToUtf8(pathFromUtf8(ctx_.app.exportDirectory()) / pathFromUtf8(name));
    ctx_.notify("Creazione di " + name + "...", false);
    ctx_.app.requestReport(type, ctx_.filters.state(), pdf, path, [this](const std::string& file, const std::string& error) {
        ctx_.notify(error.empty() ? "Report salvato in " + file : "Report non creato: " + error, !error.empty());
    });
}

int ReportsPage::layoutContent(int x, int y, int w, int) {
    std::vector<Fl_Widget*> cards;
    for (auto& e : entries_) cards.push_back(e.card);
    y = grid(x, y, w, 150, 330, cards);
    for (auto& e : entries_) {
        const int left = e.card->contentX(), top = e.card->contentY();
        e.text->resize(left, top, e.card->contentW(), 44);
        e.pdf->resize(left, top + 56, 110, 30);
        e.csv->resize(left + 118, top + 56, 110, 30);
    }
    y = row(x, y, w, 140, {{folderCard_, 1}});
    folder_->resize(folderCard_->contentX(), folderCard_->contentY(), folderCard_->contentW(), 44);
    open_->resize(folderCard_->contentX(), folderCard_->contentY() + 52, 130, 30);
    return y;
}

}  // namespace im::dashboard

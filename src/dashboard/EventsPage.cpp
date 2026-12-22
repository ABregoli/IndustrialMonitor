#include <algorithm>
#include <array>

#include "core/Time.h"
#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;

namespace {
// Ordinamento di ogni colonna; quella dell'ordine nella catena non e' ordinabile.
constexpr std::array<AlarmSort, 10> kSorts{AlarmSort::Start, AlarmSort::Machine, AlarmSort::Start, AlarmSort::Code, AlarmSort::Description,
                                           AlarmSort::Severity, AlarmSort::State, AlarmSort::End, AlarmSort::Duration, AlarmSort::Operator};
}  // namespace

EventsPage::EventsPage(UiContext& ctx) : Page(ctx) {
    add(card_ = new ui::CustomCard(0, 0, 100, 100, "Registro eventi di allarme"));
    card_->add(search_ = new ui::CustomInput(0, 0, 10, 30, "Cerca per codice, descrizione, macchina, operatore", [this] { restart(); }, true));
    card_->add(severity_ = new ui::CustomChoice(0, 0, 10, 30, [this](int) { restart(); }));
    severity_->setItems({{0, "Tutte le gravità"}, {1, "Critical"}, {2, "High"}, {3, "Medium"}, {4, "Low"}, {5, "Information"}});
    card_->add(state_ = new ui::CustomChoice(0, 0, 10, 30, [this](int) { restart(); }));
    state_->setItems({{0, "Tutti gli stati"}, {1, "Attivi"}, {2, "Riconosciuti"}, {3, "Risolti"}});
    card_->add(role_ = new ui::CustomChoice(0, 0, 10, 30, [this](int) { restart(); }));
    role_->setItems({{0, "Cause e conseguenze"}, {1, "Solo cause"}});
    card_->add(acknowledge_ = new ui::CustomButton(0, 0, 10, 30, "Riconosci", [this] {
        ctx_.app.acknowledgeAlarm(table_->selected(), operatorIdOf(ctx_.user));
        ctx_.notify("Riconoscimento inviato", false);
        acknowledge_->deactivate();
    }, ui::CustomButton::Kind::Primary));
    acknowledge_->tooltip("Riconosce l'allarme selezionato a nome dell'utente collegato");
    acknowledge_->deactivate();
    card_->add(previous_ = new ui::CustomButton(0, 0, 10, 28, "‹  Precedente", [this] { offset_ = std::max(0, offset_ - kPageSize); refresh(); }));
    card_->add(next_ = new ui::CustomButton(0, 0, 10, 28, "Successiva  ›", [this] { offset_ += kPageSize; refresh(); }));
    card_->add(counter_ = new ui::Label);
    table_ = new ui::CustomTable({{"Attivazione", 1.5, false, true}, {"Macchina", 1.7, false, true}, {"Ordine", .9}, {"Codice", .7, false, true}, {"Descrizione", 2.8, false, true}, {"Gravità", 1, false, true},
                                  {"Stato", 1.1, false, true}, {"Risoluzione", 1.5, false, true}, {"Durata", .9, true, true}, {"Operatore", 1.2, false, true}, {"Riconosciuto", 1.5}});
    table_->setSort(0, true);
    table_->setEmptyText("Nessun evento corrisponde ai filtri");
    table_->onSort = [this](int column) {
        const auto sort = kSorts[static_cast<std::size_t>(column)];
        query_.descending = query_.sort == sort ? !query_.descending : true;
        query_.sort = sort;
        table_->setSort(column, query_.descending);
        restart();
    };
    table_->onRow = [this](std::int64_t id) {
        table_->setSelected(id);
        const auto it = std::find_if(events_.begin(), events_.end(), [id](const auto& e) { return e.id == id; });
        it != events_.end() && it->state() == AlarmState::Unacknowledged ? acknowledge_->activate() : acknowledge_->deactivate();
        acknowledge_->redraw();
    };
    card_->add(table_);
}

void EventsPage::onAnalytics(const AnalyticsResult& r) {
    // Un nuovo filtro riparte dalla prima pagina; l'aggiornamento periodico no.
    if (query_.from == 0 || r.filter != ctx_.filters.state()) offset_ = 0;
    refresh();
}

void EventsPage::refresh() {
    const auto& f = ctx_.filters.state();
    const auto c = ctx_.app.config();
    const auto interval = f.resolve(timeutil::now());
    query_.from = interval.from;
    query_.to = interval.to + 1;
    query_.shiftId = f.shiftId;
    query_.machineIds.clear();
    if (f.machineId) query_.machineIds = {f.machineId};
    else for (const auto& m : c->machines) if (!f.lineId || m.lineId == f.lineId) query_.machineIds.push_back(m.id);
    query_.severity = severity_->selected() - 1;
    query_.state = state_->selected() - 1;
    query_.causesOnly = role_->selected() == 1;
    query_.text = search_->value();
    query_.limit = kPageSize;
    query_.offset = offset_;
    ctx_.app.requestAlarmPage(query_, [this](AlarmPage p) { show(p); });
}

void EventsPage::show(const AlarmPage& page) {
    total_ = page.totalCount;
    if (offset_ > 0 && offset_ >= total_) { restart(); return; }
    events_ = page.events;
    const auto c = ctx_.app.config();
    const auto& t = Theme::get();
    const TimeMs now = timeutil::now();
    std::vector<ui::TableRow> rows;
    for (const auto& e : events_) {
        const auto* op = c->operatorById(e.operatorId);
        const Fl_Color stateColor = e.state() == AlarmState::Unacknowledged ? t.critical : e.state() == AlarmState::Acknowledged ? t.warning : t.good;
        rows.push_back({e.id, {{timeutil::format(e.start)}, {c->machineLabel(e.machineId)}, {e.isCause() ? "Causa" : std::to_string(e.sequence) + "°", e.isCause() ? t.textPrimary : t.textSecondary}, {std::to_string(e.code)},
                               {e.description, e.isCause() ? t.textPrimary : t.textSecondary}, {std::string(toString(e.severity)), t.severity(e.severity), true},
                               {std::string(toString(e.state())), stateColor, true}, {e.end ? timeutil::format(*e.end) : "-"},
                               {timeutil::formatDuration(static_cast<double>(e.end.value_or(now) - e.start) / 1000.0)}, {op ? op->name : "-"}, {e.ack ? timeutil::format(*e.ack) : "-"}}});
    }
    table_->setRows(std::move(rows));
    const int first = total_ ? offset_ + 1 : 0, last = std::min(offset_ + kPageSize, total_);
    counter_->set(std::to_string(first) + "-" + std::to_string(last) + " di " + ui::number(total_) + " eventi");
    offset_ > 0 ? previous_->activate() : previous_->deactivate();
    last < total_ ? next_->activate() : next_->deactivate();
}

int EventsPage::layoutContent(int x, int y, int w, int h) {
    const int height = std::max(420, h - 8);
    row(x, y, w, height, {{card_, 1}});
    const int left = card_->contentX(), width = card_->contentW(), gap = 8;
    int cy = card_->contentY() + 2, cx = left;
    const int searchW = std::clamp(width - 4 * gap - 150 - 140 - 180 - 110, 160, 460);
    search_->resize(cx, cy, searchW, 30); cx += searchW + gap;
    severity_->resize(cx, cy, 150, 30); cx += 150 + gap;
    state_->resize(cx, cy, 140, 30); cx += 140 + gap;
    role_->resize(cx, cy, 180, 30);
    acknowledge_->resize(left + width - 110, cy, 110, 30);
    cy += 30 + 10;
    const int bottom = card_->contentY() + card_->contentH() - 28;
    table_->resize(left, cy, width, bottom - cy - 10);
    counter_->resize(left, bottom + 4, 260, 22);
    previous_->resize(left + width - 250, bottom, 120, 28);
    next_->resize(left + width - 122, bottom, 122, 28);
    return y + height + Theme::gap;
}

}  // namespace im::dashboard

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;

namespace {
constexpr const char* kSectionNames[] = {"Macchine", "Linee", "Allarmi", "Turni", "Operatori", "Generale"};
constexpr const char* kNewTitles[] = {"Nuova macchina", "Nuova linea", "Nuovo allarme", "Nuovo turno", "Nuovo operatore", ""};
constexpr const char* kFixedModbus = "modbus_tcp";  // l'unico protocollo che si configura qui
constexpr std::array<const char*, 3> kModes{"None", "Sign", "SignAndEncrypt"};
constexpr std::array<const char*, 3> kPolicies{"Basic256Sha256", "Aes128_Sha256_RsaOaep", "Aes256_Sha256_RsaPss"};
constexpr const char* kDays[] = {"Lun", "Mar", "Mer", "Gio", "Ven", "Sab", "Dom"};

// "Modbus TCP" per -1.
std::string protocolName(int index) { return index < 0 ? "Modbus TCP" : kPlcProtocols[static_cast<std::size_t>(index)].label; }

template <typename Names>
int indexOf(const Names& names, const std::string& s) {
    for (std::size_t i = 0; i < names.size(); ++i) if (s == names[i]) return static_cast<int>(i);
    return 0;
}

std::string clock(int minutes) {
    char s[8];
    std::snprintf(s, sizeof s, "%02d:%02d", minutes / 60, minutes % 60);
    return s;
}

bool parseClock(const char* text, int& minutes) {
    int h = -1, m = -1, used = 0;
    if (sscanf_s(text, " %d:%d %n", &h, &m, &used) != 2 || text[used] != '\0' || h < 0 || h > 23 || m < 0 || m > 59) return false;
    minutes = h * 60 + m;
    return true;
}

std::string daysText(unsigned mask) {
    if (mask == 0x7F) return "Tutti";
    std::string s;
    for (int i = 0; i < 7; ++i) if (mask >> i & 1) s += (s.empty() ? "" : " ") + std::string(kDays[i]);
    return s;
}
}  // namespace

// Sette pulsanti, uno per giorno.
class SetupPage::DayPicker : public Fl_Group {
public:
    explicit DayPicker(std::function<void()> changed) : Fl_Group(0, 0, 10, 30) {
        for (int i = 0; i < 7; ++i)
            add(days_[static_cast<std::size_t>(i)] = new ui::CustomButton(0, 0, 10, 30, kDays[i], [this, i, changed] { set(mask_ ^ (1u << i)); changed(); }, ui::CustomButton::Kind::Toggle));
        resizable(nullptr);
        end();
    }
    void set(unsigned mask) {
        mask_ = mask;
        for (std::size_t i = 0; i < days_.size(); ++i) days_[i]->setOn(mask >> i & 1);
    }
    unsigned mask() const { return mask_; }
    void resize(int X, int Y, int W, int H) override {
        Fl_Widget::resize(X, Y, W, H);
        for (int i = 0; i < 7; ++i) days_[static_cast<std::size_t>(i)]->resize(X + i * (W + 4) / 7, Y, (W + 4) / 7 - 4, H);
    }

private:
    std::array<ui::CustomButton*, 7> days_{};
    unsigned mask_ = 0;
};

// ---- Campi --------------------------------------------------------------------

void SetupPage::field(Section s, const char* label, Fl_Widget* widget, std::function<void()> load, std::function<bool()> store) {
    auto* l = new ui::Label(label);
    formCard_->add(l);
    formCard_->add(widget);
    fields_[s].push_back({l, widget, std::move(load), std::move(store)});
}

ui::CustomInput* SetupPage::input(const char* placeholder) {
    return new ui::CustomInput(0, 0, 10, 30, placeholder, [this] { dirty_ = true; }, true);
}

void SetupPage::text(Section s, const char* label, std::string& target, const char* placeholder) {
    auto* i = input(placeholder);
    field(s, label, i, [i, &target] { i->value(target.c_str()); }, [i, &target] { target = i->value(); return true; });
}

template <typename T>
Fl_Widget* SetupPage::number(Section s, const char* label, T& target, double min, double max, int decimals, double scale) {
    auto* i = input("");
    const auto shown = [&target, decimals, scale] { return ui::number(static_cast<double>(target) * scale, decimals); };
    field(s, label, i, [i, shown] { i->value(shown().c_str()); i->setInvalid(false); }, [i, shown, &target, min, max, decimals, scale] {
        if (shown() == i->value()) return true;  // non toccato: resta il valore esatto, non quello arrotondato a video
        double v = 0;
        const bool ok = ui::parseNumber(i->value(), decimals, v) && v >= min && v <= max;
        i->setInvalid(!ok);
        if (ok) target = static_cast<T>(v / scale);
        return ok;
    });
    return i;
}

void SetupPage::choice(Section s, const char* label, std::vector<std::pair<int, std::string>> items, std::function<int()> get, std::function<void(int)> set) {
    auto* c = new ui::CustomChoice(0, 0, 10, 30, [this](int) { dirty_ = true; });
    c->setItems(std::move(items));
    field(s, label, c, [c, get = std::move(get)] { c->select(get()); }, [c, set = std::move(set)] { set(c->selected()); return true; });
}

void SetupPage::flag(Section s, const char* label, bool& target, const char* yes, const char* no) {
    choice(s, label, {{1, yes}, {0, no}}, [&target] { return target ? 1 : 0; }, [&target](int v) { target = v == 1; });
}

SetupPage::SetupPage(UiContext& ctx) : Page(ctx) {
    for (int i = 0; i < kSections; ++i)
        add(tabs_[static_cast<std::size_t>(i)] = new ui::CustomButton(0, 0, 10, 32, kSectionNames[i], [this, i] { if (discard()) open(static_cast<Section>(i)); }, ui::CustomButton::Kind::Toggle));
    add(denied_ = new ui::Label("Macchine, linee e turni si modificano con il ruolo Amministratore."));
    add(listCard_ = new ui::CustomCard(0, 0, 100, 100, " "));
    const std::array<std::vector<ui::TableColumn>, kSections - 1> columns{{{{"Macchina", 1.7}, {"Linea", .9}, {"Protocollo", 1.3}}, {{"Linea", 1}, {"Macchine", 1, true}}, {{"Codice", .6}, {"Allarme", 2.2}, {"Gravità", 1}},
                                                                           {{"Turno", 1}, {"Orario", 1.1}, {"Giorni", 1.6}}, {{"Operatore", 1.5}, {"Matricola", 1}}}};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        listCard_->add(tables_[i] = new ui::CustomTable(columns[i]));
        tables_[i]->onRow = [this](std::int64_t id) { if (id != selected_[section_] && discard()) edit(id); };
    }
    add(formCard_ = new ui::CustomCard(0, 0, 100, 100, " "));

    auto& m = machine_.config;
    text(Machines, "Codice", m.code);
    text(Machines, "Nome", m.name);
    text(Machines, "Descrizione", m.description);
    lineChoice_ = new ui::CustomChoice(0, 0, 10, 30, [this](int) { dirty_ = true; });
    field(Machines, "Linea", lineChoice_, [this, &m] { lineChoice_->select(m.lineId); }, [this, &m] { m.lineId = lineChoice_->selected(); return true; });
    number(Machines, "Ciclo ideale (s)", m.oee.idealCycleSec, 0.01, 86400, 2);
    number(Machines, "Pezzi per turno", m.shiftTarget, 0, 1e9);
    number(Machines, "Obiettivo OEE (%)", m.oee.targetOee, 0, 100, 1, 100);
    number(Machines, "Availability (%)", m.oee.targetAvailability, 0, 100, 1, 100);
    number(Machines, "Performance (%)", m.oee.targetPerformance, 0, 100, 1, 100);
    number(Machines, "Quality (%)", m.oee.targetQuality, 0, 100, 1, 100);
    flag(Machines, "Manutenzione", m.oee.maintenanceIsPlanned, "Non pesa sull'OEE", "Conta come fermo");
    flag(Machines, "Dati mancanti", m.oee.offlineIsDowntime, "Contano come fermo", "Esclusi dall'OEE");
    flag(Machines, "Stato WARNING", m.oee.warningIsOperating, "Conta come marcia", "Conta come fermo");
    flag(Machines, "Oltre il 100%", m.oee.capPerformance, "Performance limitata", "Performance libera");
    protocolChoice_ = new ui::CustomChoice(0, 0, 10, 30, [this](int) { dirty_ = true; showModbus(); });
    field(Machines, "Protocollo", protocolChoice_, [this, &m] {
        // Gli altri protocolli si possono scegliere solo dopo averne collegato le variabili.
        const int used = plcProtocolIndex(m.protocol);
        std::vector<std::pair<int, std::string>> items{{-1, protocolName(-1)}};
        for (int i = 0; i < static_cast<int>(kPlcProtocols.size()); ++i) if (i == used || machine_.mapped >> i & 1) items.push_back({i, protocolName(i)});
        protocolChoice_->setItems(std::move(items));
        protocolChoice_->select(used);
        showModbus();
    }, [this, &m] { const int i = protocolChoice_->selected(); m.protocol = i < 0 ? kFixedModbus : kPlcProtocols[static_cast<std::size_t>(i)].id; return true; });
    text(Machines, "Indirizzo Modbus", m.modbus.host);
    modbus_[0] = fields_[Machines].back().widget;
    modbus_[1] = number(Machines, "Porta", m.modbus.port, 1, 65535);
    modbus_[2] = number(Machines, "Unità", m.modbus.unitId, 0, 255);
    modbus_[3] = number(Machines, "Primo registro", m.modbus.baseRegister, 0, 65522);

    text(Lines, "Nome", line_.name);
    text(Lines, "Descrizione", line_.description);

    number(Alarms, "Codice", alarm_.code, 1, 2'000'000'000);
    text(Alarms, "Descrizione", alarm_.description);
    text(Alarms, "Categoria", alarm_.category, "Elettrico, Meccanico...");
    std::vector<std::pair<int, std::string>> severities;
    for (int i = 0; i < kSeverityCount; ++i) severities.push_back({i, std::string(toString(static_cast<AlarmSeverity>(i)))});
    choice(Alarms, "Gravità", std::move(severities), [this] { return static_cast<int>(alarm_.severity); }, [this](int v) { alarm_.severity = static_cast<AlarmSeverity>(v); });
    flag(Alarms, "Ferma la macchina", alarm_.causesStop, "Sì", "No");

    text(Shifts, "Nome", shift_.name);
    const auto time = [this](const char* label, int& target) {
        auto* i = input("hh:mm");
        field(Shifts, label, i, [i, &target] { i->value(clock(target).c_str()); i->setInvalid(false); }, [i, &target] { const bool ok = parseClock(i->value(), target); i->setInvalid(!ok); return ok; });
    };
    time("Inizio", shift_.startMin);
    time("Fine", shift_.endMin);
    auto* breaks = input("ora e minuti: 10:00 15, 12:30 30");
    field(Shifts, "Pause", breaks, [this, breaks] {
        std::string s;
        for (const auto& b : shift_.breaks) s += (s.empty() ? "" : ", ") + clock(b.startMin) + " " + std::to_string(b.minutes);
        breaks->value(s.c_str());
        breaks->setInvalid(false);
    }, [this, breaks] {
        std::vector<ShiftBreak> out;
        std::string s = breaks->value();
        bool ok = true;
        for (std::size_t at = 0; ok && at < s.size();) {
            const std::size_t end = std::min(s.find_first_of(",;", at), s.size());
            const std::string item = s.substr(at, end - at);
            at = end + 1;
            if (item.find_first_not_of(' ') == std::string::npos) continue;
            int h = -1, min = -1, length = 0, used = 0;
            ok = sscanf_s(item.c_str(), " %d:%d %d %n", &h, &min, &length, &used) == 3 && used == static_cast<int>(item.size()) && h >= 0 && h < 24 && min >= 0 && min < 60 && length > 0 && length <= 480;
            if (ok) out.push_back({h * 60 + min, length});
        }
        breaks->setInvalid(!ok);
        if (ok) shift_.breaks = std::move(out);
        return ok;
    });
    auto* days = new DayPicker([this] { dirty_ = true; });
    field(Shifts, "Giorni di inizio", days, [this, days] { days->set(shift_.daysMask); }, [this, days] { shift_.daysMask = days->mask(); return true; });

    text(Operators, "Nome", operator_.name);
    text(Operators, "Matricola", operator_.badge);

    text(General, "Nome", plant_.plantName);
    text(General, "Codice", plant_.plantCode);
    text(General, "Azienda", plant_.company);
    number(General, "Lettura ogni (ms)", plant_.pollIntervalMs, 50, 60000);
    number(General, "Attesa risposta (ms)", plant_.liveTimeoutMs, 50, 60000);
    number(General, "Dati tenuti (giorni)", plant_.retentionDays, 1, 36500);
    const auto option = [this](const char* label, std::string& target, const std::array<const char*, 3>& names, const std::array<const char*, 3>& shown) {
        std::vector<std::pair<int, std::string>> items;
        for (int i = 0; i < 3; ++i) items.push_back({i, shown[static_cast<std::size_t>(i)]});
        choice(General, label, std::move(items), [&target, &names] { return indexOf(names, target); }, [&target, &names](int v) { target = names[static_cast<std::size_t>(v)]; });
    };
    static constexpr std::array<const char*, 3> modeNames{"Nessuna", "Solo firma", "Firma e cifratura"};
    option("Sicurezza OPC UA", plant_.securityMode, kModes, modeNames);
    option("Algoritmo OPC UA", plant_.securityPolicy, kPolicies, kPolicies);
    text(General, "Utente OPC UA", plant_.username, "vuoto: accesso anonimo");

    formCard_->add(help_ = new ui::Label);
    formCard_->add(save_ = new ui::CustomButton(0, 0, 10, 32, "Salva", [this] { save(); }, ui::CustomButton::Kind::Primary));
    formCard_->add(new_ = new ui::CustomButton(0, 0, 10, 32, "Nuovo", [this] { if (discard()) edit(0); }));
    formCard_->add(copy_ = new ui::CustomButton(0, 0, 10, 32, "Duplica", [this] { if (discard()) duplicate(); }));
    formCard_->add(remove_ = new ui::CustomButton(0, 0, 10, 32, "Elimina", [this] { remove(); }));
}

// ---- Elenchi --------------------------------------------------------------------

bool SetupPage::discard() {
    if (dirty_ && !ui::confirm("Le modifiche non salvate andranno perse.", "Continua")) return false;
    dirty_ = false;
    return true;
}

void SetupPage::onShow() {
    const bool allowed = ctx_.user.can(Permission::ManagePlant);
    for (auto* t : tabs_) allowed ? t->show() : t->hide();
    for (auto* c : {listCard_, formCard_}) allowed ? c->show() : c->hide();
    allowed ? denied_->hide() : denied_->show();
    if (user_ != ctx_.user.id) { user_ = ctx_.user.id; dirty_ = false; }  // le modifiche di un altro utente non restano
    relayout();
    if (allowed && !dirty_) load();
}

void SetupPage::load() {
    ctx_.app.requestSetup([this](PlantSetup setup, const std::string& error) {
        if (!error.empty()) { ctx_.notify("Dati dello stabilimento non disponibili: " + error, true); return; }
        if (dirty_ && setup.revision == setup_.revision) return;  // l'utente ha gia' iniziato a scrivere
        dirty_ = false;
        setup_ = std::move(setup);
        showLists();
        open(section_);
    });
}

std::vector<std::int64_t> SetupPage::ids(Section s) const {
    std::vector<std::int64_t> out;
    const auto add = [&](const auto& items) { for (const auto& i : items) out.push_back(i.id); };
    switch (s) {
        case Machines: for (const auto& m : setup_.machines) out.push_back(m.config.id); break;
        case Lines: add(setup_.lines); break;
        case Alarms: for (const auto& a : setup_.alarms) out.push_back(a.code); break;
        case Shifts: add(setup_.shifts); break;
        case Operators: add(setup_.operators); break;
        default: break;
    }
    return out;
}

void SetupPage::showLists() {
    std::array<std::vector<ui::TableRow>, kSections - 1> rows;
    const auto lineName = [this](int id) { for (const auto& l : setup_.lines) if (l.id == id) return l.name; return std::string("-"); };
    for (const auto& [m, mapped] : setup_.machines)
        rows[Machines].push_back({m.id, {{m.code + "  " + m.name}, {lineName(m.lineId)}, {protocolName(plcProtocolIndex(m.protocol))}}});
    std::vector<std::pair<int, std::string>> lines;
    for (const auto& l : setup_.lines) {
        const auto n = std::count_if(setup_.machines.begin(), setup_.machines.end(), [&](const auto& m) { return m.config.lineId == l.id; });
        rows[Lines].push_back({l.id, {{l.name}, {std::to_string(n)}}});
        lines.push_back({l.id, l.name});
    }
    lineChoice_->setItems(std::move(lines));
    for (const auto& a : setup_.alarms) rows[Alarms].push_back({a.code, {{std::to_string(a.code)}, {a.description}, {std::string(toString(a.severity)), Theme::get().severity(a.severity)}}});
    for (const auto& s : setup_.shifts) rows[Shifts].push_back({s.id, {{s.name}, {clock(s.startMin) + " - " + clock(s.endMin)}, {daysText(s.daysMask)}}});
    for (const auto& o : setup_.operators) rows[Operators].push_back({o.id, {{o.name}, {o.badge}}});
    for (std::size_t i = 0; i < rows.size(); ++i) tables_[i]->setRows(std::move(rows[i]));
}

void SetupPage::open(Section s) {
    section_ = s;
    for (std::size_t i = 0; i < tabs_.size(); ++i) tabs_[i]->setOn(static_cast<int>(i) == s);
    for (std::size_t i = 0; i < tables_.size(); ++i) static_cast<int>(i) == s ? tables_[i]->show() : tables_[i]->hide();
    for (int i = 0; i < kSections; ++i)
        for (auto& f : fields_[static_cast<std::size_t>(i)]) for (Fl_Widget* o : {static_cast<Fl_Widget*>(f.label), f.widget}) i == s ? o->show() : o->hide();
    s == General ? listCard_->hide() : listCard_->show();
    s == General ? new_->hide() : new_->show();
    s == Machines ? copy_->show() : copy_->hide();
    listCard_->setTitle(kSectionNames[s]);
    static constexpr const char* help[] = {
        "Una macchina eliminata non compare più, ma il suo storico resta nel database.\nOPC UA, EtherNet/IP, Schneider e Siemens si scelgono da Variabili PLC.",
        "Una linea si può eliminare quando nessuna macchina la usa.",
        "Il codice è quello inviato dal PLC.\nUn codice non elencato viene registrato comunque.",
        "Una fine uguale o precedente all'inizio indica il giorno dopo.\nI turni non possono sovrapporsi.",
        "Operatori senza accesso al programma.\nChi accede si aggiunge dalla pagina Utenti.",
        "La password OPC UA non si scrive qui: resta nella variabile d'ambiente del PC che legge i PLC.\nRidurre i giorni elimina i dati più vecchi."};
    help_->set(help[s]);
    auto known = ids(s);
    if (newest_ && !known.empty()) selected_[s] = *std::max_element(known.begin(), known.end());
    newest_ = false;
    if (s != General && std::find(known.begin(), known.end(), selected_[s]) == known.end()) selected_[s] = known.empty() ? 0 : known.front();
    edit(selected_[s]);
    if (s != General) tables_[static_cast<std::size_t>(s)]->reveal(selected_[s]);
}

void SetupPage::edit(std::int64_t id) {
    selected_[section_] = id;
    const auto pick = [id](const auto& items, auto& target, auto fresh) {
        const auto it = std::find_if(items.begin(), items.end(), [id](const auto& i) { return i.id == id; });
        target = it == items.end() ? fresh : *it;
    };
    std::string title = kNewTitles[section_];
    switch (section_) {
        case Machines: {
            const auto it = std::find_if(setup_.machines.begin(), setup_.machines.end(), [id](const auto& m) { return m.config.id == id; });
            machine_ = it == setup_.machines.end() ? MachineSetup{} : *it;
            if (id == 0) { machine_.config.protocol = kFixedModbus; machine_.config.code = freeCode(); if (!setup_.lines.empty()) machine_.config.lineId = setup_.lines.front().id; }
            else title = machine_.config.code + "  " + machine_.config.name;
            break;
        }
        case Lines: pick(setup_.lines, line_, LineConfig{}); if (id) title = line_.name; break;
        case Alarms: {
            const auto it = std::find_if(setup_.alarms.begin(), setup_.alarms.end(), [id](const auto& a) { return a.code == id; });
            alarm_ = it == setup_.alarms.end() ? AlarmDefinition{} : *it;
            if (id) title = "Allarme " + std::to_string(id);
            else for (const auto& a : setup_.alarms) alarm_.code = std::max(alarm_.code, a.code + 1);
            break;
        }
        case Shifts: pick(setup_.shifts, shift_, ShiftConfig{}); if (id) title = shift_.name; break;
        case Operators: pick(setup_.operators, operator_, OperatorConfig{}); if (id) title = operator_.name; break;
        case General: plant_ = setup_; title = "Dati generali"; break;
        case kSections: break;
    }
    showForm(title);
}

void SetupPage::showForm(const std::string& title) {
    const std::int64_t id = selected_[section_];
    formCard_->setTitle(title);
    if (section_ != General) tables_[static_cast<std::size_t>(section_)]->setSelected(id);
    for (auto& f : fields_[section_]) f.load();
    id && section_ != General ? remove_->show() : remove_->hide();
    id && section_ == Machines ? copy_->show() : copy_->hide();
    relayout();
}

std::string SetupPage::freeCode() const {
    for (std::size_t n = setup_.machines.size() + 1;; ++n) {
        const std::string code = (n < 10 ? "M0" : "M") + std::to_string(n);
        if (std::none_of(setup_.machines.begin(), setup_.machines.end(), [&](const auto& m) { return m.config.code == code; })) return code;
    }
}

void SetupPage::duplicate() {
    // Le variabili del PLC sono di una sola macchina: la copia riparte da Modbus.
    machine_.mapped = 0;
    machine_.config.id = 0;
    machine_.config.protocol = kFixedModbus;
    machine_.config.code = freeCode();
    selected_[Machines] = 0;
    showForm("Copia di " + machine_.config.name);
    dirty_ = true;
}

void SetupPage::showModbus() {
    const bool on = protocolChoice_->selected() < 0;
    for (auto* o : modbus_) on ? o->activate() : o->deactivate();
}

// ---- Salvataggio -------------------------------------------------------------------

void SetupPage::save() {
    bool ok = true;
    for (auto& f : fields_[section_]) ok = f.store() && ok;
    if (!ok) { ctx_.notify("Valori non validi: correggere i campi in rosso", true); return; }
    PlantSetup next = setup_;
    const std::int64_t id = selected_[section_];
    const auto put = [id](auto& items, const auto& item, auto idOf) {
        const auto it = std::find_if(items.begin(), items.end(), [&](const auto& i) { return idOf(i) == id; });
        if (id && it != items.end()) *it = item; else items.push_back(item);
    };
    const auto plain = [](const auto& i) { return static_cast<std::int64_t>(i.id); };
    std::string what;
    switch (section_) {
        case Machines: put(next.machines, machine_, [](const auto& m) { return static_cast<std::int64_t>(m.config.id); }); what = "Macchina salvata"; break;
        case Lines: put(next.lines, line_, plain); what = "Linea salvata"; break;
        case Alarms: put(next.alarms, alarm_, [](const auto& a) { return static_cast<std::int64_t>(a.code); }); what = "Allarme salvato"; break;
        case Shifts: put(next.shifts, shift_, plain); what = "Turno salvato"; break;
        case Operators: put(next.operators, operator_, plain); what = "Operatore salvato"; break;
        case General:
            if (plant_.retentionDays < setup_.retentionDays &&
                !ui::confirm("I dati più vecchi di " + std::to_string(plant_.retentionDays) + " giorni verranno eliminati subito e non si potranno recuperare.", "Elimina e salva")) return;
            next = plant_;
            what = "Dati generali salvati";
            break;
        case kSections: return;
    }
    if (section_ == Alarms) send(std::move(next), what, alarm_.code, false);
    else send(std::move(next), what, id, id == 0 && section_ != General);
}

void SetupPage::remove() {
    const std::int64_t id = selected_[section_];
    const auto drop = [id](auto& items) { std::erase_if(items, [id](const auto& i) { return i.id == id; }); };
    PlantSetup next = setup_;
    std::string name;
    switch (section_) {
        case Machines: std::erase_if(next.machines, [id](const auto& m) { return m.config.id == id; }); name = machine_.config.code + " " + machine_.config.name; break;
        case Lines: drop(next.lines); name = line_.name; break;
        case Alarms: std::erase_if(next.alarms, [id](const auto& a) { return a.code == id; }); name = "allarme " + std::to_string(id); break;
        case Shifts: drop(next.shifts); name = shift_.name; break;
        case Operators: drop(next.operators); name = operator_.name; break;
        default: return;
    }
    const char* extra = section_ == Machines ? "\nAnche il collegamento alle variabili del PLC verrà eliminato. Lo storico resta nel database." : "";
    if (!ui::confirm("Eliminare " + name + "?" + extra, "Elimina")) return;
    send(std::move(next), "Eliminazione completata", 0, false);
}

void SetupPage::send(PlantSetup next, const std::string& done, std::int64_t select, bool newest) {
    for (auto* b : {save_, remove_}) b->deactivate();
    ctx_.app.saveSetup(next, [this, done, select, newest, section = section_](const std::string& error) {
        for (auto* b : {save_, remove_}) b->activate();
        if (error.empty()) {
            dirty_ = false;
            newest_ = newest && section == section_;
            selected_[section] = select;
        }
        ctx_.notify(error.empty() ? done : "Non salvato: " + error, !error.empty());
        load();  // dopo un errore ricarica solo se i dati sono cambiati altrove
    });
}

int SetupPage::layoutContent(int x, int y, int w, int h) {
    if (!listCard_->visible() && !formCard_->visible()) { denied_->resize(x, y + 12, w, 24); return y + 40; }
    const int tab = std::min(130, (w - 5 * 8) / kSections);
    for (std::size_t i = 0; i < tabs_.size(); ++i) tabs_[i]->resize(x + static_cast<int>(i) * (tab + 8), y + 4, tab, 32);
    y += 48;
    const auto& fields = fields_[section_];
    const bool wide = section_ == Machines || section_ == General;
    const int columns = wide ? 2 : 1, rows = (static_cast<int>(fields.size()) + columns - 1) / columns;
    const int needed = 38 + rows * 36 + 54 + 44 + Theme::padding;
    const int height = std::max(needed, std::min(h - 48 - Theme::gap, 640));
    if (section_ == General) y = row(x, y, std::min(w, 1100), needed, {{formCard_, 1}});
    else y = row(x, y, w, height, {{listCard_, 1}, {formCard_, wide ? 1.55 : 1.1}});
    if (section_ != General) tables_[static_cast<std::size_t>(section_)]->resize(listCard_->contentX(), listCard_->contentY(), listCard_->contentW(), listCard_->contentH());
    const int left = formCard_->contentX(), top = formCard_->contentY(), inner = formCard_->contentW(), each = (inner - (columns - 1) * 20) / columns, label = 132;
    for (int i = 0; i < static_cast<int>(fields.size()); ++i) {
        const auto& f = fields[static_cast<std::size_t>(i)];
        const int cx = left + i / rows * (each + 20), cy = top + i % rows * 36;
        f.label->resize(cx, cy + 5, label, 20);
        f.widget->resize(cx + label + 4, cy, each - label - 4, 30);
    }
    const int below = top + rows * 36 + 6;
    help_->resize(left, below, inner, 38);
    int cx = left;
    for (auto* b : {save_, new_, copy_, remove_}) if (b->visible()) { b->resize(cx, below + 50, 100, 32); cx += 108; }
    return y;
}

}  // namespace im::dashboard

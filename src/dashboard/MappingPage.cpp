#include <FL/Fl.H>

#include <algorithm>

#include "communication/PlcDataProvider.h"
#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;

namespace {
constexpr int kNoCode = -1;  // allarme aggiunto ma non ancora indicato: evita di scambiare un segnale vero/falso per un codice
// Esempi mostrati nei campi vuoti, nello stesso ordine di kPlcProtocols.
struct Hints { const char *address, *node; };
constexpr std::array<Hints, kPlcProtocols.size()> kHints{{{"Indirizzo del PLC, es. opc.tcp://192.168.0.10:4840", "Identificatore del nodo, es. ns=2;s=M01.Stato"},
                                                          {"Es. 192.168.0.10; con CPU nello slot 3: 192.168.0.10/1,3", "Es. Pressa.Stato, un bit: Pressa.Bit.3"},
                                                          {"Es. 192.168.0.10; con unità 1: 192.168.0.10/1", "Es. %MW100, %MW100:DINT, %M10"},
                                                          {"Es. 192.168.0.10; rack 0 e slot 3: 192.168.0.10/0,3", "Es. DB1.DBW10, DB1.DBD4:REAL"}}};
constexpr double kRefreshSec = 2.0;
constexpr std::size_t kLiveVariables = 200;  // variabili dell'elenco con valore aggiornato

struct Field { const char* label; std::string PlcMapping::* node; };
constexpr std::array<Field, 7> kFields{{{"Stato macchina *", &PlcMapping::status}, {"Pezzi totali", &PlcMapping::total}, {"Pezzi buoni", &PlcMapping::good},
                                        {"Pezzi scartati", &PlcMapping::scrap}, {"Velocità (pezzi/min)", &PlcMapping::speed},
                                        {"Ultimo ciclo (secondi)", &PlcMapping::cycle}, {"Causa del fermo", &PlcMapping::reason}}};
constexpr int kFieldCount = static_cast<int>(kFields.size());

std::string shortName(const std::string& node) {
    const auto at = node.find(";s=");
    return at == std::string::npos ? node : node.substr(at + 3);
}

std::string valueText(const PlcClient::Value& v) {
    if (!v.error.empty()) return v.error;
    std::string s;
    for (std::size_t i = 0; i < v.numbers.size() && i < 6; ++i) {
        const double n = v.numbers[i];
        s += (i ? ", " : "") + ui::number(n, n == static_cast<double>(static_cast<long long>(n)) ? 0 : 2);
    }
    return v.numbers.empty() ? "vuoto" : v.numbers.size() > 6 ? s + ", ..." : s;
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

std::string trimmed(const char* text) {
    std::string s = text;
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    return s;
}

// Cartella, struttura o vettore: se ne mostra il contenuto.
bool isContainer(const PlcClient::Node& n) { return !n.variable || n.value.error == PlcClient::kNotNumeric; }
}  // namespace

MappingPage::MappingPage(UiContext& ctx) : Page(ctx) {
    using ui::CustomButton;
    add(plcCard_ = new ui::CustomCard(0, 0, 100, 100, "1. Scegliere la macchina e collegarsi al PLC"));
    plcCard_->add(machine_ = new ui::CustomChoice(0, 0, 10, 30, [this](int id) { selectMachine(id); }));
    plcCard_->add(protocol_ = new ui::CustomChoice(0, 0, 10, 30, [this](int id) { selectProtocol(static_cast<std::size_t>(id)); }));
    std::vector<std::pair<int, std::string>> protocols;
    for (const auto& p : kPlcProtocols) protocols.push_back({static_cast<int>(protocols.size()), p.label});
    protocol_->setItems(std::move(protocols));
    plcCard_->add(endpoint_ = new ui::CustomInput(0, 0, 10, 30, kHints[0].address, [this] { connectPlc(); }));
    plcCard_->add(connect_ = new CustomButton(0, 0, 10, 32, "Collega", [this] { connectPlc(); }));
    plcCard_->add(save_ = new CustomButton(0, 0, 10, 32, "Salva mappatura", [this] { save(); }, CustomButton::Kind::Primary));
    plcCard_->add(status_ = new ui::Label);

    add(nodesCard_ = new ui::CustomCard(0, 0, 100, 100, "2. Variabili del PLC"));
    nodesCard_->add(back_ = new CustomButton(0, 0, 10, 30, "Indietro", [this] { back(); }));
    nodesCard_->add(search_ = new ui::CustomInput(0, 0, 10, 30, "Cerca in questa cartella", [this] { showNodes(); }, true));
    nodesCard_->add(path_ = new ui::Label);
    nodesCard_->add(nodes_ = new ui::CustomTable({{"Nome", 2}, {"Valore attuale", 1, true}}));
    nodes_->setEmptyText("Scrivere l'indirizzo del PLC e premere Collega");
    nodes_->onRow = [this](std::int64_t row) { pick(static_cast<std::size_t>(row - 1)); };

    add(fieldsCard_ = new ui::CustomCard(0, 0, 100, 100, "3. Dati della macchina"));
    fieldsCard_->add(hint_ = new ui::Label);
    fieldsCard_->add(fields_ = new ui::CustomTable({{"Dato", 1.3}, {"Variabile del PLC", 1.7}, {"Valore attuale", 1, true}}));
    fields_->onRow = [this](std::int64_t row) { selectField(static_cast<int>(row - 1)); };
    fieldsCard_->add(node_ = new ui::CustomInput(0, 0, 10, 30, kHints[0].node, [this] {
        if (auto* n = selectedNode()) { *n = trimmed(node_->value()); changed(); }
    }, true));
    fieldsCard_->add(alarm_ = new ui::CustomChoice(0, 0, 10, 30, [this](int code) {
        if (auto* d = draft(); d && field_ >= kFieldCount) { d->map().alarms[static_cast<std::size_t>(field_ - kFieldCount)].code = code; changed(); }
    }));
    fieldsCard_->add(addAlarm_ = new CustomButton(0, 0, 10, 30, "Aggiungi allarme", [this] {
        if (auto* d = draft()) { d->map().alarms.push_back({"", kNoCode}); changed(); selectField(fieldCount() - 1); }
    }));
    fieldsCard_->add(clear_ = new CustomButton(0, 0, 10, 30, "Togli", [this] { clearField(); }));

    add(codesCard_ = new ui::CustomCard(0, 0, 100, 100, "4. Quale valore del PLC corrisponde a ogni stato"));
    for (int i = 0; i < kStatusCount; ++i) {
        codesCard_->add(codeLabels_[static_cast<std::size_t>(i)] = new ui::Label(std::string(toString(static_cast<MachineStatus>(i)))));
        codesCard_->add(codes_[static_cast<std::size_t>(i)] = new ui::CustomInput(0, 0, 10, 30, "nessuno", [this, i] {
            if (auto* d = draft()) { d->codes()[static_cast<std::size_t>(i)] = codes_[static_cast<std::size_t>(i)]->value(); changed(); }
        }, true));
    }
    codesCard_->add(codesHint_ = new ui::Label);
    Fl::add_timeout(kRefreshSec, onTimer, this);
}

MappingPage::~MappingPage() { Fl::remove_timeout(onTimer, this); }

MappingPage::Draft* MappingPage::draft() {
    const auto it = std::find_if(drafts_.begin(), drafts_.end(), [this](const auto& d) { return d.saved.machineId == machineId_; });
    return it == drafts_.end() ? nullptr : &*it;
}

int MappingPage::fieldCount() { auto* d = draft(); return kFieldCount + (d ? static_cast<int>(d->map().alarms.size()) : 0); }

std::string* MappingPage::selectedNode() {
    auto* d = draft();
    if (!d || field_ < 0 || field_ >= fieldCount()) return nullptr;
    return field_ < kFieldCount ? &(d->map().*kFields[static_cast<std::size_t>(field_)].node) : &d->map().alarms[static_cast<std::size_t>(field_ - kFieldCount)].node;
}

void MappingPage::onShow() {
    const bool allowed = ctx_.user.can(Permission::Configure);
    for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{machine_, protocol_, endpoint_, connect_, save_}) allowed ? o->activate() : o->deactivate();
    for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{nodesCard_, fieldsCard_, codesCard_}) allowed ? o->show() : o->hide();
    relayout();
    if (!allowed) { status_->set("Le variabili si collegano con il ruolo Manutentore o Amministratore."); return; }
    if (std::any_of(drafts_.begin(), drafts_.end(), [](const auto& d) { return d.dirty; })) return;  // modifiche in corso: non si perdono
    load();
}

void MappingPage::load() {
    std::vector<std::pair<int, std::string>> alarms{{kNoCode, "Scegliere quale allarme segnala questa variabile"}, {0, "La variabile contiene il codice dell'allarme (o un elenco di codici)"}};
    for (const auto& a : ctx_.app.config()->alarms) alarms.push_back({a.code, std::to_string(a.code) + "  " + a.description});
    alarm_->setItems(std::move(alarms));
    ctx_.app.requestMappings([this](std::vector<MachineMapping> mappings, const std::string& error) {
        if (!error.empty()) { status_->set("Mappatura non disponibile: " + error); return; }
        drafts_.clear();
        std::vector<std::pair<int, std::string>> items;
        for (auto& m : mappings) {
            items.push_back({m.machineId, m.label});
            Draft d;
            int shown = plcProtocolIndex(m.protocol);
            for (std::size_t i = 0; i < kPlcProtocols.size(); ++i) {
                const auto& map = m.*kPlcProtocols[i].mapping;
                d.allCodes[i] = PlcDataProvider::statusCodes(map.statusMap);
                if (shown < 0 && !map.endpointUrl.empty()) shown = static_cast<int>(i);
            }
            d.protocol = static_cast<std::size_t>(std::max(shown, 0));
            d.saved = std::move(m);
            drafts_.push_back(std::move(d));
        }
        if (drafts_.empty()) return;
        machine_->setItems(std::move(items));
        // Si parte dalla macchina gia' scelta qui o nel filtro generale.
        if (!draft()) machineId_ = ctx_.filters.state().machineId;
        if (!draft()) machineId_ = drafts_.front().saved.machineId;
        machine_->select(machineId_);
        selectMachine(machineId_);
    });
}

void MappingPage::selectMachine(int id) {
    machineId_ = id;
    auto* d = draft();
    if (!d) return;
    // Spesso piu' macchine stanno sullo stesso PLC o gateway: si propone l'ultimo indirizzo usato.
    const bool empty = std::all_of(kPlcProtocols.begin(), kPlcProtocols.end(), [&](const auto& p) { return (d->saved.*p.mapping).endpointUrl.empty(); });
    if (!connected_.empty() && !d->dirty && empty) d->protocol = static_cast<std::size_t>(std::max(plcProtocolOfUrl(connected_), 0));
    const auto& protocol = kPlcProtocols[d->protocol];
    if (!connected_.empty() && !connected_.starts_with(protocol.scheme)) forgetPlc();
    const std::string address = d->map().endpointUrl.empty() ? connected_ : d->map().endpointUrl;
    protocol_->select(static_cast<int>(d->protocol));
    endpoint_->setPlaceholder(kHints[d->protocol].address);
    node_->setPlaceholder(kHints[d->protocol].node);
    endpoint_->value(address.c_str() + (d->protocol > 0 && address.starts_with(protocol.scheme) ? std::string_view(protocol.scheme).size() : 0));
    for (std::size_t i = 0; i < codes_.size(); ++i) codes_[i]->value(d->codes()[i].c_str());
    fieldValues_.clear();
    selectField(0);
    showStatus();
    if (!d->map().endpointUrl.empty() && address != connected_) connectPlc();
}

void MappingPage::selectProtocol(std::size_t protocol) {
    auto* d = draft();
    if (!d || d->protocol == protocol) return;
    const auto codes = d->codes();
    d->protocol = protocol;
    // I valori di stato sono della macchina: valgono anche per il protocollo non ancora configurato.
    if (d->map().endpointUrl.empty()) d->codes() = codes;
    forgetPlc();
    selectMachine(machineId_);
}

void MappingPage::forgetPlc() {
    ++generation_;
    connected_.clear();
    list_.clear();
    stack_ = {{"", "PLC"}};
    nodes_->setEmptyText("Scrivere l'indirizzo del PLC e premere Collega");
}

std::string MappingPage::address() {
    const std::string s = trimmed(endpoint_->value());
    const auto* d = draft();
    if (s.empty() || !d || s.find("://") != std::string::npos) return s;
    return kPlcProtocols[d->protocol].scheme + s;
}

void MappingPage::showStatus() {
    const auto* d = draft();
    if (!d) return;
    std::string s = connected_.empty() ? "Non collegato." : "Collegato a " + connected_ + ".";
    if (d->dirty) s += " Modifiche non ancora salvate.";
    else if (const int used = plcProtocolIndex(d->saved.protocol); used != static_cast<int>(d->protocol))
        s += std::string(" Questa macchina usa ") + (used < 0 ? "Modbus TCP a registri fissi" : kPlcProtocols[static_cast<std::size_t>(used)].label) + ": salvando la mappatura passa a " + kPlcProtocols[d->protocol].label + ".";
    else s += " Mappatura salvata.";
    status_->set(s);
}

void MappingPage::connectPlc() {
    auto* d = draft();
    if (!d) return;
    const std::string address = this->address();
    if (address.empty()) { ctx_.notify("Scrivere l'indirizzo del PLC", true); return; }
    // Un indirizzo incollato per intero decide anche il protocollo.
    if (const int protocol = plcProtocolOfUrl(address); protocol >= 0 && protocol != static_cast<int>(d->protocol)) {
        d->protocol = static_cast<std::size_t>(protocol);
        d->map().endpointUrl = address;
        d->dirty = true;
        selectMachine(machineId_);  // si collega da se'
        return;
    }
    forgetPlc();
    showNodes();
    nodes_->setEmptyText("Collegamento in corso...");
    status_->set("Collegamento a " + address + " in corso...");
    open(address);
}

void MappingPage::open(const std::string& address) {
    const int generation = ++generation_;
    ctx_.app.browsePlc(address, stack_.back().first, [this, address, generation](std::vector<PlcClient::Node> nodes, const std::string& error) {
        if (generation != generation_) return;  // nel frattempo e' stato chiesto altro
        if (!error.empty()) {
            connected_.clear();
            nodes_->setEmptyText("PLC non collegato");
            list_.clear();
            showNodes();
            status_->set("Collegamento non riuscito: " + error);
            return;
        }
        if (connected_ != address) {
            connected_ = address;
            if (auto* d = draft(); d && d->map().endpointUrl != address) { d->map().endpointUrl = address; d->dirty = true; }
        }
        list_ = std::move(nodes);
        search_->value("");
        nodes_->setEmptyText("Nessuna variabile in questa cartella");
        showNodes();
        showStatus();
        refreshValues();
    });
}

void MappingPage::back() {
    if (stack_.size() < 2 || connected_.empty()) return;
    stack_.pop_back();
    open(connected_);
}

void MappingPage::showNodes() {
    const auto& t = Theme::get();
    const std::string wanted = lower(search_->value());
    const auto* selected = selectedNode();
    std::vector<ui::TableRow> rows;
    std::int64_t current = 0;
    for (std::size_t i = 0; i < list_.size(); ++i) {
        const auto& n = list_[i];
        if (!wanted.empty() && lower(n.name).find(wanted) == std::string::npos) continue;
        const auto id = static_cast<std::int64_t>(i + 1);
        if (isContainer(n)) rows.push_back({id, {{"▸  " + n.name, t.accent}, {"apri", t.textMuted}}});
        else rows.push_back({id, {{n.name}, {valueText(n.value), n.value.error.empty() ? t.textPrimary : t.warning}}});
        if (selected && *selected == n.id) current = id;
    }
    nodes_->setSelected(current);
    nodes_->setRows(std::move(rows));
    std::string path;
    for (std::size_t i = 0; i < stack_.size(); ++i) path += (i ? "  /  " : "") + stack_[i].second;
    if (list_.size() >= PlcClient::kMaxChildren) path += "   (solo i primi " + std::to_string(PlcClient::kMaxChildren) + ")";
    path_->set(path);
    stack_.size() > 1 ? back_->activate() : back_->deactivate();
}

void MappingPage::pick(std::size_t index) {
    if (index >= list_.size()) return;
    const auto node = list_[index];
    const bool alarm = field_ >= kFieldCount;
    // Un vettore serve solo per i codici di allarme: per gli altri dati si sceglie un elemento.
    if (isContainer(node) || (!alarm && node.value.numbers.size() > 1)) {
        stack_.push_back({node.id, node.name});
        open(connected_);
        return;
    }
    auto* target = selectedNode();
    if (!target) return;
    *target = node.id;
    fieldValues_[node.id] = node.value;
    const int assigned = field_;
    changed();
    ctx_.notify(node.name + " collegata a: " + fieldLabel(assigned), false);
    // Si passa da soli al prossimo dato vuoto, cosi' basta un clic per variabile.
    int next = assigned;
    for (int i = assigned + 1; i < kFieldCount; ++i)
        if ((draft()->map().*kFields[static_cast<std::size_t>(i)].node).empty()) { next = i; break; }
    selectField(next);
}

std::string MappingPage::fieldLabel(int i) {
    if (i < kFieldCount) return kFields[static_cast<std::size_t>(i)].label;
    const int code = draft()->map().alarms[static_cast<std::size_t>(i - kFieldCount)].code;
    return code == kNoCode ? "Allarme da indicare" : code ? "Allarme " + std::to_string(code) : "Codici di allarme";
}

void MappingPage::selectField(int index) {
    field_ = std::clamp(index, 0, fieldCount() - 1);
    const auto* n = selectedNode();
    node_->value(n ? n->c_str() : "");
    const bool alarm = field_ >= kFieldCount;
    if (alarm) alarm_->select(draft()->map().alarms[static_cast<std::size_t>(field_ - kFieldCount)].code);
    alarm ? alarm_->show() : alarm_->hide();
    clear_->setText(alarm ? "Elimina allarme" : "Togli variabile");
    relayout();
    showFields();
    fields_->reveal(field_ + 1);
    showNodes();
}

void MappingPage::showFields() {
    auto* d = draft();
    if (!d) return;
    const auto& t = Theme::get();
    std::vector<ui::TableRow> rows;
    for (int i = 0; i < fieldCount(); ++i) {
        const std::string& node = i < kFieldCount ? d->map().*kFields[static_cast<std::size_t>(i)].node : d->map().alarms[static_cast<std::size_t>(i - kFieldCount)].node;
        const auto value = fieldValues_.find(node);
        const bool known = !node.empty() && value != fieldValues_.end();
        rows.push_back({i + 1, {{fieldLabel(i)}, {node.empty() ? "da scegliere" : shortName(node), node.empty() ? t.textMuted : t.textPrimary},
                                {known ? valueText(value->second) : "-", known && !value->second.error.empty() ? t.warning : 0}}});
    }
    fields_->setRows(std::move(rows));
    fields_->setSelected(field_ + 1);
    hint_->set("Scegliere il dato, poi la variabile a sinistra. Servono lo stato e due contatori.");

    std::string hint = "Più valori si separano con la virgola.";
    if (const auto v = fieldValues_.find(d->map().status); v != fieldValues_.end() && v->second.error.empty() && v->second.numbers.size() == 1) {
        std::string error;
        const auto map = PlcDataProvider::parseStatusCodes(d->codes(), error);
        const auto it = map.find(static_cast<int>(v->second.numbers[0]));
        hint = "Adesso il PLC invia " + valueText(v->second) + ": " + (!error.empty() ? error : it == map.end() ? "nessuno stato corrispondente" : std::string(toString(it->second))) + ". " + hint;
    }
    codesHint_->set(hint);
}

void MappingPage::changed() {
    if (auto* d = draft()) d->dirty = true;
    showFields();
    showStatus();
}

void MappingPage::clearField() {
    auto* d = draft();
    if (!d) return;
    if (field_ >= kFieldCount) d->map().alarms.erase(d->map().alarms.begin() + (field_ - kFieldCount));
    else if (auto* n = selectedNode()) n->clear();
    const int keep = field_;
    field_ = std::min(field_, fieldCount() - 1);
    changed();
    selectField(keep);
}

void MappingPage::refreshValues() {
    auto* d = draft();
    if (!d || connected_.empty() || reading_) return;
    std::vector<std::string> wanted;
    if (d->map().endpointUrl == connected_)
        for (const auto& n : PlcDataProvider::nodes(d->map())) if (!n.empty()) wanted.push_back(n);
    for (const auto& n : list_) {
        if (wanted.size() >= kLiveVariables) break;
        if (!isContainer(n)) wanted.push_back(n.id);
    }
    if (wanted.empty()) return;
    reading_ = true;
    ctx_.app.readPlc(connected_, wanted, [this, wanted, generation = generation_](std::vector<PlcClient::Value> values, const std::string& error) {
        reading_ = false;
        if (generation != generation_) return;
        if (!error.empty() || values.size() != wanted.size()) {
            connected_.clear();  // niente tentativi a ripetizione: si riprova con Collega
            status_->set("Collegamento interrotto: " + error);
            return;
        }
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            fieldValues_[wanted[i]] = values[i];
            for (auto& n : list_) if (n.id == wanted[i]) n.value = values[i];
        }
        showNodes();
        showFields();
    });
}

void MappingPage::onTimer(void* data) {
    auto* self = static_cast<MappingPage*>(data);
    if (self->visible_r()) self->refreshValues();
    Fl::repeat_timeout(kRefreshSec, onTimer, data);
}

void MappingPage::save() {
    auto* d = draft();
    if (!d) return;
    auto& m = d->map();
    m.endpointUrl = address();
    const auto refuse = [&](const std::string& why) { ctx_.notify("Mappatura non salvata: " + why, true); };
    if (m.endpointUrl.empty()) return refuse("manca l'indirizzo del PLC");
    if (m.status.empty()) return refuse("scegliere la variabile dello stato macchina");
    if (int(!m.total.empty()) + int(!m.good.empty()) + int(!m.scrap.empty()) < 2) return refuse("scegliere almeno due contatori fra pezzi totali, buoni e scartati");
    for (const auto& a : m.alarms) if (a.node.empty()) return refuse("un allarme non ha la variabile: sceglierla o eliminare l'allarme");
    for (const auto& a : m.alarms) if (a.code == kNoCode) return refuse("indicare quale allarme segnala " + shortName(a.node));
    std::string error;
    m.statusMap = PlcDataProvider::parseStatusCodes(d->codes(), error);
    if (!error.empty()) return refuse(error);
    save_->deactivate();
    ctx_.app.saveMapping(machineId_, m, [this, id = machineId_, sent = d->codes(), protocol = d->protocol, nodes = PlcDataProvider::nodes(m)](const std::string& failure) {
        save_->activate();
        if (!failure.empty()) { ctx_.notify("Mappatura non salvata: " + failure, true); return; }
        for (auto& x : drafts_) {
            if (x.saved.machineId != id) continue;
            x.saved.protocol = kPlcProtocols[protocol].id;
            // Le modifiche fatte durante il salvataggio restano da salvare.
            if (x.protocol == protocol && x.codes() == sent && PlcDataProvider::nodes(x.map()) == nodes) x.dirty = false;
        }
        showStatus();
        const bool live = ctx_.app.config()->mode == RunMode::Live;
        ctx_.notify(live ? "Mappatura salvata e già in uso" : "Mappatura salvata. Per leggere dal PLC scegliere LIVE in Impostazioni", false);
    });
}

int MappingPage::layoutContent(int x, int y, int w, int) {
    const int gap = 8;
    y = row(x, y, w, 104, {{plcCard_, 1}});
    {
        const int left = plcCard_->contentX(), cy = plcCard_->contentY(), inner = plcCard_->contentW();
        const int machine = std::min(230, inner / 4), connect = 90, saveW = 150;
        machine_->resize(left, cy, machine, 30);
        const int protocol = 180, field = inner - machine - protocol - connect - saveW - 4 * gap;
        protocol_->resize(left + machine + gap, cy, protocol, 30);
        endpoint_->resize(left + machine + protocol + 2 * gap, cy, field, 30);
        connect_->resize(left + machine + protocol + field + 3 * gap, cy - 1, connect, 32);
        save_->resize(left + inner - saveW, cy - 1, saveW, 32);
        status_->resize(left, cy + 35, inner, 20);
    }
    if (!nodesCard_->visible()) return y;
    y = row(x, y, w, 330, {{nodesCard_, 1}, {fieldsCard_, 1.35}});
    {
        const int left = nodesCard_->contentX(), cy = nodesCard_->contentY(), inner = nodesCard_->contentW();
        back_->resize(left, cy, 90, 30);
        search_->resize(left + 90 + gap, cy, inner - 90 - gap, 30);
        path_->resize(left, cy + 35, inner, 20);
        nodes_->resize(left, cy + 60, inner, nodesCard_->contentH() - 60);
    }
    {
        const int left = fieldsCard_->contentX(), cy = fieldsCard_->contentY(), inner = fieldsCard_->contentW(), bottom = cy + fieldsCard_->contentH() - 30;
        hint_->resize(left, cy - 4, inner, 20);
        const int choice = alarm_->visible() ? 30 + gap : 0;  // riga in piu' per scegliere l'allarme
        fields_->resize(left, cy + 20, inner, bottom - choice - gap - cy - 20);
        alarm_->resize(left, bottom - 30 - gap, inner, 30);
        const int buttons = 140;
        node_->resize(left, bottom, inner - 2 * (buttons + gap), 30);
        clear_->resize(left + inner - 2 * buttons - gap, bottom, buttons, 30);
        addAlarm_->resize(left + inner - buttons, bottom, buttons, 30);
    }
    y = row(x, y, w, 126, {{codesCard_, 1}});
    const int left = codesCard_->contentX(), cy = codesCard_->contentY(), inner = codesCard_->contentW(), each = (inner - (kStatusCount - 1) * gap) / kStatusCount;
    for (int i = 0; i < kStatusCount; ++i) {
        codeLabels_[static_cast<std::size_t>(i)]->resize(left + i * (each + gap), cy - 4, each, 20);
        codes_[static_cast<std::size_t>(i)]->resize(left + i * (each + gap), cy + 18, each, 30);
    }
    codesHint_->resize(left, cy + 54, inner, 20);
    return y;
}

}  // namespace im::dashboard

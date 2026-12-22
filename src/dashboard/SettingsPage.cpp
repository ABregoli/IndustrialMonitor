#include <FL/fl_ask.H>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/Path.h"
#include "core/Time.h"
#include "dashboard/Pages.h"

namespace im::dashboard {
using ui::Theme;

SettingsPage::SettingsPage(UiContext& ctx) : Page(ctx) {
    add(modeCard_ = new ui::CustomCard(0, 0, 100, 100, "Modalità di funzionamento"));
    modeCard_->add(simulation_ = new ui::CustomButton(0, 0, 10, 32, "SIMULATION", [this] { switchMode(RunMode::Simulation); }, ui::CustomButton::Kind::Toggle));
    modeCard_->add(live_ = new ui::CustomButton(0, 0, 10, 32, "LIVE", [this] { switchMode(RunMode::Live); }, ui::CustomButton::Kind::Toggle));
    modeCard_->add(modeText_ = new ui::Label);

    add(simulationCard_ = new ui::CustomCard(0, 0, 100, 100, "Simulatore"));
    simulationCard_->add(scenarioLabel_ = new ui::Label("Scenario"));
    simulationCard_->add(scenario_ = new ui::CustomChoice(0, 0, 10, 30, [](int) {}));
    struct Spec { const char* label; double min, max; int decimals; };
    static constexpr std::array<Spec, 7> specs{{{"Numero macchine", 1, 200, 0}, {"Frequenza aggiornamento (ms)", 50, 10000, 0}, {"Velocità produttiva (x)", 0.05, 5, 2}, {"Tempo ciclo (x)", 0.05, 20, 2},
                                                {"Frequenza allarmi (x)", 0, 100, 2}, {"Durata fermi (x)", 0.05, 100, 2}, {"Percentuale scarti (x)", 0, 100, 2}}};
    const auto make = [](Field& f, ui::CustomCard* card, const char* label, double min, double max, int decimals) {
        f.min = min; f.max = max; f.decimals = decimals;
        card->add(f.label = new ui::Label(label));
        card->add(f.input = new ui::CustomInput(0, 0, 10, 30, "", {}));
    };
    for (std::size_t i = 0; i < specs.size(); ++i) make(sim_[i], simulationCard_, specs[i].label, specs[i].min, specs[i].max, specs[i].decimals);
    simulationCard_->add(applySim_ = new ui::CustomButton(0, 0, 10, 32, "Applica", [this] { applySimulation(); }, ui::CustomButton::Kind::Primary));

    add(thresholdCard_ = new ui::CustomCard(0, 0, 100, 100, "Soglie degli indicatori"));
    make(thresholds_[0], thresholdCard_, "Verde da (%)", 1, 100, 1);
    make(thresholds_[1], thresholdCard_, "Giallo da (%)", 0, 100, 1);
    thresholdCard_->add(applyThresholds_ = new ui::CustomButton(0, 0, 10, 32, "Applica", [this] { applyThresholds(); }, ui::CustomButton::Kind::Primary));

    add(databaseCard_ = new ui::CustomCard(0, 0, 100, 100, "Database"));
    databaseCard_->add(databaseText_ = new ui::Label);
    databaseCard_->add(backup_ = new ui::CustomButton(0, 0, 10, 32, "Crea backup", [this] {
        const std::string name = "backup_" + timeutil::format(timeutil::now(), "%Y%m%d_%H%M%S") + ".db";
        ctx_.app.backupDatabase(pathToUtf8(pathFromUtf8(ctx_.app.exportDirectory()) / pathFromUtf8(name)), [this](const std::string& path, const std::string& error) {
            ctx_.notify(error.empty() ? "Backup salvato in " + path : "Backup non riuscito: " + error, !error.empty());
        });
    }));

    add(networkCard_ = new ui::CustomCard(0, 0, 100, 100, "Collegamento di questo PC"));
    networkCard_->add(standalone_ = new ui::CustomButton(0, 0, 10, 32, "Autonomo", [this] { saveNetwork(false); }, ui::CustomButton::Kind::Toggle));
    networkCard_->add(client_ = new ui::CustomButton(0, 0, 10, 32, "Client", [this] { saveNetwork(true); }, ui::CustomButton::Kind::Toggle));
    networkCard_->add(server_ = new ui::CustomInput(0, 0, 10, 30, "Nome o indirizzo del server", {}));
    networkCard_->add(port_ = new ui::CustomInput(0, 0, 10, 30, "Porta", {}));
    networkCard_->add(networkText_ = new ui::Label("Autonomo: legge i PLC e conserva dati e utenti su questo PC. Client: riceve tutto dal server indicato.\nLa scelta vale dal prossimo avvio del programma."));
}

void SettingsPage::load() {
    const auto c = ctx_.app.config();
    std::vector<std::pair<int, std::string>> items;
    int selected = 0;
    for (std::size_t i = 0; i < c->scenarios.size(); ++i) {
        items.push_back({static_cast<int>(i), c->scenarios[i].name});
        if (c->scenarios[i].id == c->simulation.scenario) selected = static_cast<int>(i);
    }
    scenario_->setItems(std::move(items));
    scenario_->select(selected);
    const auto& s = c->simulation;
    const auto put = [](Field& f, double v) { f.input->value(ui::number(v, f.decimals).c_str()); f.input->setInvalid(false); };
    const std::array<double, 7> values{static_cast<double>(s.machineCount), static_cast<double>(s.updateIntervalMs), s.speedMultiplier, s.cycleTimeMultiplier,
                                       s.alarmRateMultiplier, s.stopDurationMultiplier, s.scrapRateMultiplier};
    for (std::size_t i = 0; i < values.size(); ++i) put(sim_[i], values[i]);
    put(thresholds_[0], c->thresholdGood * 100);
    put(thresholds_[1], c->thresholdWarning * 100);
    simulation_->setOn(c->mode == RunMode::Simulation);
    live_->setOn(c->mode == RunMode::Live);
    modeText_->set(c->mode == RunMode::Simulation ? "Dati generati dal simulatore integrato, salvati in simulation.db."
                                                  : "Dati letti dai PLC via " + c->liveSourceName() + " secondo machines.json, salvati in live.db.");
    databaseText_->set(ctx_.app.databasePath(c->mode) + "\nConservazione dei dati: " + std::to_string(c->retentionDays) + " giorni");
    if (!networkEdited_) {
        standalone_->setOn(!c->network.client);
        client_->setOn(c->network.client);
        server_->value(c->network.server.c_str());
        port_->value(std::to_string(c->network.port).c_str());
    }
    const bool allowed = ctx_.user.can(Permission::Configure);
    for (Fl_Widget* o : std::initializer_list<Fl_Widget*>{simulation_, live_, applySim_, applyThresholds_, backup_, standalone_, client_, server_, port_, scenario_}) allowed ? o->activate() : o->deactivate();
    for (auto& f : sim_) allowed ? f.input->activate() : f.input->deactivate();
    for (auto& f : thresholds_) allowed ? f.input->activate() : f.input->deactivate();
    if (!allowed) modeText_->set("Sola consultazione: le impostazioni si modificano con il ruolo Manutentore o Amministratore.");
}

void SettingsPage::saveNetwork(bool client) {
    const auto c = ctx_.app.config();
    NetworkSettings n = c->network;
    n.client = client;
    n.server = server_->value();
    n.port = std::atoi(port_->value());
    try {
        saveNetworkSettings(c->directory, n);
        networkEdited_ = true;
        standalone_->setOn(!client);
        client_->setOn(client);
        ctx_.notify("Collegamento salvato: riavviare il programma per applicarlo", false);
    } catch (const std::exception& e) {
        ctx_.notify(e.what(), true);
    }
}

void SettingsPage::onSnapshot(const PlantSnapshot& s) {
    // Ricarica quando il cambio di modalita' e' effettivo, senza toccare i campi in modifica.
    if ((s.mode == RunMode::Live) != live_->isOn()) load();
}

bool SettingsPage::read(Field& f, double& out) {
    std::string s = f.input->value();
    s.erase(std::remove(s.begin(), s.end(), '.'), s.end());  // separatore delle migliaia
    std::replace(s.begin(), s.end(), ',', '.');
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    const bool ok = end != s.c_str() && *end == '\0' && std::isfinite(out) && out >= f.min && out <= f.max;
    f.input->setInvalid(!ok);
    return ok;
}

void SettingsPage::applySimulation() {
    std::array<double, 7> v{};
    bool ok = true;
    for (std::size_t i = 0; i < sim_.size(); ++i) ok = read(sim_[i], v[i]) && ok;
    if (!ok) { ctx_.notify("Valori non validi: i campi in rosso sono fuori intervallo", true); return; }
    const auto c = ctx_.app.config();
    SimulationSettings s = c->simulation;
    s.scenario = c->scenarios[static_cast<std::size_t>(scenario_->selected())].id;
    s.machineCount = static_cast<int>(v[0]);
    s.updateIntervalMs = static_cast<int>(v[1]);
    s.speedMultiplier = v[2];
    s.cycleTimeMultiplier = v[3];
    s.alarmRateMultiplier = v[4];
    s.stopDurationMultiplier = v[5];
    s.scrapRateMultiplier = v[6];
    ctx_.app.setSimulation(s);
    ctx_.notify("Parametri del simulatore applicati", false);
}

void SettingsPage::applyThresholds() {
    double good = 0, warning = 0;
    bool ok = read(thresholds_[0], good);
    ok = read(thresholds_[1], warning) && ok;
    if (ok && warning > good) { thresholds_[1].input->setInvalid(true); ok = false; }
    if (!ok) { ctx_.notify("Soglie non valide: il giallo deve essere inferiore al verde", true); return; }
    ctx_.app.setThresholds(good / 100, warning / 100);
    ctx_.notify("Soglie aggiornate", false);
}

void SettingsPage::switchMode(RunMode mode) {
    if (ctx_.app.config()->mode == mode) return;
    if (mode == RunMode::Live && fl_choice("Passare alla modalità LIVE?\nL'applicazione si collegherà ai PLC configurati in machines.json.", "Annulla", "Passa a LIVE", nullptr) != 1) return;
    ctx_.app.setMode(mode);
    ctx_.notify("Cambio modalità in corso...", false);
}

int SettingsPage::layoutContent(int x, int y, int w, int) {
    const int width = std::min(w, 1100);
    y = row(x, y, width, 120, {{modeCard_, 1}});
    simulation_->resize(modeCard_->contentX(), modeCard_->contentY(), 130, 32);
    live_->resize(modeCard_->contentX() + 138, modeCard_->contentY(), 130, 32);
    modeText_->resize(modeCard_->contentX(), modeCard_->contentY() + 40, modeCard_->contentW(), 22);

    y = row(x, y, width, 236, {{simulationCard_, 1}});
    const int column = simulationCard_->contentW() / 2, left = simulationCard_->contentX();
    const auto place = [&](ui::Label* label, Fl_Widget* input, int index) {
        const int cx = left + (index % 2) * column, cy = simulationCard_->contentY() + (index / 2) * 36;
        label->resize(cx, cy + 5, 210, 20);
        input->resize(cx + 214, cy, std::min(200, column - 230), 30);
    };
    place(scenarioLabel_, scenario_, 0);
    for (std::size_t i = 0; i < sim_.size(); ++i) place(sim_[i].label, sim_[i].input, static_cast<int>(i) + 1);
    applySim_->resize(left, simulationCard_->contentY() + 148, 120, 32);

    y = row(x, y, width, 150, {{thresholdCard_, 1}, {databaseCard_, 1.4}});
    for (int i = 0; i < 2; ++i) {
        auto& f = thresholds_[static_cast<std::size_t>(i)];
        f.label->resize(thresholdCard_->contentX(), thresholdCard_->contentY() + i * 34 + 5, 110, 20);
        f.input->resize(thresholdCard_->contentX() + 116, thresholdCard_->contentY() + i * 34, 80, 30);
    }
    applyThresholds_->resize(thresholdCard_->contentX() + 214, thresholdCard_->contentY(), 110, 32);
    databaseText_->resize(databaseCard_->contentX(), databaseCard_->contentY(), databaseCard_->contentW(), 44);
    backup_->resize(databaseCard_->contentX(), databaseCard_->contentY() + 54, 130, 32);

    y = row(x, y, width, 130, {{networkCard_, 1}});
    const int nx = networkCard_->contentX(), ny = networkCard_->contentY();
    server_->resize(nx, ny + 1, 260, 30);
    port_->resize(nx + 268, ny + 1, 80, 30);
    standalone_->resize(nx + 364, ny, 120, 32);
    client_->resize(nx + 492, ny, 120, 32);
    networkText_->resize(nx, ny + 38, networkCard_->contentW(), 40);
    return y;
}

}  // namespace im::dashboard

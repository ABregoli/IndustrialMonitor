#include "core/Application.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "communication/CompositeDataProvider.h"
#include "communication/ModbusDataProvider.h"
#include "core/Path.h"
#include "core/Time.h"
#include "logging/Log.h"

namespace im {

Application::Application(AppConfig config, std::string baseDirectory, IUiDispatcher& ui, LiveProviderFactory liveFactory)
    : baseDirectory_(std::move(baseDirectory)), ui_(ui), liveFactory_(std::move(liveFactory)), base_(std::move(config)) {
    rebuildActive();
}

void Application::rebuildActive() {
    auto next = std::make_shared<AppConfig>(base_);
    if (base_.mode == RunMode::Simulation) next->machines = base_.simulatedMachines();
    next->operators.insert(next->operators.end(), users_.begin(), users_.end());
    active_ = std::move(next);
}

void Application::setUsers(std::vector<OperatorConfig> users) {
    {
        std::lock_guard lock(configMutex_);
        users_ = std::move(users);
        rebuildActive();
    }
    // Nel database servono per cercare e ordinare il registro per nome.
    lifecycle_.submit([this] {
        if (writer_) writer_->run([c = config()](Database&, Repository& repo) { repo.syncConfiguration(*c, c->machines); });
    }, "users");
}

void Application::lockData(const std::string& path) {
    const HANDLE h = CreateFileW((pathFromUtf8(path).wstring() + L".lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_SHARING_VIOLATION) throw std::runtime_error("i dati sono già in uso da un altro Industrial Monitor (server o applicazione) su questo PC");
        throw std::runtime_error("cartella dei dati non scrivibile");
    }
    dataLock_ = std::shared_ptr<void>(h, CloseHandle);
}

Application::~Application() { stop(); }

void Application::start() { lifecycle_.submit([this] { startPipeline(); }); }

void Application::stop() {
    if (stopped_) return;
    stopped_ = true;
    abort_ = true;
    ready_ = false;
    lifecycle_.stop(false);
    explorer_.stop();
    stopPipeline();
    statistics_.stop(false);
    read_ = {};
    log::info("app", "arresto completato");
}

std::shared_ptr<const AppConfig> Application::config() const {
    std::lock_guard lock(configMutex_);
    return active_;
}

void Application::updateBase(const std::function<void(AppConfig&)>& change) {
    std::lock_guard lock(configMutex_);
    change(base_);
    rebuildActive();
    try {
        saveUserSettings(base_);
    } catch (const std::exception& e) {
        log::error("config", "salvataggio impostazioni non riuscito errore={}", e.what());
    }
}

const ScenarioConfig& Application::scenarioOf(const AppConfig& c) {
    static const ScenarioConfig neutral{"normal", "Produzione normale"};
    const auto it = std::find_if(c.scenarios.begin(), c.scenarios.end(), [&](const auto& s) { return s.id == c.simulation.scenario; });
    return it == c.scenarios.end() ? neutral : *it;
}

std::string Application::databasePath(RunMode mode) const {
    // File distinti: dati simulati e dati reali non si mescolano mai.
    const auto dir = pathFromUtf8(baseDirectory_) / pathFromUtf8(config()->dataPath);
    return pathToUtf8(dir / (mode == RunMode::Simulation ? "simulation.db" : "live.db"));
}

std::string Application::exportDirectory() const {
    const auto dir = pathFromUtf8(baseDirectory_) / pathFromUtf8(config()->exportPath);
    std::filesystem::create_directories(dir);
    return pathToUtf8(dir);
}

void Application::status(const std::string& message, bool ready) {
    ui_.post([this, message, ready] { if (onStatus) onStatus(message, ready); });
}

// ---- Ciclo di vita ---------------------------------------------------------

std::unique_ptr<IDataProvider> Application::createProvider(const AppConfig& c) {
    if (c.mode == RunMode::Simulation) {
        auto p = std::make_unique<SimulatorDataProvider>(engine_, c.simulation.updateIntervalMs);
        simulator_ = p.get();
        return p;
    }
    if (liveFactory_) return liveFactory_(c);
    return createLiveProvider(c);
}

std::unique_ptr<IDataProvider> Application::createLiveProvider(const AppConfig& c) const {
    const auto using_ = [&](std::string_view protocol) {
        std::vector<MachineConfig> out;
        for (const auto& m : c.machines) if (c.protocolOf(m) == protocol) out.push_back(m);
        return out;
    };
    std::vector<std::unique_ptr<IDataProvider>> providers;
    if (auto machines = using_("modbus_tcp"); !machines.empty()) providers.push_back(std::make_unique<ModbusDataProvider>(std::move(machines), c.liveTimeoutMs));
    for (const auto& p : kPlcProtocols)
        if (const auto machines = using_(p.id); !machines.empty())
            providers.push_back(std::make_unique<PlcDataProvider>(p, machines, [&](const std::string& url) { return createPlcClient(url, [&] { return opcUaOptions(c); }, c.liveTimeoutMs); }));
    if (providers.size() == 1) return std::move(providers.front());
    return std::make_unique<CompositeDataProvider>(std::move(providers));
}

OpcUaClient::Options Application::opcUaOptions(const AppConfig& c) const {
    OpcUaClient::Options o;
    o.timeoutMs = c.liveTimeoutMs;
    o.securityMode = c.opcua.securityMode;
    o.securityPolicy = c.opcua.securityPolicy;
    o.pkiDirectory = pathToUtf8(pathFromUtf8(baseDirectory_) / pathFromUtf8(c.opcua.pkiPath));
    o.username = c.opcua.username;
    if (!o.username.empty()) {
        char* password = nullptr;
        std::size_t size = 0;
        if (_dupenv_s(&password, &size, c.opcua.passwordVariable.c_str()) != 0 || !password)
            throw std::runtime_error("OPC UA: password assente, impostare la variabile d'ambiente " + c.opcua.passwordVariable);
        o.password = password;
        std::free(password);
    }
    return o;
}

void Application::startPipeline() {
    const auto cfg = config();
    const AppConfig& c = *cfg;
    try {
        status("Apertura database...", false);
        const std::string path = databasePath(c.mode);
        std::filesystem::create_directories(pathFromUtf8(path).parent_path());
        lockData(path);
        auto db = std::make_unique<Database>(path, Database::Access::ReadWrite);
        if (const auto check = db->integrityCheck(); check != "ok") throw std::runtime_error("database danneggiato: " + check);
        migrate(*db);

        const TimeMs now = timeutil::now();
        {
            Repository repo(*db);
            repo.syncConfiguration(c, c.machines);
            repo.closeDangling();
            repo.purgeBefore(now - c.retentionDays * timeutil::kDay);
            const TimeMs last = std::min(repo.lastRecordedTime(), now);

            TimeMs from = now;
            if (c.mode == RunMode::Simulation) {
                from = std::max(last, now - c.simulation.historyDays * timeutil::kDay);
                std::vector<int> operators;
                {
                    // Gli allarmi simulati non vanno attribuiti agli utenti veri.
                    std::lock_guard lock(configMutex_);
                    for (const auto& o : base_.operators) operators.push_back(o.id);
                }
                // Il seme cambia con il punto di ripresa, altrimenti ogni riavvio ripeterebbe la stessa sequenza.
                engine_ = std::make_shared<SimulationEngine>(c.machines, c.alarms, operators,
                                                             c.simulation.seed + static_cast<std::uint64_t>(last / 1000));
                engine_->configure(c.simulation, scenarioOf(c));
            }

            RecordSinks sinks;
            sinks.production = [this, &repo](const ProductionRecord& r) { writer_ ? writer_->write(r) : repo.insertProduction(r); };
            sinks.state = [this, &repo](const StateRecord& r) { writer_ ? writer_->write(r) : repo.upsertState(r); };
            sinks.alarm = [this, &repo](const AlarmEvent& e) { writer_ ? writer_->write(e) : repo.upsertAlarm(e); };
            processor_ = std::make_unique<DataProcessor>(c, c.historyIntervalSec, repo.maxStateId() + 1, repo.maxAlarmId() + 1, sinks);

            // Riprende i totali del turno in corso gia' presenti nel database.
            const ShiftInstance shift = processor_->calendar().resolve(from);
            std::map<int, OeeSums> sums;
            for (const auto& g : repo.groupedSums(shift.start, from, timeutil::kDay, 0, false)) sums[g.machineId] += g.sums;
            for (const auto& [id, s] : sums) processor_->production().restoreShift(id, shift, s);

            if (now - from > timeutil::kMinute) generateHistory(repo, *db, from, now);
            processor_->production().setIntervalSec(c.liveIntervalSec);
            if (abort_) return;
        }
        writer_ = std::make_unique<DatabaseWorker>(std::move(db), c.commitIntervalMs);
        queue_ = std::make_unique<ThreadSafeQueue<AcquisitionSnapshot>>(600);
        processing_ = std::thread([this] { processingLoop(); });
        AcquisitionService::Options options{c.pollIntervalMs, c.reconnectMinMs, c.reconnectMaxMs};
        acquisition_ = std::make_unique<AcquisitionService>(createProvider(c), options, [q = queue_.get()](AcquisitionSnapshot s) { q->push(std::move(s)); });
        ready_ = true;
        log::info("app", "pipeline avviata modalita={} macchine={}", toString(c.mode), c.machines.size());
        status("", true);
    } catch (const std::exception& e) {
        log::error("app", "avvio pipeline non riuscito errore={}", e.what());
        status(std::string("Errore: ") + e.what(), false);
    }
}

void Application::generateHistory(Repository&, Database& db, TimeMs from, TimeMs to) {
    constexpr TimeMs step = 10 * timeutil::kSecond;
    log::info("simulator", "generazione storico da={} a={}", timeutil::format(from), timeutil::format(to));
    TimeMs t = from;
    while (t + step <= to && !abort_) {
        const TimeMs chunkEnd = std::min(to, t + timeutil::kDay);
        const int percent = static_cast<int>((t - from) * 100 / std::max<TimeMs>(1, to - from));
        status("Generazione dello storico simulato... " + std::to_string(percent) + "%", false);
        db.transaction([&] {
            for (; t + step <= chunkEnd; t += step) {
                engine_->step(t + step, static_cast<double>(step) / 1000.0);
                processor_->process(engine_->snapshot(t + step));
            }
            processor_->production().flushAll();
        });
        if (chunkEnd == to) break;
    }
}

void Application::stopPipeline() {
    ready_ = false;
    if (acquisition_) acquisition_->stop();
    acquisition_.reset();
    simulator_ = nullptr;
    if (queue_) queue_->close();
    if (processing_.joinable()) processing_.join();
    queue_.reset();
    if (processor_ && writer_) processor_->finish();
    if (writer_) writer_->stop();
    processor_.reset();
    writer_.reset();
    engine_.reset();
    dataLock_.reset();
}

void Application::processingLoop() {
    const RunMode mode = config()->mode;
    const std::string source = mode == RunMode::Simulation ? "Simulatore" : config()->liveSourceName();
    while (auto snapshot = queue_->pop()) {
        try {
            processor_->process(*snapshot);
            // Se c'e' arretrato si pubblica solo l'ultimo stato.
            if (queue_->size() == 0) publish(processor_->plantSnapshot(mode, source));
        } catch (const std::exception& e) {
            log::error("processing", "campione scartato errore={}", e.what());
        }
    }
}

void Application::publish(PlantSnapshotPtr snapshot) {
    {
        std::lock_guard lock(publishMutex_);
        latest_ = std::move(snapshot);
        if (publishPending_) return;
        publishPending_ = true;
    }
    ui_.post([this] {
        PlantSnapshotPtr s;
        {
            std::lock_guard lock(publishMutex_);
            s = latest_;
            publishPending_ = false;
        }
        if (onSnapshot && s) onSnapshot(s);
    });
}

// ---- Comandi ---------------------------------------------------------------

void Application::setMode(RunMode mode) {
    lifecycle_.submit([this, mode] {
        if (config()->mode == mode) return;
        stopPipeline();
        updateBase([&](AppConfig& c) { c.mode = mode; });
        startPipeline();
    });
}

void Application::setSimulation(const SimulationSettings& settings) {
    lifecycle_.submit([this, settings] {
        const bool restart = settings.machineCount != config()->simulation.machineCount && config()->mode == RunMode::Simulation;
        if (restart) stopPipeline();
        updateBase([&](AppConfig& c) { c.simulation = settings; });
        if (restart) startPipeline();
        else if (simulator_) simulator_->configure(settings, scenarioOf(*config()));
        log::info("simulator", "parametri aggiornati scenario={} macchine={}", settings.scenario, settings.machineCount);
    });
}

void Application::setThresholds(double good, double warning) {
    updateBase([&](AppConfig& c) { c.thresholdGood = good; c.thresholdWarning = std::min(warning, good); });
}

void Application::acknowledgeAlarm(std::int64_t id, int operatorId) {
    lifecycle_.submit([this, id, operatorId] {
        if (!processor_ || !writer_) return;
        const bool ok = processor_->alarms().acknowledge(id, operatorId, timeutil::now());
        log::info("alarms", "riconoscimento id={} operatore={} esito={}", id, operatorId, ok);
    });
}

Repository& Application::reader() {
    const std::string path = databasePath(config()->mode);
    if (!read_.repo || read_.path != path) {
        read_.repo.reset();
        read_.db = std::make_unique<Database>(path, Database::Access::ReadOnly);
        read_.repo = std::make_unique<Repository>(*read_.db);
        read_.path = path;
    }
    return *read_.repo;
}

void Application::requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) {
    requestAnalyticsFor("analytics", filter, std::move(done));
}

void Application::requestAnalyticsFor(const std::string& key, const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) {
    if (!ready_) return;
    statistics_.submit([this, filter, done = std::move(done)] {
        if (!ready_) return;
        const auto c = config();
        const ShiftCalendar calendar(c->shifts);
        auto result = std::make_shared<const AnalyticsResult>(analytics::compute(reader(), *c, calendar, filter, timeutil::now()));
        log::debug("statistics", "analisi completata ms={:.1f} punti={} allarmi={}", result->computeMs, result->trend.size(), result->alarmEvents.size());
        ui_.post([done, result] { done(result); });
    }, key);
}

void Application::requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done) {
    requestAlarmPageFor("alarm-page", query, std::move(done));
}

void Application::requestAlarmPageFor(const std::string& key, const AlarmQuery& query, std::function<void(AlarmPage)> done) {
    if (!ready_) return;
    statistics_.submit([this, query, done = std::move(done)] {
        if (!ready_) return;
        auto page = std::make_shared<AlarmPage>(reader().alarmPage(query, timeutil::now()));
        ui_.post([done, page] { done(std::move(*page)); });
    }, key);
}

void Application::requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done) {
    if (!ready_) { done(path, "Il sistema non è ancora pronto"); return; }
    statistics_.submit([this, type, filter, pdf, path, done = std::move(done)] {
        std::string error;
        try {
            const auto c = config();
            const ShiftCalendar calendar(c->shifts);
            const auto data = analytics::compute(reader(), *c, calendar, filter, timeutil::now());
            const auto doc = report::build(type, reader(), *c, data);
            if (pdf) report::savePdf(doc, path); else report::saveCsv(doc, c->csv, path);
            log::info("export", "report creato tipo={} file={}", report::fileStem(type), path);
        } catch (const std::exception& e) {
            error = e.what();
            log::error("export", "report non creato errore={}", error);
        }
        ui_.post([done, path, error] { done(path, error); });
    });
}

void Application::backupDatabase(const std::string& path, FileCallback done) {
    lifecycle_.submit([this, path, done = std::move(done)] {
        if (!writer_) { ui_.post([done, path] { done(path, "Database non disponibile"); }); return; }
        writer_->run([this, path, done](Database& db, Repository&) {
            std::string error;
            try {
                db.backupTo(path);
                log::info("database", "backup completato file={}", path);
            } catch (const std::exception& e) {
                error = e.what();
                log::error("database", "backup non riuscito errore={}", error);
            }
            ui_.post([done, path, error] { done(path, error); });
        });
    });
}

// ---- Variabili dei PLC --------------------------------------------------------

void Application::requestMappings(MappingsCallback done) {
    std::vector<MachineMapping> out;
    {
        std::lock_guard lock(configMutex_);
        for (const auto& m : base_.machines) out.push_back({m, m.id, m.code + " " + m.name, base_.protocolOf(m)});
    }
    ui_.post([done = std::move(done), out = std::move(out)] { done(out, ""); });
}

void Application::browsePlc(const std::string& endpoint, const std::string& parent, NodesCallback done) {
    explorer_.browse(endpoint, parent, [this, done = std::move(done)](std::vector<PlcClient::Node> nodes, const std::string& error) {
        ui_.post([done, nodes = std::move(nodes), error] { done(nodes, error); });
    });
}

void Application::readPlc(const std::string& endpoint, const std::vector<std::string>& nodes, ValuesCallback done) {
    explorer_.read(endpoint, nodes, [this, done = std::move(done)](std::vector<PlcClient::Value> values, const std::string& error) {
        ui_.post([done, values = std::move(values), error] { done(values, error); });
    });
}

void Application::saveMapping(int machineId, const PlcMapping& mapping, std::function<void(const std::string&)> done) {
    lifecycle_.submit([this, machineId, mapping, done = std::move(done)] {
        std::string error = PlcDataProvider::validate(mapping);
        if (error.empty()) {
            try {
                savePlcMapping(config()->directory, machineId, mapping);
            } catch (const std::exception& e) {
                error = e.what();
            }
        }
        if (error.empty()) {
            log::info("plc", "mappatura salvata macchina={} indirizzo={} variabili={}", machineId, mapping.endpointUrl, PlcDataProvider::nodes(mapping).size());
            const bool live = config()->mode == RunMode::Live;
            if (live) stopPipeline();
            updateBase([&](AppConfig& c) {
                ++setupRevision_;
                for (auto& m : c.machines) if (m.id == machineId) {
                    const auto& protocol = kPlcProtocols.at(static_cast<std::size_t>(plcProtocolOfUrl(mapping.endpointUrl)));
                    m.protocol = protocol.id;
                    m.*protocol.mapping = mapping;
                }
            });
            if (live) startPipeline();
        } else {
            log::warn("plc", "mappatura non salvata macchina={} errore={}", machineId, error);
        }
        ui_.post([done, error] { done(error); });
    });
}

// ---- Dati dello stabilimento -----------------------------------------------------

void Application::requestSetup(std::function<void(PlantSetup, const std::string&)> done) {
    PlantSetup s;
    {
        std::lock_guard lock(configMutex_);
        s = setupOf(base_);
        s.revision = setupRevision_;
    }
    ui_.post([done = std::move(done), s = std::move(s)] { done(s, ""); });
}

void Application::saveSetup(const PlantSetup& setup, std::function<void(const std::string&)> done) {
    lifecycle_.submit([this, setup, done = std::move(done)] {
        std::string error;
        try {
            std::lock_guard lock(configMutex_);
            if (setup.revision != setupRevision_) throw std::runtime_error("nel frattempo la configurazione è cambiata, i dati mostrati sono stati aggiornati: ripetere la modifica");
            for (const auto& [m, mapped] : setup.machines) {
                const int protocol = plcProtocolIndex(m.protocol);
                if (protocol < 0) continue;  // registri fissi; un nome sconosciuto viene rifiutato piu' avanti
                // Senza variabili valide la modalita' LIVE non partirebbe per nessuna macchina.
                const auto* known = base_.machine(m.id);
                if (known && base_.protocolOf(*known) == m.protocol) continue;
                if (!known || !PlcDataProvider::validate(known->*kPlcProtocols[static_cast<std::size_t>(protocol)].mapping).empty())
                    throw std::runtime_error(m.code + ": collegare prima le variabili dalla pagina Variabili PLC");
            }
            base_ = im::saveSetup(base_, setup);
            ++setupRevision_;
            rebuildActive();
        } catch (const std::exception& e) {
            error = e.what();
        }
        if (!error.empty()) {
            log::warn("config", "stabilimento non salvato errore={}", error);
            ui_.post([done, error] { done(error); });
            return;
        }
        log::info("config", "stabilimento salvato macchine={} linee={}", setup.machines.size(), setup.lines.size());
        stopPipeline();
        ui_.post([done] { done(""); });
        startPipeline();
    });
}

}  // namespace im

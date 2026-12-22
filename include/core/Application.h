#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "analytics/Analytics.h"
#include "communication/AcquisitionService.h"
#include "communication/OpcUaDataProvider.h"
#include "communication/PlcExplorer.h"
#include "core/Config.h"
#include "core/DataProcessor.h"
#include "core/IUiDispatcher.h"
#include "core/PlantService.h"
#include "core/TaskWorker.h"
#include "core/Time.h"
#include "database/DatabaseWorker.h"
#include "export/ReportGenerator.h"
#include "simulator/SimulatorDataProvider.h"

namespace im {

// Radice di composizione: possiede servizi e thread e ne governa il ciclo di vita.
// I metodi pubblici sono non bloccanti e richiamabili dal thread GUI; tutte le
// callback vengono eseguite nel thread GUI tramite IUiDispatcher.
class Application : public PlantService {
public:
    // Consente di sostituire la sorgente LIVE (altri protocolli, test) senza toccare il resto.
    using LiveProviderFactory = std::function<std::unique_ptr<IDataProvider>(const AppConfig&)>;

    Application(AppConfig config, std::string baseDirectory, IUiDispatcher& ui, LiveProviderFactory liveFactory = {});
    ~Application() override;

    void start() override;
    void stop() override;  // bloccante: scarica i dati in coda e termina i thread

    // Configurazione attiva; `machines` contiene le macchine della modalita' corrente.
    std::shared_ptr<const AppConfig> config() const override;
    bool ready() const override { return ready_; }

    // Utenti che possono riconoscere gli allarmi, in aggiunta agli operatori di application.json.
    void setUsers(std::vector<OperatorConfig> users);

    void setMode(RunMode mode) override;
    void setSimulation(const SimulationSettings& settings) override;
    void setThresholds(double good, double warning) override;
    void acknowledgeAlarm(std::int64_t id, int operatorId) override;

    void requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) override;
    // Come requestAnalytics, ma una richiesta non sostituisce quella in attesa: ogni client riceve la propria.
    // done viene distrutta senza essere chiamata se il sistema si sta riavviando.
    void requestAnalyticsFor(const std::string& key, const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done);
    void requestAlarmPageFor(const std::string& key, const AlarmQuery& query, std::function<void(AlarmPage)> done);
    void requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done) override;
    void requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done) override;
    void backupDatabase(const std::string& path, FileCallback done) override;

    void requestMappings(MappingsCallback done) override;
    void browsePlc(const std::string& endpoint, const std::string& parent, NodesCallback done) override;
    void readPlc(const std::string& endpoint, const std::vector<std::string>& nodes, ValuesCallback done) override;
    void saveMapping(int machineId, const PlcMapping& mapping, std::function<void(const std::string& error)> done) override;

    void requestSetup(std::function<void(PlantSetup, const std::string& error)> done) override;
    void saveSetup(const PlantSetup& setup, std::function<void(const std::string& error)> done) override;

    std::string exportDirectory() const override;
    std::string databasePath(RunMode mode) const override;

private:
    struct ReadSide { std::string path; std::unique_ptr<Database> db; std::unique_ptr<Repository> repo; };

    void startPipeline();
    void stopPipeline();
    void generateHistory(Repository& repo, Database& db, TimeMs from, TimeMs to);
    void processingLoop();
    void publish(PlantSnapshotPtr snapshot);
    void status(const std::string& message, bool ready);
    void rebuildActive();  // con configMutex_ acquisito
    void lockData(const std::string& databasePath);
    void updateBase(const std::function<void(AppConfig&)>& change);
    Repository& reader();
    std::unique_ptr<IDataProvider> createProvider(const AppConfig& c);
    std::unique_ptr<IDataProvider> createLiveProvider(const AppConfig& c) const;
    OpcUaClient::Options opcUaOptions(const AppConfig& c) const;
    static const ScenarioConfig& scenarioOf(const AppConfig& c);

    std::string baseDirectory_;
    IUiDispatcher& ui_;
    LiveProviderFactory liveFactory_;

    mutable std::mutex configMutex_;
    AppConfig base_;                              // come da file
    std::int64_t setupRevision_ = timeutil::now();  // cambia a ogni modifica di macchine e stabilimento
    std::vector<OperatorConfig> users_;
    std::shared_ptr<const AppConfig> active_;     // con le macchine della modalita' corrente

    // Pipeline: modificata solo dal thread `lifecycle_` (o da stop() dopo la sua fine).
    std::shared_ptr<void> dataLock_;  // un solo programma alla volta scrive nel database
    std::unique_ptr<DatabaseWorker> writer_;
    std::unique_ptr<DataProcessor> processor_;
    std::shared_ptr<SimulationEngine> engine_;
    SimulatorDataProvider* simulator_ = nullptr;  // di proprieta' di acquisition_
    std::unique_ptr<ThreadSafeQueue<AcquisitionSnapshot>> queue_;
    std::thread processing_;
    std::unique_ptr<AcquisitionService> acquisition_;

    std::mutex publishMutex_;
    PlantSnapshotPtr latest_;
    bool publishPending_ = false;

    ReadSide read_;  // usato solo dal thread `statistics_`
    std::atomic<bool> ready_{false};
    std::atomic<bool> abort_{false};
    bool stopped_ = false;

    PlcExplorer explorer_{[this](const std::string& endpoint) {
        const auto c = config();
        return createPlcClient(endpoint, [&] { return opcUaOptions(*c); }, c->liveTimeoutMs);
    }};
    TaskWorker statistics_{"statistics"};
    TaskWorker lifecycle_{"lifecycle"};
};

}  // namespace im

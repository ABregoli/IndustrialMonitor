#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "analytics/Analytics.h"
#include "communication/AcquisitionService.h"
#include "core/Config.h"
#include "core/DataProcessor.h"
#include "core/IUiDispatcher.h"
#include "core/TaskWorker.h"
#include "database/DatabaseWorker.h"
#include "export/ReportGenerator.h"
#include "simulator/SimulatorDataProvider.h"

namespace im {

// Radice di composizione: possiede servizi e thread e ne governa il ciclo di vita.
// I metodi pubblici sono non bloccanti e richiamabili dal thread GUI; tutte le
// callback vengono eseguite nel thread GUI tramite IUiDispatcher.
class Application {
public:
    // Consente di sostituire la sorgente LIVE (altri protocolli, test) senza toccare il resto.
    using LiveProviderFactory = std::function<std::unique_ptr<IDataProvider>(const AppConfig&)>;

    Application(AppConfig config, std::string baseDirectory, IUiDispatcher& ui, LiveProviderFactory liveFactory = {});
    ~Application();

    // Da impostare prima di start().
    std::function<void(PlantSnapshotPtr)> onSnapshot;
    std::function<void(const std::string& message, bool ready)> onStatus;

    void start();
    void stop();  // bloccante: scarica i dati in coda e termina i thread

    // Configurazione attiva; `machines` contiene le macchine della modalita' corrente.
    std::shared_ptr<const AppConfig> config() const;
    bool ready() const { return ready_; }

    void setMode(RunMode mode);
    void setSimulation(const SimulationSettings& settings);
    void setThresholds(double good, double warning);
    void acknowledgeAlarm(std::int64_t id, int operatorId);

    void requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done);
    void requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done);
    using FileCallback = std::function<void(const std::string& path, const std::string& error)>;
    void requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done);
    void backupDatabase(const std::string& path, FileCallback done);

    std::string exportDirectory() const;
    std::string databasePath(RunMode mode) const;

private:
    struct ReadSide { std::string path; std::unique_ptr<Database> db; std::unique_ptr<Repository> repo; };

    void startPipeline();
    void stopPipeline();
    void generateHistory(Repository& repo, Database& db, TimeMs from, TimeMs to);
    void processingLoop();
    void publish(PlantSnapshotPtr snapshot);
    void status(const std::string& message, bool ready);
    void updateBase(const std::function<void(AppConfig&)>& change);
    Repository& reader();
    std::unique_ptr<IDataProvider> createProvider(const AppConfig& c);
    std::unique_ptr<IDataProvider> createLiveProvider(const AppConfig& c) const;
    static const ScenarioConfig& scenarioOf(const AppConfig& c);

    std::string baseDirectory_;
    IUiDispatcher& ui_;
    LiveProviderFactory liveFactory_;

    mutable std::mutex configMutex_;
    AppConfig base_;                              // come da file
    std::shared_ptr<const AppConfig> active_;     // con le macchine della modalita' corrente

    // Pipeline: modificata solo dal thread `lifecycle_` (o da stop() dopo la sua fine).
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

    TaskWorker statistics_{"statistics"};
    TaskWorker lifecycle_{"lifecycle"};
};

}  // namespace im

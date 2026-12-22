#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "communication/IDataProvider.h"
#include "simulator/SimulationEngine.h"

namespace im {

// Espone il simulatore come una sorgente dati qualsiasi. La simulazione avanza
// in un proprio thread, l'acquisizione ne legge solo l'ultima fotografia.
class SimulatorDataProvider : public IDataProvider {
public:
    SimulatorDataProvider(std::shared_ptr<SimulationEngine> engine, int updateIntervalMs);
    ~SimulatorDataProvider() override;

    RunMode mode() const override { return RunMode::Simulation; }
    std::string name() const override { return "Simulatore"; }
    void connect() override;
    void disconnect() override;
    AcquisitionSnapshot read() override;

    // Modifica i parametri a simulazione in corso; chiamabile da qualunque thread.
    void configure(const SimulationSettings& settings, const ScenarioConfig& scenario);

private:
    void loop();

    std::shared_ptr<SimulationEngine> engine_;
    int updateIntervalMs_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
    AcquisitionSnapshot latest_;
    std::thread thread_;
};

}  // namespace im

#pragma once
#include <random>
#include <vector>

#include "core/Config.h"
#include "core/Types.h"

namespace im {

// Modello stocastico dello stabilimento, senza thread ne' orologio proprio:
// avanza solo con step(). A parita' di seme, configurazione e sequenza di passi
// produce sempre gli stessi dati.
class SimulationEngine {
public:
    SimulationEngine(std::vector<MachineConfig> machines, std::vector<AlarmDefinition> catalog,
                     std::vector<int> operatorIds, std::uint64_t seed);

    // Applicabile a caldo.
    void configure(const SimulationSettings& settings, const ScenarioConfig& scenario);

    // Avanza la simulazione fino a `now` (dt secondi dopo il passo precedente).
    void step(TimeMs now, double dt);
    AcquisitionSnapshot snapshot(TimeMs now) const;

private:
    struct ActiveAlarm {
        const AlarmDefinition* def = nullptr;
        double remainingS = 0;
        double ackInS = 0;
        int operatorId = 0;
    };
    struct Machine {
        MachineConfig config;
        std::vector<double> alarmWeights;  // ogni macchina ha i propri guasti tipici
        MachineStatus status = MachineStatus::Running;
        StopReason reason = StopReason::None;
        double remainingS = 0;       // durata residua di fermo/manutenzione/offline
        double drift = 0;            // variazione lenta di velocita'
        double cycleProgress = 0;
        double speedPpm = 0;
        double lastCycleS = 0;
        std::uint64_t good = 0, scrap = 0;
        std::vector<ActiveAlarm> alarms;
    };

    double uniform() { return std::uniform_real_distribution<double>(0.0, 1.0)(rng_); }
    double exponential(double mean);
    bool happens(double meanIntervalS, double dt);
    void stepMachine(Machine& m, double dt, double hourFactor);
    void raiseAlarm(Machine& m, bool stopping, bool consequence = false);
    void produce(Machine& m, double dt, bool degraded);

    std::vector<AlarmDefinition> catalog_;
    std::vector<int> operatorIds_;
    std::vector<Machine> machines_;
    std::mt19937_64 rng_;
    SimulationSettings settings_;
    ScenarioConfig scenario_;
    TimeMs hourFrom_ = 0;
    double hourFactor_ = 1.0;
};

}  // namespace im

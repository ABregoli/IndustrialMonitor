#include "simulator/SimulatorDataProvider.h"

#include <algorithm>

#include "core/Time.h"

namespace im {

SimulatorDataProvider::SimulatorDataProvider(std::shared_ptr<SimulationEngine> engine, int updateIntervalMs)
    : engine_(std::move(engine)), updateIntervalMs_(updateIntervalMs) {}

SimulatorDataProvider::~SimulatorDataProvider() { disconnect(); }

void SimulatorDataProvider::connect() {
    if (thread_.joinable()) return;
    stopping_ = false;
    latest_ = engine_->snapshot(timeutil::now());
    thread_ = std::thread([this] { loop(); });
}

void SimulatorDataProvider::disconnect() {
    { std::lock_guard lock(mutex_); stopping_ = true; }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void SimulatorDataProvider::loop() {
    TimeMs last = timeutil::now();
    std::unique_lock lock(mutex_);
    while (!cv_.wait_for(lock, std::chrono::milliseconds(updateIntervalMs_), [this] { return stopping_; })) {
        const TimeMs now = timeutil::now();
        // Dopo una sospensione del PC la produzione non recupera il tempo perso.
        const double dt = std::clamp(static_cast<double>(now - last) / 1000.0, 0.0, 10.0);
        last = now;
        if (dt <= 0) continue;
        engine_->step(now, dt);
        latest_ = engine_->snapshot(now);
    }
}

void SimulatorDataProvider::configure(const SimulationSettings& settings, const ScenarioConfig& scenario) {
    std::lock_guard lock(mutex_);
    engine_->configure(settings, scenario);
    updateIntervalMs_ = settings.updateIntervalMs;
}

AcquisitionSnapshot SimulatorDataProvider::read() {
    std::lock_guard lock(mutex_);
    AcquisitionSnapshot s = latest_;
    s.ts = timeutil::now();
    return s;
}

}  // namespace im

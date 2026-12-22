#include "simulator/SimulationEngine.h"

#include <algorithm>
#include <cmath>

#include "core/Time.h"

namespace im {

SimulationEngine::SimulationEngine(std::vector<MachineConfig> machines, std::vector<AlarmDefinition> catalog,
                                   std::vector<int> operatorIds, std::uint64_t seed)
    : catalog_(std::move(catalog)), operatorIds_(std::move(operatorIds)), rng_(seed) {
    for (auto& c : machines) {
        Machine m;
        // Pesi dipendenti solo dalla macchina: il profilo dei guasti e' stabile fra un avvio e l'altro.
        std::mt19937 profile(static_cast<unsigned>(c.id) * 7919u);
        for (const auto& a : catalog_) {
            const double u = std::uniform_real_distribution<double>(0.0, 1.0)(profile);
            m.alarmWeights.push_back(a.weight * (0.15 + 2.5 * u * u * u));
        }
        m.drift = (uniform() - 0.5) * 0.04;
        m.lastCycleS = c.oee.idealCycleSec / c.simulation.speedRatio;
        m.config = std::move(c);
        machines_.push_back(std::move(m));
    }
}

void SimulationEngine::configure(const SimulationSettings& settings, const ScenarioConfig& scenario) {
    settings_ = settings;
    scenario_ = scenario;
}

double SimulationEngine::exponential(double mean) {
    return mean > 0 ? -mean * std::log(1.0 - uniform()) : 0.0;
}

bool SimulationEngine::happens(double meanIntervalS, double dt) {
    return uniform() < 1.0 - std::exp(-dt / meanIntervalS);
}

void SimulationEngine::step(TimeMs now, double dt) {
    if (now < hourFrom_ || now >= hourFrom_ + timeutil::kHour) {
        hourFrom_ = now / timeutil::kHour * timeutil::kHour;
        // Piu' anomalie all'avvio dei turni e nel primo pomeriggio, meno di notte.
        static constexpr double profile[24] = {0.7, 0.6, 0.7, 0.6, 0.6, 0.8, 1.9, 1.4, 1.0, 0.9, 0.9, 1.0,
                                               1.0, 1.1, 2.0, 1.7, 1.3, 1.0, 0.9, 0.9, 0.9, 0.9, 1.6, 1.1};
        hourFactor_ = profile[timeutil::toLocal(now).tm_hour];
    }
    for (auto& m : machines_) stepMachine(m, dt, hourFactor_);
}

void SimulationEngine::raiseAlarm(Machine& m, bool stopping, bool consequence) {
    double total = 0;
    const auto eligible = [&](std::size_t i) {
        if (catalog_[i].causesStop != stopping) return false;
        return std::none_of(m.alarms.begin(), m.alarms.end(), [&](const auto& a) { return a.def == &catalog_[i]; });
    };
    for (std::size_t i = 0; i < catalog_.size(); ++i) if (eligible(i)) total += m.alarmWeights[i];
    if (total <= 0) return;
    double pick = uniform() * total;
    const AlarmDefinition* chosen = nullptr;
    for (std::size_t i = 0; i < catalog_.size(); ++i) {
        if (!eligible(i)) continue;
        chosen = &catalog_[i];
        if ((pick -= m.alarmWeights[i]) <= 0) break;
    }
    const bool targeted = scenario_.lineId == 0 || scenario_.lineId == m.config.lineId;
    const double stretch = settings_.stopDurationMultiplier * (targeted ? scenario_.stops : 1.0);
    ActiveAlarm a;
    a.def = chosen;
    a.remainingS = std::max(15.0, chosen->meanDurationSec * (0.3 + exponential(0.7)) * stretch);
    // Una conseguenza non prolunga il fermo.
    if (consequence)
        a.remainingS = std::min(a.remainingS, std::max_element(m.alarms.begin(), m.alarms.end(), [](const auto& x, const auto& y) { return x.remainingS < y.remainingS; })->remainingS);
    a.ackInS = 10.0 + exponential(60.0);
    m.alarms.push_back(a);
    if (chosen->causesStop) {
        m.status = MachineStatus::Alarm;
        m.reason = StopReason::AlarmStop;
        m.remainingS = 0;
    }
}

void SimulationEngine::produce(Machine& m, double dt, bool degraded) {
    const auto& c = m.config;
    const bool targeted = scenario_.lineId == 0 || scenario_.lineId == c.lineId;
    m.drift = std::clamp(m.drift * (1.0 - 0.0005 * dt) + (uniform() - 0.5) * 0.004 * std::sqrt(dt), -0.08, 0.08);
    const double ratio = std::max(0.02, (c.simulation.speedRatio + m.drift) * settings_.speedMultiplier *
                                            (targeted ? scenario_.speed : 1.0) * (degraded ? 0.85 : 1.0));
    const double cycle = c.oee.idealCycleSec * settings_.cycleTimeMultiplier / ratio;
    m.speedPpm = 60.0 / cycle;
    m.lastCycleS = cycle * (1.0 + (uniform() - 0.5) * 0.04);
    m.cycleProgress += dt / cycle;
    const double scrapRate = std::min(1.0, c.simulation.scrapRate * settings_.scrapRateMultiplier *
                                               (targeted ? scenario_.scrap : 1.0) * (degraded ? 2.0 : 1.0));
    while (m.cycleProgress >= 1.0) {
        m.cycleProgress -= 1.0;
        if (uniform() < scrapRate) ++m.scrap; else ++m.good;
    }
}

void SimulationEngine::stepMachine(Machine& m, double dt, double hourFactor) {
    const auto& p = m.config.simulation;
    const bool targeted = scenario_.lineId == 0 || scenario_.lineId == m.config.lineId;
    const double alarmRate = settings_.alarmRateMultiplier * (targeted ? scenario_.alarms : 1.0) * hourFactor;
    const double stops = settings_.stopDurationMultiplier * (targeted ? scenario_.stops : 1.0);

    for (auto& a : m.alarms) {
        a.remainingS -= dt;
        if (a.operatorId == 0 && !operatorIds_.empty() && (a.ackInS -= dt) <= 0)
            a.operatorId = operatorIds_[static_cast<std::size_t>(rng_() % operatorIds_.size())];
    }
    std::erase_if(m.alarms, [](const auto& a) { return a.remainingS <= 0; });
    const bool blocked = std::any_of(m.alarms.begin(), m.alarms.end(), [](const auto& a) { return a.def->causesStop; });

    const auto halt = [&](MachineStatus status, StopReason reason, double duration) {
        m.status = status;
        m.reason = reason;
        m.remainingS = duration;
    };

    switch (m.status) {
        case MachineStatus::Alarm:
            if (!blocked) { m.status = MachineStatus::Running; m.reason = StopReason::None; }
            else if (m.alarms.size() < 4 && happens(480.0, dt)) raiseAlarm(m, uniform() < 0.6, true);
            break;
        case MachineStatus::Stopped:
        case MachineStatus::Maintenance:
        case MachineStatus::Offline:
            if ((m.remainingS -= dt) <= 0) { m.status = MachineStatus::Running; m.reason = StopReason::None; }
            break;
        case MachineStatus::Running:
        case MachineStatus::Warning: {
            if (alarmRate > 0 && happens(p.alarmMtbfMin * 60.0 / alarmRate, dt)) {
                raiseAlarm(m, true);
            } else if (alarmRate > 0 && happens(p.alarmMtbfMin * 90.0 / alarmRate, dt)) {
                raiseAlarm(m, false);
            } else if (happens(p.microStopMtbfMin * 60.0, dt)) {
                halt(MachineStatus::Stopped, StopReason::MicroStop, (25.0 + exponential(45.0)) * stops);
            } else if (happens(9.0 * 3600.0, dt)) {
                halt(MachineStatus::Stopped, StopReason::MaterialShortage, (120.0 + exponential(420.0)) * stops);
            } else if (happens(14.0 * 3600.0, dt)) {
                halt(MachineStatus::Stopped, StopReason::Setup, (600.0 + exponential(900.0)) * stops);
            } else if (happens(20.0 * 3600.0, dt)) {
                halt(MachineStatus::Stopped, StopReason::OperatorAbsent, (120.0 + exponential(300.0)) * stops);
            } else if (happens(96.0 * 3600.0, dt)) {
                halt(MachineStatus::Maintenance, StopReason::Maintenance, 1200.0 + exponential(1800.0));
            } else if (happens(150.0 * 3600.0, dt)) {
                halt(MachineStatus::Offline, StopReason::CommunicationLoss, 60.0 + exponential(180.0));
            }
            break;
        }
    }
    if (m.status == MachineStatus::Running || m.status == MachineStatus::Warning) {
        const bool degraded = !m.alarms.empty();
        m.status = degraded ? MachineStatus::Warning : MachineStatus::Running;
        produce(m, dt, degraded);
    } else {
        m.speedPpm = 0;
    }
}

AcquisitionSnapshot SimulationEngine::snapshot(TimeMs now) const {
    AcquisitionSnapshot s;
    s.ts = now;
    s.connected = true;
    s.samples.reserve(machines_.size());
    for (const auto& m : machines_) {
        MachineSample x;
        x.machineId = m.config.id;
        x.online = m.status != MachineStatus::Offline;
        x.status = m.status;
        x.reason = m.reason;
        x.goodCount = m.good;
        x.scrapCount = m.scrap;
        x.totalCount = m.good + m.scrap;
        x.speedPpm = m.speedPpm;
        x.lastCycleSec = m.lastCycleS;
        for (const auto& a : m.alarms) x.alarms.push_back({a.def->code, a.operatorId});
        s.samples.push_back(std::move(x));
    }
    return s;
}

}  // namespace im

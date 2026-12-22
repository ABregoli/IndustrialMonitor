#pragma once
// Codifica binaria dei messaggi fra client e server. I campi di ogni struttura
// sono elencati una sola volta e valgono per scrittura e lettura.
// Dopo ogni modifica agli elenchi va aumentato kProtocolVersion.
#include <array>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "analytics/Analytics.h"
#include "auth/Users.h"
#include "core/PlantService.h"

namespace im::wire {

inline constexpr int kProtocolVersion = 6;

enum class Message : std::uint8_t {
    Login, Resume,  // gli unici ammessi prima dell'accesso
    State, Config, Analytics, AlarmPage, Report,
    Acknowledge, SetMode, SetSimulation, SetThresholds, Backup,
    Users, SaveUser, ChangePassword,
    Mappings, BrowsePlc, ReadPlc, SaveMapping,
    Setup, SaveSetup,
    Dashboard, SaveDashboard,
};
enum class Status : std::uint8_t { Ok, Error, Rejected, Locked, SessionEnded, Incompatible };

class Writer {
public:
    std::string data;
    template <typename... T>
    void operator()(const T&... v) { (put(v), ...); }

private:
    template <typename T> void put(const T& v) {
        if constexpr (std::is_same_v<T, bool>) data += static_cast<char>(v);
        else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) data.append(reinterpret_cast<const char*>(&v), sizeof v);
        else fields(*this, const_cast<T&>(v));  // la scrittura legge soltanto
    }
    void size(std::size_t n) { put(static_cast<std::uint32_t>(n)); }
    void put(const std::string& v) { size(v.size()); data += v; }
    template <typename T> void put(const std::vector<T>& v) { size(v.size()); for (const auto& x : v) put(x); }
    template <typename T, std::size_t N> void put(const std::array<T, N>& v) { for (const auto& x : v) put(x); }
    template <typename K, typename V> void put(const std::map<K, V>& v) { size(v.size()); for (const auto& x : v) put(x); }
    template <typename A, typename B> void put(const std::pair<A, B>& v) { put(v.first); put(v.second); }
    template <typename T> void put(const std::optional<T>& v) { put(v.has_value()); if (v) put(*v); }
};

// Ogni lettura e' controllata: un messaggio troncato o alterato lancia un'eccezione.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    template <typename... T>
    void operator()(T&... v) { (get(v), ...); }
    template <typename T> T value() { T v{}; get(v); return v; }
    void finish() const { if (!data_.empty()) throw std::runtime_error("messaggio di rete con dati in eccesso"); }

private:
    std::string_view take(std::size_t n) {
        if (n > data_.size()) throw std::runtime_error("messaggio di rete incompleto");
        const auto out = data_.substr(0, n);
        data_.remove_prefix(n);
        return out;
    }
    std::size_t size() {
        std::uint32_t n = 0;
        get(n);
        if (n > data_.size()) throw std::runtime_error("messaggio di rete incompleto");  // ogni elemento occupa almeno un byte
        return n;
    }
    template <typename T> void get(T& v) {
        if constexpr (std::is_same_v<T, bool>) v = take(1)[0] != 0;
        else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) std::memcpy(&v, take(sizeof v).data(), sizeof v);
        else fields(*this, v);
    }
    void get(std::string& v) { v = take(size()); }
    template <typename T> void get(std::vector<T>& v) {
        v.clear();
        for (std::size_t n = size(); n > 0; --n) { T x{}; get(x); v.push_back(std::move(x)); }
    }
    template <typename T, std::size_t N> void get(std::array<T, N>& v) { for (auto& x : v) get(x); }
    template <typename K, typename V> void get(std::map<K, V>& v) {
        v.clear();
        for (std::size_t n = size(); n > 0; --n) { std::pair<K, V> x{}; get(x); v.insert(std::move(x)); }
    }
    template <typename A, typename B> void get(std::pair<A, B>& v) { get(v.first); get(v.second); }
    template <typename T> void get(std::optional<T>& v) { if (value<bool>()) v = value<T>(); else v.reset(); }

    std::string_view data_;
};

}  // namespace im::wire

// Nel namespace dei tipi: le funzioni vengono trovate in base agli argomenti.
namespace im {
template <typename A> void fields(A& a, OeeParameters& v) { a(v.idealCycleSec, v.targetOee, v.targetAvailability, v.targetPerformance, v.targetQuality, v.capPerformance, v.maintenanceIsPlanned, v.offlineIsDowntime, v.warningIsOperating); }
// Indirizzi dei PLC e nodi restano sul server, tranne che per chi li configura (MachineMapping).
template <typename A> void fields(A& a, MachineConfig& v) { a(v.id, v.code, v.name, v.description, v.lineId, v.shiftTarget, v.oee, v.protocol); }
template <typename A> void fields(A& a, LineConfig& v) { a(v.id, v.name, v.description); }
template <typename A> void fields(A& a, ShiftBreak& v) { a(v.startMin, v.minutes); }
template <typename A> void fields(A& a, ShiftConfig& v) { a(v.id, v.name, v.startMin, v.endMin, v.daysMask, v.breaks); }
template <typename A> void fields(A& a, OperatorConfig& v) { a(v.id, v.name, v.badge); }
template <typename A> void fields(A& a, AlarmDefinition& v) { a(v.code, v.description, v.category, v.severity, v.causesStop, v.weight, v.meanDurationSec); }
template <typename A> void fields(A& a, ScenarioConfig& v) { a(v.id, v.name, v.speed, v.alarms, v.stops, v.scrap, v.lineId); }
template <typename A> void fields(A& a, SimulationSettings& v) {
    a(v.seed, v.scenario, v.updateIntervalMs, v.historyDays, v.machineCount, v.speedMultiplier, v.cycleTimeMultiplier, v.alarmRateMultiplier, v.stopDurationMultiplier, v.scrapRateMultiplier);
}
// Solo la parte che descrive lo stabilimento: tema, cartelle e log sono del client.
template <typename A> void fields(A& a, AppConfig& v) {
    a(v.plantName, v.plantCode, v.company, v.mode, v.retentionDays, v.thresholdGood, v.thresholdWarning, v.liveProtocol, v.simulation, v.scenarios, v.shifts, v.operators, v.lines, v.machines, v.alarms);
}

template <typename A> void fields(A& a, OeeSums& v) { a(v.plannedS, v.operatingS, v.stoppedS, v.alarmS, v.maintenanceS, v.offlineS, v.idealS, v.total, v.good, v.scrap, v.plannedCount); }
template <typename A> void fields(A& a, OeeValue& v) { a(v.availability, v.performance, v.quality, v.oee); }
template <typename A> void fields(A& a, StateRecord& v) { a(v.id, v.machineId, v.status, v.reason, v.start, v.end); }
template <typename A> void fields(A& a, AlarmEvent& v) { a(v.id, v.machineId, v.code, v.description, v.category, v.severity, v.causesStop, v.shiftId, v.start, v.ack, v.end, v.operatorId, v.causeId, v.sequence); }
template <typename A> void fields(A& a, ShiftInstance& v) { a(v.shiftId, v.date, v.start, v.end); }
template <typename A> void fields(A& a, MachineLive& v) { a(v.machineId, v.status, v.reason, v.statusSince, v.shift, v.oee, v.speedPpm, v.averageCycleSec, v.activeAlarms, v.unacknowledgedAlarms, v.worstSeverity); }
template <typename A> void fields(A& a, PlantSnapshot& v) { a(v.ts, v.mode, v.connected, v.source, v.shift, v.machines, v.statusCounts, v.plantShift, v.activeAlarms); }

template <typename A> void fields(A& a, FilterState& v) { a(v.lineId, v.machineId, v.shiftId, v.range, v.customFrom, v.customTo); }
template <typename A> void fields(A& a, TrendPoint& v) { a(v.t, v.sums); }
template <typename A> void fields(A& a, StopStat& v) { a(v.count, v.seconds); }
template <typename A> void fields(A& a, Insight& v) { a(v.title, v.detail, v.machineId, v.oeeGain); }
template <typename A> void fields(A& a, AlarmCodeStat& v) { a(v.code, v.description, v.category, v.severity, v.count, v.totalDurationS, v.meanDurationS, v.machines, v.recurring); }
template <typename A> void fields(A& a, ReliabilityStat& v) { a(v.failures, v.repairS, v.operatingS); }
template <typename A> void fields(A& a, AlarmStatistics& v) {
    a(v.consequences, v.total, v.active, v.acknowledged, v.unacknowledged, v.resolved, v.stopsCaused, v.meanResolutionS, v.reliability, v.byCode, v.byMachine, v.bySeverity, v.byCategory, v.byShift, v.byHour, v.hourByMachine);
}
template <typename A> void fields(A& a, AnalyticsResult& v) {
    a(v.filter, v.from, v.to, v.bucketMs, v.scope, v.total, v.previousPeriod, v.currentShift, v.previousShift, v.lastHour, v.today, v.week, v.month, v.trend, v.byMachine, v.byLine, v.byShift,
      v.alarmEvents, v.alarms, v.alarmsByLine, v.reliabilityByMachine, v.reliabilityTrend, v.reliabilityTrendByMachine, v.states, v.stateSeconds, v.stopsByReason, v.stopsByMachine, v.stopsByLine,
      v.insights, v.computeMs);
}
template <typename A> void fields(A& a, AlarmQuery& v) { a(v.from, v.to, v.machineIds, v.shiftId, v.severity, v.state, v.causesOnly, v.text, v.sort, v.descending, v.limit, v.offset); }
template <typename A> void fields(A& a, AlarmPage& v) { a(v.events, v.totalCount); }
template <typename A> void fields(A& a, PlcAlarmNode& v) { a(v.node, v.code); }
template <typename A> void fields(A& a, PlcMapping& v) { a(v.endpointUrl, v.status, v.reason, v.total, v.good, v.scrap, v.speed, v.cycle, v.alarms, v.statusMap); }
template <typename A> void fields(A& a, PlcMappings& v) { a(v.opcua, v.ethernetIp, v.schneider, v.siemens); }
template <typename A> void fields(A& a, MachineMapping& v) { a(v.machineId, v.label, v.protocol, static_cast<PlcMappings&>(v)); }
template <typename A> void fields(A& a, SimulationProfile& v) { a(v.speedRatio, v.scrapRate, v.alarmMtbfMin, v.microStopMtbfMin); }
template <typename A> void fields(A& a, ModbusMapping& v) { a(v.host, v.port, v.unitId, v.baseRegister); }
template <typename A> void fields(A& a, MachineSetup& v) { a(v.config, v.config.simulation, v.config.modbus, v.mapped); }
template <typename A> void fields(A& a, PlantSetup& v) {
    a(v.revision, v.plantName, v.plantCode, v.company, v.pollIntervalMs, v.liveTimeoutMs, v.retentionDays, v.securityMode, v.securityPolicy, v.username, v.lines, v.machines, v.shifts, v.operators, v.alarms);
}
template <typename A> void fields(A& a, PlcClient::Value& v) { a(v.numbers, v.error); }
template <typename A> void fields(A& a, PlcClient::Node& v) { a(v.id, v.name, v.variable, v.value); }
template <typename A> void fields(A& a, User& v) { a(v.id, v.username, v.name, v.role, v.active, v.lastLogin); }
}  // namespace im

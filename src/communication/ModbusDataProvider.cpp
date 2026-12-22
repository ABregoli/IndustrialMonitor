#include "communication/ModbusDataProvider.h"

#include <algorithm>
#include <stdexcept>

#include "core/Time.h"
#include "logging/Log.h"

namespace im {

ModbusDataProvider::ModbusDataProvider(std::vector<MachineConfig> machines, int timeoutMs)
    : machines_(std::move(machines)), timeoutMs_(timeoutMs) {}

ModbusDataProvider::Endpoint& ModbusDataProvider::endpoint(const ModbusMapping& m) {
    auto& e = endpoints_[{m.host, m.port}];
    if (!e.client) e.client = std::make_unique<ModbusTcpClient>(m.host, m.port, timeoutMs_);
    return e;
}

bool ModbusDataProvider::ensureConnected(Endpoint& e) {
    if (e.client->connected()) return true;
    const TimeMs now = timeutil::now();
    if (now < e.retryAt) return false;
    try {
        e.client->connect();
        e.backoffMs = 1000;
        return true;
    } catch (const std::exception& ex) {
        // L'attesa evita che un PLC spento rallenti la lettura degli altri.
        e.retryAt = timeutil::now() + e.backoffMs;
        e.backoffMs = std::min(e.backoffMs * 2, 30000);
        log::warn("modbus", "{}", ex.what());
        return false;
    }
}

void ModbusDataProvider::connect() {
    bool any = false;
    for (const auto& m : machines_) {
        auto& e = endpoint(m.modbus);
        e.retryAt = std::min(e.retryAt, e.client->connected() ? e.retryAt : timeutil::now());
    }
    for (auto& [key, e] : endpoints_) any = ensureConnected(e) || any;
    if (!any) throw std::runtime_error("nessun dispositivo Modbus raggiungibile");
}

void ModbusDataProvider::disconnect() {
    for (auto& [key, e] : endpoints_) e.client->close();
}

AcquisitionSnapshot ModbusDataProvider::read() {
    AcquisitionSnapshot snap;
    snap.samples.reserve(machines_.size());
    for (const auto& m : machines_) {
        MachineSample s;
        s.machineId = m.id;
        s.reason = StopReason::CommunicationLoss;
        auto& e = endpoint(m.modbus);
        if (ensureConnected(e)) {
            try {
                s = decode(m.id, e.client->readHoldingRegisters(m.modbus.unitId, m.modbus.baseRegister, kRegisterCount));
            } catch (const std::exception& ex) {
                log::warn("modbus", "lettura fallita macchina={} errore={}", m.code, ex.what());
            }
        }
        snap.samples.push_back(std::move(s));
    }
    const bool any = std::any_of(endpoints_.begin(), endpoints_.end(), [](const auto& p) { return p.second.client->connected(); });
    if (!any) throw std::runtime_error("tutti i dispositivi Modbus sono disconnessi");
    snap.ts = timeutil::now();
    snap.connected = true;
    return snap;
}

MachineSample ModbusDataProvider::decode(int machineId, const std::vector<std::uint16_t>& r) {
    if (r.size() < static_cast<std::size_t>(kRegisterCount)) throw std::invalid_argument("registri insufficienti");
    if (r[0] >= kStatusCount) throw std::invalid_argument("stato macchina sconosciuto " + std::to_string(r[0]));
    const auto u32 = [&](std::size_t i) { return static_cast<std::uint64_t>(r[i]) << 16 | r[i + 1]; };
    MachineSample s;
    s.machineId = machineId;
    s.status = static_cast<MachineStatus>(r[0]);
    s.online = s.status != MachineStatus::Offline;
    s.reason = r[1] < kStopReasonCount ? static_cast<StopReason>(r[1]) : StopReason::None;
    s.totalCount = u32(2);
    s.goodCount = u32(4);
    s.scrapCount = u32(6);
    s.speedPpm = r[8] / 10.0;
    s.lastCycleSec = r[9] / 100.0;
    for (std::size_t i = 10; i < 14; ++i)
        if (r[i]) s.alarms.push_back({r[i], 0});
    return s;
}

}  // namespace im

#include "communication/OpcUaDataProvider.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "logging/Log.h"

namespace im {
namespace {
// Posizioni fisse all'inizio di nodes(); seguono gli allarmi.
enum Slot : std::size_t { Status, Reason, Total, Good, Scrap, Speed, Cycle, FirstAlarm };

double scalar(const OpcUaClient::Value& v, const char* field) {
    if (!v.error.empty()) throw std::runtime_error(std::string(field) + ": " + v.error);
    if (v.numbers.size() != 1) throw std::runtime_error(std::string(field) + ": atteso un solo valore");
    return v.numbers[0];
}

std::uint64_t counter(const OpcUaClient::Value& v, const char* field) {
    const double n = scalar(v, field);
    if (n < 0 || n > 9e15) throw std::runtime_error(std::string(field) + ": contatore fuori intervallo");
    return static_cast<std::uint64_t>(n);
}

// Dato accessorio: se non e' leggibile la macchina resta comunque in linea.
double optional(const OpcUaClient::Value& v) { return v.error.empty() && v.numbers.size() == 1 ? std::max(0.0, v.numbers[0]) : 0.0; }

int integer(double v) { return std::abs(v) <= 2147483647.0 ? static_cast<int>(v) : -1; }
}  // namespace

OpcUaDataProvider::OpcUaDataProvider(std::vector<MachineConfig> machines, OpcUaClient::Options options) {
    for (auto& m : machines) {
        const auto& o = m.opcua;
        const auto fail = [&](const std::string& what) { throw std::runtime_error("machines.json, " + m.code + ".opcua: " + what); };
        if (!o.endpointUrl.starts_with("opc.tcp://") || o.endpointUrl.size() == 10) fail("endpointUrl deve avere la forma opc.tcp://host:porta");
        if (o.status.empty()) fail("manca il nodo status");
        if (int(!o.total.empty()) + int(!o.good.empty()) + int(!o.scrap.empty()) < 2) fail("servono almeno due nodi fra total, good e scrap");
        for (const auto& a : o.alarms)
            if (a.node.empty()) fail("allarme senza nodo");
        const auto wanted = nodes(o);
        for (const auto& n : wanted)
            if (!n.empty() && !OpcUaClient::validNode(n)) fail("nodo '" + n + "' non valido");

        auto& e = endpoints_[o.endpointUrl];
        if (!e.client) e.client = std::make_unique<OpcUaClient>(o.endpointUrl, options);
        const std::size_t first = e.nodes.size();
        e.nodes.insert(e.nodes.end(), wanted.begin(), wanted.end());
        e.machines.push_back({std::move(m), first, {}});
    }
}

std::vector<std::string> OpcUaDataProvider::nodes(const OpcUaMapping& m) {
    std::vector<std::string> out{m.status, m.reason, m.total, m.good, m.scrap, m.speed, m.cycle};
    for (const auto& a : m.alarms) out.push_back(a.node);
    return out;
}

bool OpcUaDataProvider::ensureConnected(Endpoint& e) {
    if (e.client->connected()) return true;
    if (!e.retry.due()) return false;
    try {
        e.client->connect(e.nodes);
        e.retry.succeeded();
        return true;
    } catch (const std::exception& ex) {
        e.retry.failed();
        log::warn("opcua", "{}", ex.what());
        return false;
    }
}

void OpcUaDataProvider::connect() {
    bool any = false;
    for (auto& [url, e] : endpoints_) {
        e.retry.reset();
        any = ensureConnected(e) || any;
    }
    if (!any) throw std::runtime_error("nessun server OPC UA raggiungibile");
}

void OpcUaDataProvider::disconnect() {
    for (auto& [url, e] : endpoints_) e.client->close();
}

AcquisitionSnapshot OpcUaDataProvider::read() {
    AcquisitionSnapshot snap;
    for (auto& [url, e] : endpoints_) {
        std::vector<OpcUaClient::Value> values;
        if (ensureConnected(e)) {
            try {
                values = e.client->read();
                snap.connected = true;
            } catch (const std::exception& ex) {
                log::warn("opcua", "{}", ex.what());
            }
        }
        for (auto& m : e.machines) {
            MachineSample s;
            s.machineId = m.config.id;
            s.reason = StopReason::CommunicationLoss;
            if (!values.empty()) {
                std::string error;
                try {
                    s = decode(m.config, values.data() + m.firstNode);
                } catch (const std::exception& ex) {
                    error = ex.what();
                }
                if (error != m.lastError) {
                    if (error.empty()) log::info("opcua", "dati di nuovo validi macchina={}", m.config.code);
                    else log::warn("opcua", "dati non validi macchina={} errore={}", m.config.code, error);
                    m.lastError = error;
                }
            }
            snap.samples.push_back(std::move(s));
        }
    }
    if (!snap.connected) throw std::runtime_error("tutti i server OPC UA sono disconnessi");
    snap.ts = timeutil::now();
    return snap;
}

MachineSample OpcUaDataProvider::decode(const MachineConfig& machine, const OpcUaClient::Value* v) {
    const auto& m = machine.opcua;
    MachineSample s;
    s.machineId = machine.id;

    const int raw = integer(scalar(v[Status], "status"));
    if (m.statusMap.empty()) {
        if (raw < 0 || raw >= kStatusCount) throw std::runtime_error("status: valore sconosciuto " + std::to_string(raw));
        s.status = static_cast<MachineStatus>(raw);
    } else {
        const auto it = m.statusMap.find(raw);
        if (it == m.statusMap.end()) throw std::runtime_error("status: valore " + std::to_string(raw) + " assente da statusMap");
        s.status = it->second;
    }
    s.online = s.status != MachineStatus::Offline;

    if (!m.total.empty()) s.totalCount = counter(v[Total], "total");
    if (!m.good.empty()) s.goodCount = counter(v[Good], "good");
    if (!m.scrap.empty()) s.scrapCount = counter(v[Scrap], "scrap");
    // Il contatore non fornito si ricava dagli altri due.
    const auto minus = [](std::uint64_t a, std::uint64_t b) { return a > b ? a - b : 0; };
    if (m.total.empty()) s.totalCount = s.goodCount + s.scrapCount;
    else if (m.good.empty()) s.goodCount = minus(s.totalCount, s.scrapCount);
    else if (m.scrap.empty()) s.scrapCount = minus(s.totalCount, s.goodCount);

    if (!m.reason.empty()) {
        const int reason = integer(optional(v[Reason]));
        if (reason >= 0 && reason < kStopReasonCount) s.reason = static_cast<StopReason>(reason);
    }
    if (!m.speed.empty()) s.speedPpm = optional(v[Speed]);
    if (!m.cycle.empty()) s.lastCycleSec = optional(v[Cycle]);

    // Un allarme illeggibile non equivale a "nessun allarme": chiuderebbe quelli aperti.
    for (std::size_t i = 0; i < m.alarms.size(); ++i) {
        const auto& value = v[FirstAlarm + i];
        if (!value.error.empty()) throw std::runtime_error("allarme " + m.alarms[i].node + ": " + value.error);
        for (const double n : value.numbers) {
            const int code = m.alarms[i].code != 0 ? (n != 0 ? m.alarms[i].code : 0) : integer(n);
            const bool known = std::any_of(s.alarms.begin(), s.alarms.end(), [&](const auto& a) { return a.code == code; });
            if (code > 0 && !known) s.alarms.push_back({code, 0});
        }
    }
    return s;
}

}  // namespace im

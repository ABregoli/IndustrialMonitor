#include "communication/PlcDataProvider.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>

#include "communication/EtherNetIpClient.h"
#include "communication/SchneiderClient.h"
#include "communication/SiemensClient.h"
#include "logging/Log.h"

namespace im {
namespace {
// Posizioni fisse all'inizio di nodes(); seguono gli allarmi.
enum Slot : std::size_t { Status, Reason, Total, Good, Scrap, Speed, Cycle, FirstAlarm };

double scalar(const PlcClient::Value& v, const char* field) {
    if (!v.error.empty()) throw std::runtime_error(std::string(field) + ": " + v.error);
    if (v.numbers.size() != 1) throw std::runtime_error(std::string(field) + ": atteso un solo valore");
    return v.numbers[0];
}

std::uint64_t counter(const PlcClient::Value& v, const char* field) {
    const double n = scalar(v, field);
    if (n < 0 || n > 9e15) throw std::runtime_error(std::string(field) + ": contatore fuori intervallo");
    return static_cast<std::uint64_t>(n);
}

// Dato accessorio: se non e' leggibile la macchina resta comunque in linea.
double optional(const PlcClient::Value& v) { return v.error.empty() && v.numbers.size() == 1 ? std::max(0.0, v.numbers[0]) : 0.0; }

int integer(double v) { return std::abs(v) <= 2147483647.0 ? static_cast<int>(v) : -1; }

// Regole di scrittura, nello stesso ordine di kPlcProtocols.
struct Rules {
    bool (*endpoint)(const std::string&);
    const char* endpointForm;
    bool (*node)(const std::string&);
    const char* nodeForm;
};
constexpr std::array<Rules, kPlcProtocols.size()> kRules{{
    {[](const std::string& s) { return s.size() > 10; }, "l'indirizzo OPC UA deve avere la forma opc.tcp://host:porta", OpcUaClient::validNode, "es. ns=2;s=Pressa.Stato"},
    {EtherNetIpClient::validEndpoint, "l'indirizzo EtherNet/IP deve avere la forma eip://host, eip://host:porta oppure eip://host/percorso, es. eip://192.168.1.10/1,0", EtherNetIpClient::validNode, "es. Pressa.Stato"},
    {SchneiderClient::validEndpoint, "l'indirizzo Schneider deve avere la forma modbus://host, modbus://host:porta oppure modbus://host/unità", SchneiderClient::validNode, "es. %MW100, %MW100:DINT, %MW100:REAL, %MW100.3, %M10"},
    {SiemensClient::validEndpoint, "l'indirizzo Siemens deve avere la forma s7://host oppure s7://host/rack,slot, es. s7://192.168.1.10/0,1", SiemensClient::validNode, "es. DB1.DBW10, DB1.DBD4:REAL, DB1.DBX0.3, MW20"},
}};
// Regole dell'indirizzo; lancia se non e' scritto bene.
const Rules& rulesOf(const std::string& url) {
    const int i = plcProtocolOfUrl(url);
    if (i < 0) throw std::runtime_error("l'indirizzo deve iniziare con opc.tcp://, eip://, modbus:// oppure s7://");
    const auto& r = kRules[static_cast<std::size_t>(i)];
    if (!r.endpoint(url)) throw std::runtime_error(r.endpointForm);
    return r;
}
}  // namespace

std::unique_ptr<PlcClient> createPlcClient(const std::string& url, const std::function<OpcUaClient::Options()>& opcua, int timeoutMs) {
    rulesOf(url);
    const std::string_view protocol = kPlcProtocols[static_cast<std::size_t>(plcProtocolOfUrl(url))].id;
    if (protocol == "ethernet_ip") return std::make_unique<EtherNetIpClient>(url, timeoutMs);
    if (protocol == "schneider_modbus") return std::make_unique<SchneiderClient>(url, timeoutMs);
    if (protocol == "siemens_s7") return std::make_unique<SiemensClient>(url, timeoutMs);
    return std::make_unique<OpcUaClient>(url, opcua());
}

std::string PlcDataProvider::validate(const PlcMapping& o) {
    const Rules* rules = nullptr;
    try { rules = &rulesOf(o.endpointUrl); } catch (const std::exception& e) { return e.what(); }
    if (o.status.empty()) return "manca il nodo status";
    if (int(!o.total.empty()) + int(!o.good.empty()) + int(!o.scrap.empty()) < 2) return "servono almeno due nodi fra total, good e scrap";
    for (const auto& a : o.alarms) if (a.node.empty()) return "allarme senza nodo";
    for (const auto& n : nodes(o)) if (!n.empty() && !rules->node(n)) return "variabile '" + n + "' non valida, " + rules->nodeForm;
    return {};
}

PlcDataProvider::PlcDataProvider(const PlcProtocol& protocol, const std::vector<MachineConfig>& machines, const Factory& create)
    : name_(protocol.label), section_(protocol.section) {
    for (const auto& m : machines) {
        const PlcMapping& o = m.*protocol.mapping;
        std::string error = validate(o);
        if (error.empty() && !o.endpointUrl.starts_with(protocol.scheme)) error = "indirizzo di un altro protocollo";
        if (!error.empty()) throw std::runtime_error("machines.json, " + m.code + "." + section_ + ": " + error);
        const auto wanted = nodes(o);
        auto& e = endpoints_[o.endpointUrl];
        if (!e.client) e.client = create(o.endpointUrl);
        const std::size_t first = e.nodes.size();
        e.nodes.insert(e.nodes.end(), wanted.begin(), wanted.end());
        e.machines.push_back({m.id, m.code, o, first, {}});
    }
}

PlcDataProvider::StatusCodes PlcDataProvider::statusCodes(const std::map<int, MachineStatus>& map) {
    StatusCodes out;
    if (map.empty()) for (std::size_t i = 0; i < out.size(); ++i) out[i] = std::to_string(i);
    for (const auto& [value, status] : map) {
        auto& s = out[static_cast<std::size_t>(status)];
        s += (s.empty() ? "" : ", ") + std::to_string(value);
    }
    return out;
}

std::map<int, MachineStatus> PlcDataProvider::parseStatusCodes(const StatusCodes& codes, std::string& error) {
    std::map<int, MachineStatus> out;
    error.clear();
    for (std::size_t i = 0; i < codes.size(); ++i) {
        const auto status = static_cast<MachineStatus>(i);
        const char *p = codes[i].data(), *end = p + codes[i].size();
        while (p < end) {
            if (*p == ' ' || *p == ',' || *p == ';') { ++p; continue; }
            int value = 0;
            const auto [next, code] = std::from_chars(p, end, value);
            if (code != std::errc() || (next < end && *next != ' ' && *next != ',' && *next != ';')) {
                error = "stato " + std::string(toString(status)) + ": scrivere solo numeri interi separati da virgola";
                return {};
            }
            if (const auto [it, added] = out.emplace(value, status); !added && it->second != status) {
                error = "il valore " + std::to_string(value) + " è assegnato sia a " + std::string(toString(it->second)) + " sia a " + std::string(toString(status));
                return {};
            }
            p = next;
        }
    }
    if (out.empty()) for (int i = 0; i < kStatusCount; ++i) out[i] = static_cast<MachineStatus>(i);
    return out;
}

std::vector<std::string> PlcDataProvider::nodes(const PlcMapping& m) {
    std::vector<std::string> out{m.status, m.reason, m.total, m.good, m.scrap, m.speed, m.cycle};
    for (const auto& a : m.alarms) out.push_back(a.node);
    return out;
}

bool PlcDataProvider::ensureConnected(Endpoint& e) {
    if (e.client->connected()) return true;
    if (!e.retry.due()) return false;
    try {
        e.client->connect(e.nodes);
        e.retry.succeeded();
        return true;
    } catch (const std::exception& ex) {
        e.retry.failed();
        log::warn(section_.c_str(), "{}", ex.what());
        return false;
    }
}

void PlcDataProvider::connect() {
    bool any = false;
    for (auto& [url, e] : endpoints_) {
        e.retry.reset();
        any = ensureConnected(e) || any;
    }
    if (!any) throw std::runtime_error("nessun PLC " + name_ + " raggiungibile");
}

void PlcDataProvider::disconnect() {
    for (auto& [url, e] : endpoints_) e.client->close();
}

AcquisitionSnapshot PlcDataProvider::read() {
    AcquisitionSnapshot snap;
    for (auto& [url, e] : endpoints_) {
        std::vector<PlcClient::Value> values;
        if (ensureConnected(e)) {
            try {
                values = e.client->read();
                snap.connected = true;
            } catch (const std::exception& ex) {
                log::warn(section_.c_str(), "{}", ex.what());
            }
        }
        for (auto& m : e.machines) {
            MachineSample s;
            s.machineId = m.id;
            s.reason = StopReason::CommunicationLoss;
            if (!values.empty()) {
                std::string error;
                try {
                    s = decode(m.mapping, m.id, values.data() + m.firstNode);
                } catch (const std::exception& ex) {
                    error = ex.what();
                }
                if (error != m.lastError) {
                    if (error.empty()) log::info(section_.c_str(), "dati di nuovo validi macchina={}", m.code);
                    else log::warn(section_.c_str(), "dati non validi macchina={} errore={}", m.code, error);
                    m.lastError = error;
                }
            }
            snap.samples.push_back(std::move(s));
        }
    }
    if (!snap.connected) throw std::runtime_error("tutti i PLC " + name_ + " sono disconnessi");
    snap.ts = timeutil::now();
    return snap;
}

MachineSample PlcDataProvider::decode(const PlcMapping& m, int machineId, const PlcClient::Value* v) {
    MachineSample s;
    s.machineId = machineId;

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

#include "core/Config.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

#include "core/Path.h"

namespace im {
namespace {
using nlohmann::json;
using nlohmann::ordered_json;

[[noreturn]] void fail(const std::string& file, const std::string& what) {
    throw std::runtime_error("Configurazione non valida (" + file + "): " + what);
}

template <typename J = json>
J readJson(const std::string& dir, const std::string& name) {
    std::ifstream in(pathFromUtf8(dir) / name);
    if (!in) fail(name, "file non trovato o non leggibile");
    try {
        return J::parse(in);
    } catch (const std::exception& e) {
        fail(name, e.what());
    }
}

int parseClock(const std::string& text, const std::string& file) {
    int h = -1, m = -1;
    if (sscanf_s(text.c_str(), "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) fail(file, "orario '" + text + "'");
    return h * 60 + m;
}

AlarmSeverity parseSeverity(const std::string& s, const std::string& file) {
    for (int i = 0; i < kSeverityCount; ++i)
        if (toString(static_cast<AlarmSeverity>(i)) == s) return static_cast<AlarmSeverity>(i);
    fail(file, "gravita' '" + s + "'");
}

MachineStatus parseStatus(const std::string& s, const std::string& file) {
    for (int i = 0; i < kStatusCount; ++i)
        if (toString(static_cast<MachineStatus>(i)) == s) return static_cast<MachineStatus>(i);
    fail(file, "stato '" + s + "'");
}

void requireOneOf(const std::string& v, std::initializer_list<const char*> allowed, const std::string& file, const std::string& field) {
    std::string list;
    for (const char* a : allowed) {
        if (v == a) return;
        list += (list.empty() ? "" : ", ") + std::string(a);
    }
    fail(file, field + " '" + v + "': valori ammessi " + list);
}

void requireProtocol(const std::string& p, const std::string& file, const std::string& field) {
    requireOneOf(p, {"modbus_tcp", "opc_ua", "ethernet_ip"}, file, field);
}

void requireRange(double v, double lo, double hi, const std::string& file, const std::string& field) {
    if (!(v >= lo && v <= hi)) fail(file, field + " fuori intervallo");
}

template <typename T>
void requireUnique(const std::vector<T>& items, const std::string& file) {
    std::set<int> seen;
    for (const auto& i : items) {
        if (i.id <= 0) fail(file, "gli id devono essere positivi");
        if (!seen.insert(i.id).second) fail(file, "id duplicato " + std::to_string(i.id));
    }
}

template <typename T>
const T* findById(const std::vector<T>& v, int id) {
    const auto it = std::find_if(v.begin(), v.end(), [id](const T& t) { return t.id == id; });
    return it == v.end() ? nullptr : &*it;
}

void validateNetwork(const NetworkSettings& n) {
    const std::string f = "application.json";
    if (n.client && n.server.empty()) fail(f, "indicare il nome o l'indirizzo del server");
    if (n.server.size() > 253) fail(f, "network.server troppo lungo");
    requireRange(n.port, 1, 65535, f, "network.port");
    requireRange(n.maxClients, 1, 500, f, "network.maxClients");
    requireRange(n.offlineDays, 1, 3650, f, "network.offlineDays");
}

void loadApplication(AppConfig& c, const json& j) {
    const std::string f = "application.json";
    const auto& plant = j.at("plant");
    c.plantName = plant.at("name");
    c.plantCode = plant.value("code", "");
    c.company = plant.value("company", "");
    const std::string mode = j.value("mode", "SIMULATION");
    if (mode != "SIMULATION" && mode != "LIVE") fail(f, "mode '" + mode + "'");
    c.mode = mode == "LIVE" ? RunMode::Live : RunMode::Simulation;

    const json empty = json::object();
    const json paths = j.value("paths", empty);
    c.dataPath = paths.value("data", c.dataPath);
    c.logPath = paths.value("logs", c.logPath);
    c.exportPath = paths.value("exports", c.exportPath);

    const json acq = j.value("acquisition", empty);
    c.pollIntervalMs = acq.value("pollIntervalMs", c.pollIntervalMs);
    c.maxSampleGapSec = acq.value("maxSampleGapSec", c.maxSampleGapSec);
    c.reconnectMinMs = acq.value("reconnectMinMs", c.reconnectMinMs);
    c.reconnectMaxMs = acq.value("reconnectMaxMs", c.reconnectMaxMs);
    requireRange(c.pollIntervalMs, 50, 60000, f, "acquisition.pollIntervalMs");
    requireRange(c.maxSampleGapSec, 1, 3600, f, "acquisition.maxSampleGapSec");
    requireRange(c.reconnectMinMs, 10, c.reconnectMaxMs, f, "acquisition.reconnectMinMs");

    const json rec = j.value("recording", empty);
    c.liveIntervalSec = rec.value("liveIntervalSec", c.liveIntervalSec);
    c.historyIntervalSec = rec.value("historyIntervalSec", c.historyIntervalSec);
    requireRange(c.liveIntervalSec, 5, 3600, f, "recording.liveIntervalSec");
    requireRange(c.historyIntervalSec, 60, 3600, f, "recording.historyIntervalSec");

    const json db = j.value("database", empty);
    c.commitIntervalMs = db.value("commitIntervalMs", c.commitIntervalMs);
    c.retentionDays = db.value("retentionDays", c.retentionDays);
    requireRange(c.commitIntervalMs, 10, 60000, f, "database.commitIntervalMs");
    requireRange(c.retentionDays, 1, 36500, f, "database.retentionDays");

    const json th = j.value("thresholds", empty);
    c.thresholdGood = th.value("good", c.thresholdGood);
    c.thresholdWarning = th.value("warning", c.thresholdWarning);
    requireRange(c.thresholdGood, 0, 1, f, "thresholds.good");
    requireRange(c.thresholdWarning, 0, c.thresholdGood, f, "thresholds.warning");

    const json ui = j.value("ui", empty);
    c.theme = ui.value("theme", c.theme);
    c.defaultRange = ui.value("defaultRange", c.defaultRange);
    c.refreshSec = ui.value("refreshSec", c.refreshSec);
    requireRange(c.refreshSec, 1, 3600, f, "ui.refreshSec");

    const json ex = j.value("export", empty);
    const std::string sep = ex.value("csvSeparator", ";");
    if (sep.size() != 1) fail(f, "export.csvSeparator deve essere un carattere");
    c.csv.separator = sep[0];
    c.csv.decimalComma = ex.value("decimalComma", true);

    const json lg = j.value("logging", empty);
    c.logLevel = lg.value("level", c.logLevel);
    c.logMaxFileSizeMb = lg.value("maxFileSizeMb", c.logMaxFileSizeMb);
    c.logMaxFiles = lg.value("maxFiles", c.logMaxFiles);
    requireRange(c.logMaxFileSizeMb, 1, 1024, f, "logging.maxFileSizeMb");
    requireRange(c.logMaxFiles, 1, 100, f, "logging.maxFiles");

    const json live = j.value("live", empty);
    c.liveProtocol = live.value("protocol", c.liveProtocol);
    requireProtocol(c.liveProtocol, f, "live.protocol");
    c.liveTimeoutMs = live.value("timeoutMs", c.liveTimeoutMs);
    requireRange(c.liveTimeoutMs, 50, 60000, f, "live.timeoutMs");
    const json ua = live.value("opcua", empty);
    c.opcua.securityMode = ua.value("securityMode", c.opcua.securityMode);
    c.opcua.securityPolicy = ua.value("securityPolicy", c.opcua.securityPolicy);
    c.opcua.username = ua.value("username", c.opcua.username);
    c.opcua.passwordVariable = ua.value("passwordVariable", c.opcua.passwordVariable);
    c.opcua.pkiPath = ua.value("pkiPath", c.opcua.pkiPath);
    requireOneOf(c.opcua.securityMode, {"None", "Sign", "SignAndEncrypt"}, f, "live.opcua.securityMode");
    requireOneOf(c.opcua.securityPolicy, {"Basic256Sha256", "Aes128_Sha256_RsaOaep", "Aes256_Sha256_RsaPss"}, f, "live.opcua.securityPolicy");

    const json net = j.value("network", empty);
    auto& n = c.network;
    const std::string role = net.value("mode", "standalone");
    requireOneOf(role, {"standalone", "client"}, f, "network.mode");
    n.server = net.value("server", n.server);
    if (n.server.find_first_not_of(" \t") == std::string::npos) n.server.clear();
    n.client = role == "client" && !n.server.empty();  // senza un server indicato il PC lavora da solo
    n.port = net.value("port", n.port);
    n.bindAddress = net.value("bindAddress", n.bindAddress);
    n.maxClients = net.value("maxClients", n.maxClients);
    n.offlineDays = net.value("offlineDays", n.offlineDays);
    validateNetwork(n);

    const json s = j.value("simulation", empty);
    auto& sim = c.simulation;
    sim.seed = s.value("seed", sim.seed);
    sim.scenario = s.value("scenario", sim.scenario);
    sim.updateIntervalMs = s.value("updateIntervalMs", sim.updateIntervalMs);
    sim.historyDays = s.value("historyDays", sim.historyDays);
    sim.machineCount = s.value("machineCount", sim.machineCount);
    sim.speedMultiplier = s.value("speedMultiplier", 1.0);
    sim.cycleTimeMultiplier = s.value("cycleTimeMultiplier", 1.0);
    sim.alarmRateMultiplier = s.value("alarmRateMultiplier", 1.0);
    sim.stopDurationMultiplier = s.value("stopDurationMultiplier", 1.0);
    sim.scrapRateMultiplier = s.value("scrapRateMultiplier", 1.0);
    validateSimulation(sim);

    for (const auto& x : j.at("shifts")) {
        ShiftConfig sh;
        sh.id = x.at("id");
        sh.name = x.at("name");
        sh.startMin = parseClock(x.at("start"), f);
        sh.endMin = parseClock(x.at("end"), f);
        sh.daysMask = 0;
        for (int d : x.value("days", std::vector<int>{1, 2, 3, 4, 5, 6, 7})) {
            if (d < 1 || d > 7) fail(f, "giorno turno " + std::to_string(d));
            sh.daysMask |= 1u << (d - 1);
        }
        for (const auto& b : x.value("breaks", json::array())) {
            const int minutes = b.at("minutes");
            requireRange(minutes, 1, 480, f, "shifts.breaks.minutes");
            sh.breaks.push_back({parseClock(b.at("start"), f), minutes});
        }
        c.shifts.push_back(std::move(sh));
    }
    requireUnique(c.shifts, f);
    for (const auto& x : j.value("operators", json::array()))
        c.operators.push_back({x.at("id"), x.at("name"), x.value("badge", "")});
    requireUnique(c.operators, f);
}

PlcMapping parsePlc(const json& x, const std::string& code) {
    const std::string f = "machines.json";
    PlcMapping o;
    o.endpointUrl = x.value("endpointUrl", "");
    const json nodes = x.value("nodes", json::object());
    o.status = nodes.value("status", "");
    o.reason = nodes.value("reason", "");
    o.total = nodes.value("total", "");
    o.good = nodes.value("good", "");
    o.scrap = nodes.value("scrap", "");
    o.speed = nodes.value("speed", "");
    o.cycle = nodes.value("cycle", "");
    for (const auto& a : x.value("alarms", json::array())) {
        o.alarms.push_back({a.at("node"), a.value("code", 0)});
        if (o.alarms.back().code < 0) fail(f, code + ".alarms: codice negativo");
    }
    const json states = x.value("statusMap", json::object());
    for (const auto& [key, value] : states.items()) {
        int raw = 0, used = 0;
        if (sscanf_s(key.c_str(), "%d%n", &raw, &used) != 1 || used != static_cast<int>(key.size())) fail(f, code + ".statusMap: '" + key + "' non e' un numero intero");
        o.statusMap[raw] = parseStatus(value, f);
    }
    return o;
}

MachineConfig parseMachine(const json& x) {
    const std::string f = "machines.json";
    MachineConfig m;
    m.id = x.at("id");
    m.code = x.at("code");
    m.name = x.at("name");
    m.description = x.value("description", "");
    m.lineId = x.at("lineId");
    m.shiftTarget = x.value("shiftTarget", 0);
    const auto& o = x.at("oee");
    m.oee.idealCycleSec = o.at("idealCycleSec");
    m.oee.targetOee = o.value("targetOee", m.oee.targetOee);
    m.oee.targetAvailability = o.value("targetAvailability", m.oee.targetAvailability);
    m.oee.targetPerformance = o.value("targetPerformance", m.oee.targetPerformance);
    m.oee.targetQuality = o.value("targetQuality", m.oee.targetQuality);
    m.oee.capPerformance = o.value("capPerformance", true);
    m.oee.maintenanceIsPlanned = o.value("maintenanceIsPlanned", true);
    m.oee.offlineIsDowntime = o.value("offlineIsDowntime", false);
    m.oee.warningIsOperating = o.value("warningIsOperating", true);
    requireRange(m.oee.idealCycleSec, 0.01, 86400, f, m.code + ".oee.idealCycleSec");
    for (double t : {m.oee.targetOee, m.oee.targetAvailability, m.oee.targetPerformance, m.oee.targetQuality})
        requireRange(t, 0, 1, f, m.code + ".oee.target*");
    requireRange(m.shiftTarget, 0, 1e9, f, m.code + ".shiftTarget");
    if (const auto s = x.find("simulation"); s != x.end()) {
        m.simulation.speedRatio = s->value("speedRatio", m.simulation.speedRatio);
        m.simulation.scrapRate = s->value("scrapRate", m.simulation.scrapRate);
        m.simulation.alarmMtbfMin = s->value("alarmMtbfMin", m.simulation.alarmMtbfMin);
        m.simulation.microStopMtbfMin = s->value("microStopMtbfMin", m.simulation.microStopMtbfMin);
        requireRange(m.simulation.speedRatio, 0.01, 2, f, m.code + ".simulation.speedRatio");
        requireRange(m.simulation.scrapRate, 0, 1, f, m.code + ".simulation.scrapRate");
        requireRange(m.simulation.alarmMtbfMin, 0.1, 1e7, f, m.code + ".simulation.alarmMtbfMin");
        requireRange(m.simulation.microStopMtbfMin, 0.1, 1e7, f, m.code + ".simulation.microStopMtbfMin");
    }
    if (const auto b = x.find("modbus"); b != x.end()) {
        m.modbus.host = b->value("host", m.modbus.host);
        m.modbus.port = b->value("port", m.modbus.port);
        m.modbus.unitId = b->value("unitId", m.modbus.unitId);
        m.modbus.baseRegister = b->value("baseRegister", m.modbus.baseRegister);
    }
    m.protocol = x.value("protocol", "");
    if (!m.protocol.empty()) requireProtocol(m.protocol, f, m.code + ".protocol");
    if (const auto u = x.find("opcua"); u != x.end()) m.opcua = parsePlc(*u, m.code + ".opcua");
    if (const auto u = x.find("ethernetip"); u != x.end()) m.ethernetIp = parsePlc(*u, m.code + ".ethernetip");
    return m;
}

// Scrittura su file temporaneo e sostituzione: un'interruzione non lascia
// una configurazione troncata.
void writeJson(const std::string& directory, const std::string& name, const ordered_json& j) {
    const auto target = pathFromUtf8(directory) / name;
    auto temp = target;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        out << j.dump(2) << '\n';
        out.close();
        if (!out) throw std::runtime_error("Impossibile salvare " + name);
    }
    std::filesystem::rename(temp, target);
}

template <typename Fn>
void guarded(const std::string& file, Fn&& fn) {
    try {
        fn();
    } catch (const nlohmann::json::exception& e) {
        fail(file, e.what());
    }
}
}  // namespace

const MachineConfig* AppConfig::machine(int id) const { return findById(machines, id); }
const LineConfig* AppConfig::line(int id) const { return findById(lines, id); }
const ShiftConfig* AppConfig::shift(int id) const { return findById(shifts, id); }
const OperatorConfig* AppConfig::operatorById(int id) const { return findById(operators, id); }

void validateSimulation(const SimulationSettings& sim) {
    const std::string f = "application.json";
    requireRange(sim.updateIntervalMs, 50, 10000, f, "simulation.updateIntervalMs");
    requireRange(sim.historyDays, 0, 365, f, "simulation.historyDays");
    requireRange(sim.machineCount, 1, 200, f, "simulation.machineCount");
    requireRange(sim.speedMultiplier, 0.05, 5, f, "simulation.speedMultiplier");
    requireRange(sim.cycleTimeMultiplier, 0.05, 20, f, "simulation.cycleTimeMultiplier");
    requireRange(sim.alarmRateMultiplier, 0, 100, f, "simulation.alarmRateMultiplier");
    requireRange(sim.stopDurationMultiplier, 0.05, 100, f, "simulation.stopDurationMultiplier");
    requireRange(sim.scrapRateMultiplier, 0, 100, f, "simulation.scrapRateMultiplier");
}

std::string AppConfig::liveSourceName() const {
    const auto uses = [this](const char* p) { return std::any_of(machines.begin(), machines.end(), [&](const auto& m) { return protocolOf(m) == p; }); };
    std::string out;
    for (const auto& [key, label] : {std::pair{"modbus_tcp", "Modbus TCP"}, {"opc_ua", "OPC UA"}, {"ethernet_ip", "EtherNet/IP"}})
        if (uses(key)) out += (out.empty() ? "" : " + ") + std::string(label);
    return out.empty() ? "Modbus TCP" : out;
}

std::string AppConfig::machineLabel(int id) const {
    const auto* m = machine(id);
    return m ? m->code + " " + m->name : "#" + std::to_string(id);
}

std::vector<MachineConfig> AppConfig::simulatedMachines() const {
    std::vector<MachineConfig> out = machines;
    const auto wanted = static_cast<std::size_t>(simulation.machineCount);
    if (out.size() > wanted) out.resize(wanted);
    int nextId = 0;
    for (const auto& m : machines) nextId = std::max(nextId, m.id);
    for (std::size_t i = out.size(); i < wanted && !machines.empty(); ++i) {
        MachineConfig m = machines[i % machines.size()];
        m.id = ++nextId;
        char code[16];
        std::snprintf(code, sizeof code, "M%02d", m.id);
        m.name += " " + std::to_string(i / machines.size() + 1);
        m.code = code;
        out.push_back(std::move(m));
    }
    return out;
}

AppConfig loadConfig(const std::string& directory) {
    AppConfig c;
    c.directory = directory;
    guarded("application.json", [&] { loadApplication(c, readJson(directory, "application.json")); });

    guarded("production_lines.json", [&] {
        const json root = readJson(directory, "production_lines.json");
        for (const auto& x : root.at("lines"))
            c.lines.push_back({x.at("id"), x.at("name"), x.value("description", "")});
        requireUnique(c.lines, "production_lines.json");
    });

    guarded("machines.json", [&] {
        const json root = readJson(directory, "machines.json");
        for (const auto& x : root.at("machines")) c.machines.push_back(parseMachine(x));
        requireUnique(c.machines, "machines.json");
        if (c.machines.empty()) fail("machines.json", "nessuna macchina definita");
        for (const auto& m : c.machines)
            if (!c.line(m.lineId)) fail("machines.json", m.code + " usa la linea inesistente " + std::to_string(m.lineId));
    });

    guarded("alarms.json", [&] {
        const std::string f = "alarms.json";
        std::set<int> codes;
        const json root = readJson(directory, f);
        for (const auto& x : root.at("alarms")) {
            AlarmDefinition a;
            a.code = x.at("code");
            a.description = x.at("description");
            a.category = x.value("category", "Generale");
            a.severity = parseSeverity(x.at("severity"), f);
            a.causesStop = x.value("causesStop", false);
            a.weight = x.value("weight", 1.0);
            a.meanDurationSec = x.value("meanDurationSec", 300.0);
            if (a.code <= 0 || !codes.insert(a.code).second) fail(f, "codice " + std::to_string(a.code) + " non positivo o duplicato");
            requireRange(a.weight, 0, 1e6, f, "weight");
            requireRange(a.meanDurationSec, 1, 1e7, f, "meanDurationSec");
            c.alarms.push_back(std::move(a));
        }
    });

    guarded("scenarios.json", [&] {
        const json root = readJson(directory, "scenarios.json");
        for (const auto& x : root.at("scenarios"))
            c.scenarios.push_back({x.at("id"), x.at("name"), x.value("speed", 1.0), x.value("alarms", 1.0),
                                   x.value("stops", 1.0), x.value("scrap", 1.0), x.value("lineId", 0)});
        const bool known = std::any_of(c.scenarios.begin(), c.scenarios.end(), [&](const auto& s) { return s.id == c.simulation.scenario; });
        if (!known) fail("application.json", "scenario sconosciuto '" + c.simulation.scenario + "'");
    });
    return c;
}

void saveUserSettings(const AppConfig& c) {
    auto j = readJson<ordered_json>(c.directory, "application.json");
    j["mode"] = std::string(toString(c.mode));
    j["thresholds"]["good"] = c.thresholdGood;
    j["thresholds"]["warning"] = c.thresholdWarning;
    auto& s = j["simulation"];
    s["scenario"] = c.simulation.scenario;
    s["updateIntervalMs"] = c.simulation.updateIntervalMs;
    s["machineCount"] = c.simulation.machineCount;
    s["speedMultiplier"] = c.simulation.speedMultiplier;
    s["cycleTimeMultiplier"] = c.simulation.cycleTimeMultiplier;
    s["alarmRateMultiplier"] = c.simulation.alarmRateMultiplier;
    s["stopDurationMultiplier"] = c.simulation.stopDurationMultiplier;
    s["scrapRateMultiplier"] = c.simulation.scrapRateMultiplier;
    writeJson(c.directory, "application.json", j);
}

void saveNetworkSettings(const std::string& directory, const NetworkSettings& n) {
    validateNetwork(n);
    auto j = readJson<ordered_json>(directory, "application.json");
    auto& net = j["network"];
    net["mode"] = n.client ? "client" : "standalone";
    net["server"] = n.server;
    net["port"] = n.port;
    writeJson(directory, "application.json", j);
}

void savePlcMapping(const std::string& directory, int machineId, const PlcMapping& m) {
    const std::string f = "machines.json";
    auto root = readJson<ordered_json>(directory, f);
    guarded(f, [&] {
        for (auto& x : root.at("machines")) {
            if (x.at("id") != machineId) continue;
            x["protocol"] = m.etherNetIp() ? "ethernet_ip" : "opc_ua";
            auto& o = x[m.etherNetIp() ? "ethernetip" : "opcua"];
            o["endpointUrl"] = m.endpointUrl;
            auto nodes = ordered_json::object();
            for (const auto& [name, node] : {std::pair{"status", &m.status}, {"reason", &m.reason}, {"total", &m.total}, {"good", &m.good}, {"scrap", &m.scrap}, {"speed", &m.speed}, {"cycle", &m.cycle}})
                if (!node->empty()) nodes[name] = *node;
            o["nodes"] = std::move(nodes);
            o.erase("statusMap");
            for (const auto& [value, status] : m.statusMap) o["statusMap"][std::to_string(value)] = std::string(toString(status));
            o.erase("alarms");
            for (const auto& a : m.alarms) {
                ordered_json alarm{{"node", a.node}};
                if (a.code) alarm["code"] = a.code;
                o["alarms"].push_back(std::move(alarm));
            }
            return;
        }
        fail(f, "macchina " + std::to_string(machineId) + " inesistente");
    });
    writeJson(directory, f, root);
}

}  // namespace im

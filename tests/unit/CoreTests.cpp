#include <windows.h>

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "../TestSupport.h"
#include "analytics/Analytics.h"
#include "core/Csv.h"
#include "core/DataDirectory.h"
#include "core/TaskWorker.h"
#include "core/ThreadSafeQueue.h"

using namespace im;

namespace {
void copyConfig(const test::TempDir& d) {
    std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(d.str()), std::filesystem::copy_options::overwrite_existing);
}
void replaceIn(const std::string& file, const std::string& from, const std::string& to) {
    std::stringstream ss;
    { std::ifstream in(pathFromUtf8(file), std::ios::binary); ss << in.rdbuf(); }
    std::string s = ss.str();
    const auto at = s.find(from);
    ASSERT_NE(at, std::string::npos) << from;
    s.replace(at, from.size(), to);
    std::ofstream(pathFromUtf8(file), std::ios::binary) << s;
}
}  // namespace

TEST(Config, ShippedConfigurationIsValid) {
    const auto c = loadConfig(IM_CONFIG_DIR);
    EXPECT_EQ(c.machines.size(), 10u);
    EXPECT_EQ(c.lines.size(), 3u);
    EXPECT_EQ(c.shifts.size(), 3u);
    EXPECT_GE(c.scenarios.size(), 5u);
}

TEST(Config, ErrorsNameTheFile) {
    test::TempDir d;
    copyConfig(d);
    replaceIn(d.file("machines.json"), "\"lineId\": 1", "\"lineId\": 99");
    try {
        loadConfig(d.str());
        FAIL();
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("machines.json"), std::string::npos);
    }
}

TEST(Config, RejectsOutOfRangeValues) {
    test::TempDir d;
    copyConfig(d);
    replaceIn(d.file("machines.json"), "\"idealCycleSec\": 6.0", "\"idealCycleSec\": 0");
    EXPECT_THROW(loadConfig(d.str()), std::runtime_error);
}

TEST(Config, OpcUaMachineAlongsideModbus) {
    test::TempDir d;
    copyConfig(d);
    replaceIn(d.file("machines.json"), "\"code\": \"M02\",", R"("code": "M02", "protocol": "opc_ua", "opcua": {
        "endpointUrl": "opc.tcp://10.0.0.5:4840",
        "nodes": { "status": "ns=2;s=Stato", "good": "ns=2;s=Buoni", "scrap": "ns=2;s=Scarti" },
        "alarms": [ { "node": "ns=2;s=Codici" }, { "node": "ns=2;s=Riparo", "code": 107 } ],
        "statusMap": { "1": "RUNNING", "2": "STOPPED" } },)");
    const auto c = loadConfig(d.str());
    EXPECT_EQ(c.protocolOf(c.machines[0]), "modbus_tcp");
    EXPECT_EQ(c.protocolOf(c.machines[1]), "opc_ua");
    EXPECT_EQ(c.liveSourceName(), "Modbus TCP + OPC UA");
    const auto& o = c.machines[1].opcua;
    EXPECT_EQ(o.endpointUrl, "opc.tcp://10.0.0.5:4840");
    EXPECT_EQ(o.good, "ns=2;s=Buoni");
    EXPECT_TRUE(o.total.empty());
    ASSERT_EQ(o.alarms.size(), 2u);
    EXPECT_EQ(o.alarms[0].code, 0);
    EXPECT_EQ(o.alarms[1].code, 107);
    EXPECT_EQ(o.statusMap.at(2), MachineStatus::Stopped);
}

TEST(Config, RejectsUnknownProtocolAndSecurity) {
    for (const auto& [from, to] : {std::pair{"\"modbus_tcp\"", "\"profinet\""}, std::pair{"\"securityMode\": \"None\"", "\"securityMode\": \"Basso\""}}) {
        test::TempDir d;
        copyConfig(d);
        replaceIn(d.file("application.json"), from, to);
        EXPECT_THROW(loadConfig(d.str()), std::runtime_error) << to;
    }
}

TEST(Config, WithoutAServerThePcWorksAlone) {
    test::TempDir d;
    copyConfig(d);
    auto n = loadConfig(d.str()).network;
    EXPECT_FALSE(n.client);  // valore iniziale
    n.client = true;
    n.server = "plc-server";
    saveNetworkSettings(d.str(), n);
    EXPECT_TRUE(loadConfig(d.str()).network.client);
    n.server = "";
    EXPECT_THROW(saveNetworkSettings(d.str(), n), std::runtime_error);
    n.client = false;
    saveNetworkSettings(d.str(), n);
    EXPECT_FALSE(loadConfig(d.str()).network.client);
    // File scritto a mano: modo client senza indirizzo del server.
    const auto path = pathFromUtf8(d.file("application.json"));
    std::stringstream text;
    text << std::ifstream(path).rdbuf();
    std::string s = text.str();
    const auto at = s.find("\"standalone\"");
    ASSERT_NE(at, std::string::npos);
    std::ofstream(path) << s.replace(at, 12, "\"client\"");
    EXPECT_FALSE(loadConfig(d.str()).network.client);
}

TEST(Config, UserSettingsRoundTrip) {
    test::TempDir d;
    copyConfig(d);
    auto c = loadConfig(d.str());
    c.mode = RunMode::Live;
    c.simulation.scenario = "optimal";
    c.simulation.machineCount = 14;
    c.thresholdGood = 0.9;
    saveUserSettings(c);
    const auto r = loadConfig(d.str());
    EXPECT_EQ(r.mode, RunMode::Live);
    EXPECT_EQ(r.simulation.scenario, "optimal");
    EXPECT_DOUBLE_EQ(r.thresholdGood, 0.9);
    EXPECT_EQ(r.shifts.size(), 3u);  // il resto del file e' preservato
    const auto machines = r.simulatedMachines();
    ASSERT_EQ(machines.size(), 14u);
    EXPECT_EQ(machines[13].code, "M14");
}

TEST(Time, ParseAndFormat) {
    const auto t = timeutil::parse("22/12/2026 05:40");
    ASSERT_TRUE(t);
    EXPECT_EQ(timeutil::format(*t, "%d/%m/%Y %H:%M"), "22/12/2026 05:40");
    EXPECT_TRUE(timeutil::parse("01/02/2026"));
    for (const char* bad : {"", "31/02/2026", "2026-12-22", "10/13/2026", "10/10/2026 25:00"}) EXPECT_FALSE(timeutil::parse(bad)) << bad;
    EXPECT_EQ(timeutil::formatDuration(3725), "1h 02m");
    EXPECT_EQ(timeutil::formatDuration(65), "1m 05s");
}

TEST(Csv, QuotingDecimalsAndFormulaInjection) {
    CsvWriter w;
    w.row({"a;b", "dice \"ciao\"", "=SOMMA(A1)", w.number(12.345, 2)});
    EXPECT_EQ(w.text(), "\"a;b\";\"dice \"\"ciao\"\"\";'=SOMMA(A1);12,35\r\n");
    EXPECT_EQ(CsvWriter({',', false, false}).number(1.5, 1), "1.5");
}

TEST(Queue, CloseDrainsRemainingItems) {
    ThreadSafeQueue<int> q;
    q.push(1);
    q.close();
    EXPECT_FALSE(q.push(2));
    EXPECT_EQ(q.pop(), 1);
    EXPECT_FALSE(q.pop());
}

TEST(Queue, BoundedQueueDropsOldest) {
    ThreadSafeQueue<int> q(2);
    q.push(1); q.push(2);
    EXPECT_FALSE(q.push(3));
    EXPECT_EQ(q.pop(), 2);
}

TEST(TaskWorker, KeyedTasksAreCoalesced) {
    TaskWorker w("test");
    std::atomic<bool> release{false};
    std::atomic<int> last{0}, runs{0};
    w.submit([&] { while (!release) std::this_thread::yield(); });
    for (int i = 1; i <= 100; ++i) w.submit([&, i] { last = i; ++runs; }, "k");
    release = true;
    w.stop(true);
    EXPECT_EQ(last, 100);
    EXPECT_EQ(runs, 1);
}

TEST(TaskWorker, SurvivesExceptions) {
    TaskWorker w("test");
    bool ran = false;
    w.submit([] { throw std::runtime_error("x"); });
    w.submit([&] { ran = true; });
    w.stop(true);
    EXPECT_TRUE(ran);
}

TEST(Analytics, BucketsLimitPointCount) {
    using namespace timeutil;
    for (TimeMs range : {kHour, 8 * kHour, kDay, 7 * kDay, 30 * kDay, 365 * kDay, 3650 * kDay})
        EXPECT_LE(range / analytics::chooseBucket(range), 131) << range;
}

namespace {
std::string setupError(const AppConfig& c, const std::function<void(PlantSetup&)>& change) {
    auto s = setupOf(c);
    change(s);
    try { saveSetup(c, s); } catch (const std::exception& e) { return e.what(); }
    return {};
}
std::string fileText(const std::string& path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace

TEST(Setup, SavesEverythingAndKeepsTheRest) {
    test::TempDir d;
    copyConfig(d);
    PlcMapping map;
    map.endpointUrl = "opc.tcp://10.0.0.1:4840";
    map.status = "ns=2;s=S"; map.total = "ns=2;s=T"; map.good = "ns=2;s=G";
    savePlcMapping(d.str(), 2, map);
    const auto before = loadConfig(d.str());
    auto s = setupOf(before);
    EXPECT_EQ(s.machines[1].mapped, 1u);
    EXPECT_TRUE(s.machines[1].config.opcua.endpointUrl.empty());  // le variabili non passano da qui
    s.plantName = "  Officina è  ";
    s.pollIntervalMs = 700;
    s.lines.push_back({0, "Linea D", "Nuova"});
    s.machines[0].config.name = "Pressa nuova";
    s.machines[0].config.oee.idealCycleSec = 6.543;
    s.machines[0].config.modbus = {"10.0.0.9", 1502, 7, 100};
    MachineSetup m = s.machines[0];
    m.config.id = 0;
    m.config.code = "X1";
    s.machines.push_back(m);
    s.shifts[0].breaks = {{8 * 60, 20}};
    s.shifts[2].daysMask = 0x1F;
    s.operators.pop_back();
    s.alarms[0].severity = AlarmSeverity::Low;
    const auto next = saveSetup(before, s);
    const auto read = loadConfig(d.str());
    for (const auto* c : {&next, &read}) {
        EXPECT_EQ(c->plantName, "Officina è");
        EXPECT_EQ(c->pollIntervalMs, 700);
        EXPECT_EQ(c->lines.back().id, 4);
        ASSERT_EQ(c->machines.size(), 11u);
        EXPECT_EQ(c->machines[0].name, "Pressa nuova");
        EXPECT_DOUBLE_EQ(c->machines[0].oee.idealCycleSec, 6.543);
        EXPECT_EQ(c->machines[0].modbus.port, 1502);
        EXPECT_EQ(c->machines[1].protocol, "opc_ua");
        EXPECT_EQ(c->machines[1].opcua.good, "ns=2;s=G");
        EXPECT_EQ(c->machines[10].id, 11);
        EXPECT_EQ(c->simulation.machineCount, 11);  // compare anche nel simulatore
        EXPECT_EQ(c->shifts[0].breaks.at(0).startMin, 480);
        EXPECT_EQ(c->shifts[2].daysMask, 0x1Fu);
        EXPECT_EQ(c->operators.size(), before.operators.size() - 1);
        EXPECT_EQ(c->alarms[0].severity, AlarmSeverity::Low);
    }
}

TEST(Setup, IdsOfRemovedMachinesAreNotReused) {
    test::TempDir d;
    copyConfig(d);
    auto c = loadConfig(d.str());
    auto s = setupOf(c);
    const auto last = s.machines.back();
    s.machines.pop_back();
    c = saveSetup(c, s);
    EXPECT_EQ(c.simulation.machineCount, 9);
    c = loadConfig(d.str());
    s = setupOf(c);
    s.machines.push_back(last);
    s.machines.back().config.id = 0;
    EXPECT_EQ(saveSetup(c, s).machines.back().id, 11);
    EXPECT_NE(setupError(loadConfig(d.str()), [](auto& x) { x.machines[0].config.id = 77; }), "");  // un id non si inventa
}

TEST(Setup, RefusedChangesLeaveTheFilesAlone) {
    test::TempDir d;
    copyConfig(d);
    const auto c = loadConfig(d.str());
    const std::vector<std::string> names{"application.json", "machines.json", "production_lines.json", "alarms.json"};
    std::vector<std::string> before;
    for (const auto& n : names) before.push_back(fileText(d.file(n)));
    const auto refused = [&](const char* expected, const std::function<void(PlantSetup&)>& change) {
        const auto error = setupError(c, change);
        EXPECT_NE(error.find(expected), std::string::npos) << expected << " / " << error;
    };
    refused("è usata dalla macchina", [](auto& s) { s.lines.erase(s.lines.begin()); });
    refused("già presente", [](auto& s) { s.machines[1].config.code = s.machines[0].config.code; });
    refused("già presente", [](auto& s) { s.alarms[1].code = s.alarms[0].code; });
    refused("obbligatorio", [](auto& s) { s.machines[0].config.name = "  "; });
    refused("non ammessi", [](auto& s) { s.machines[0].config.name = "a\nb"; });
    refused("almeno una macchina", [](auto& s) { s.machines.clear(); });
    refused("almeno un turno", [](auto& s) { s.shifts.clear(); });
    refused("si sovrappongono", [](auto& s) { s.shifts[0].endMin = 15 * 60; });
    refused("si sovrappongono", [](auto& s) { s.shifts[2].endMin = 7 * 60; });  // notte sul mattino seguente
    refused("almeno un giorno", [](auto& s) { s.shifts[0].daysMask = 0; });
    refused("fuori dal turno", [](auto& s) { s.shifts[0].breaks = {{13 * 60 + 50, 15}}; });
    refused("Gravità", [](auto& s) { s.alarms[0].severity = static_cast<AlarmSeverity>(9); });
    refused("Modbus", [](auto& s) { s.machines[0].config.modbus.port = 0; });
    refused("inferiore a", [](auto& s) { s.pollIntervalMs = 20000; });
    refused("idealCycleSec", [](auto& s) { s.machines[0].config.oee.idealCycleSec = 0; });
    refused("machines.json", [](auto& s) { s.machines[0].config.oee.targetOee = std::nan(""); });
    refused("securityMode", [](auto& s) { s.securityMode = "Boh"; });
    refused("protocol", [](auto& s) { s.machines[0].config.protocol = "profinet"; });
    refused("retentionDays", [](auto& s) { s.retentionDays = 0; });
    EXPECT_NE(setupError(c, [](auto& s) { s.machines[0].config.name = "\xff"; }), "");  // testo non UTF-8
    // Scrittura impossibile sull'ultimo file: i precedenti tornano com'erano.
    std::filesystem::permissions(pathFromUtf8(d.file("alarms.json")), std::filesystem::perms::owner_write, std::filesystem::perm_options::remove);
    std::filesystem::create_directory(pathFromUtf8(d.file("alarms.json.tmp")));
    EXPECT_NE(setupError(c, [](auto& s) { s.plantName = "Altro"; s.machines[0].config.name = "Altra"; s.alarms[0].description = "Altro"; }), "");
    std::filesystem::permissions(pathFromUtf8(d.file("alarms.json")), std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    for (std::size_t i = 0; i < names.size(); ++i) EXPECT_EQ(fileText(d.file(names[i])), before[i]) << names[i];
}

TEST(DataDirectory, InstalledCopySharesProgramData) {
    test::TempDir dir;
    const auto exe = pathFromUtf8(dir.str());
    EXPECT_EQ(defaultDataDirectory(exe, "IndustrialMonitor"), exe);  // copia portatile
    std::ofstream(exe / kInstalledMarker) << "x";
    wchar_t shared[MAX_PATH];
    ASSERT_GT(GetEnvironmentVariableW(L"PROGRAMDATA", shared, MAX_PATH), 0u);
    EXPECT_EQ(defaultDataDirectory(exe, "IndustrialMonitorServer"), std::filesystem::path(shared) / "IndustrialMonitorServer");
}

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "../TestSupport.h"
#include "analytics/Analytics.h"
#include "core/Csv.h"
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

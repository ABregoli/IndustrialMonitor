#include "MemoryTestServers.h"  // prima di windows.h

#include <gtest/gtest.h>

#include <optional>

#include "../TestSupport.h"
#include "communication/PlcDataProvider.h"
#include "communication/SchneiderClient.h"
#include "communication/SiemensClient.h"
#include "core/Application.h"
#include "network/Wire.h"

using namespace im;
using test::SchneiderServer, test::SiemensServer;

namespace {
double one(const PlcClient::Value& v) {
    EXPECT_EQ(v.error, "");
    return v.numbers.size() == 1 ? v.numbers[0] : -999;
}
std::string errorOf(const std::function<void()>& f) {
    try { f(); } catch (const std::exception& e) { return e.what(); }
    return {};
}
std::vector<std::string> names(const std::vector<PlcClient::Node>& nodes) {
    std::vector<std::string> out;
    for (const auto& n : nodes) out.push_back(n.name);
    return out;
}
std::unique_ptr<PlcClient> make(const std::string& url) { return createPlcClient(url, [] { return OpcUaClient::Options{}; }, 1000); }

void fill(SiemensServer& s) {
    s.addBlock(1, 64);
    s.addBlock(20, 400);
    s.start();
}
PlcMapping schneiderMap(const std::string& url) {
    PlcMapping m;
    m.endpointUrl = url;
    m.status = "%MW0";
    m.total = "%MW2:DINT";
    m.good = "%MW4:DINT";
    m.speed = "%MW6:REAL";
    m.alarms = {{"%M5", 107}, {"%MW20:4", 0}};
    return m;
}
PlcMapping siemensMap(const std::string& url) {
    PlcMapping m;
    m.endpointUrl = url;
    m.status = "DB1.DBW0";
    m.total = "DB1.DBD2";
    m.good = "DB1.DBD6:DINT";
    m.speed = "DB1.DBD10:REAL";
    m.alarms = {{"DB1.DBX14.3", 107}, {"DB20.DBW20:4", 0}};
    return m;
}
}  // namespace

TEST(Schneider, Addresses) {
    for (const char* ok : {"%MW0", "%MW65535", "%MW100:DINT", "%MW100:UDINT", "%MW100:REAL", "%MW100:INT", "%MW100.15", "%MW100:8", "%MW100:INT:8", "%M0", "%M65535", "%M5:4"})
        EXPECT_TRUE(SchneiderClient::validNode(ok)) << ok;
    for (const char* bad : {"", "%", "%MW", "MW100", "%MW65536", "%MW65535:DINT", "%MW-1", "%MW 1", "%MW100.16", "%MW100:", "%MW100:1", "%MW100:65", "%MW100:8:INT", "%MW100.3:INT", "%MW100:TEXT", "%MD100", "%MF100", "%M5:DINT",
                            "%M5.1", "%MW99999999999", "%mw1", "%MW65530:8", "%MW1:INT:DINT"})
        EXPECT_FALSE(SchneiderClient::validNode(bad)) << bad;
    for (const char* ok : {"modbus://10.0.0.1", "modbus://plc-1:1502", "modbus://plc/1", "modbus://plc:502/255"}) EXPECT_TRUE(SchneiderClient::validEndpoint(ok)) << ok;
    for (const char* bad : {"modbus://", "10.0.0.1", "modbus://a:0", "modbus://a:70000", "modbus://a/256", "modbus://a/", "modbus://a/1/2", "modbus://a b", "modbus://a:b"}) EXPECT_FALSE(SchneiderClient::validEndpoint(bad)) << bad;
}

TEST(Schneider, ReadsTypesAndGroupsRequests) {
    SchneiderServer plc;
    plc.word(10, 0xFFFE);
    plc.dword(100, 70'000);
    plc.dword(102, 0xFFFFFFFF);
    plc.real(104, 12.5f);
    plc.bit(9, true);
    auto c = make(plc.url());
    c->connect({"%MW10", "%MW10:INT", "%MW10.0", "%MW10.1", "%MW100:DINT", "%MW102:DINT", "%MW102:UDINT", "%MW104:REAL", "%M8", "%M9", "", "%MW9:3"});
    const auto v = c->read();
    ASSERT_EQ(v.size(), 12u);
    EXPECT_EQ(one(v[0]), 65534);
    EXPECT_EQ(one(v[1]), -2);
    EXPECT_EQ(one(v[2]), 0);
    EXPECT_EQ(one(v[3]), 1);
    EXPECT_EQ(one(v[4]), 70'000);
    EXPECT_EQ(one(v[5]), -1);
    EXPECT_EQ(one(v[6]), 4294967295.0);
    EXPECT_EQ(one(v[7]), 12.5);
    EXPECT_EQ(one(v[8]), 0);
    EXPECT_EQ(one(v[9]), 1);
    EXPECT_NE(v[10].error, "");
    EXPECT_EQ(v[11].numbers, (std::vector<double>{0, 65534, 0}));
    EXPECT_EQ(plc.requests, 3);  // parole 9-11, parole 100-105, bit
    EXPECT_EQ(plc.unit, 255);
    auto gateway = make(plc.url() + "/7");
    c->close();
    gateway->connect({"%MW0"});
    gateway->read();
    EXPECT_EQ(plc.unit, 7);
}

TEST(Schneider, OneBadAddressDoesNotHideTheOthers) {
    SchneiderServer plc(0, 105);
    std::vector<std::string> nodes;
    for (int i = 0; i < 120; ++i) { nodes.push_back("%MW" + std::to_string(i)); if (i < 105) plc.word(static_cast<std::size_t>(i), static_cast<std::uint16_t>(i)); }
    auto c = make(plc.url());
    c->connect(nodes);
    const auto v = c->read();
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i < 105) EXPECT_EQ(one(v[i]), static_cast<double>(i));
        else EXPECT_NE(v[i].error.find("inesistente"), std::string::npos) << i;
    }
    EXPECT_LT(plc.requests, 30);
    EXPECT_TRUE(c->connected());
    plc.failure = 6;  // occupato: una sola richiesta per gruppo, il collegamento resta
    plc.requests = 0;
    EXPECT_NE(c->read()[0].error.find("occupato"), std::string::npos);
    EXPECT_EQ(plc.requests, 1);
    plc.failure = 0;
    EXPECT_EQ(one(c->read()[3]), 3);
}

TEST(Schneider, BrowseShowsMemory) {
    SchneiderServer plc;
    plc.word(205, 42);
    auto c = make(plc.url());
    c->connect({});
    const auto root = c->browse("");
    ASSERT_EQ(root.size(), 4u);
    const auto pages = c->browse(root[0].id);
    ASSERT_EQ(pages.size(), 656u);
    EXPECT_EQ(pages[2].name, "%MW200  ...  %MW299");
    const auto words = c->browse(pages[2].id);
    ASSERT_EQ(words.size(), 100u);
    EXPECT_EQ(words[5].id, "%MW205");
    EXPECT_EQ(one(words[5].value), 42);
    EXPECT_EQ(c->browse(pages.back().id).size(), 36u);
    for (const auto& r : root) for (const auto& n : c->browse(c->browse(r.id).back().id)) EXPECT_TRUE(SchneiderClient::validNode(n.id)) << n.id;
    for (const char* odd : {"MW|x", "XX|", "MW|99999", "qualcosa"}) EXPECT_TRUE(c->browse(odd).empty()) << odd;
}

TEST(Siemens, Addresses) {
    for (const char* ok : {"DB1.DBW0", "DB1.DBD4", "DB1.DBD4:REAL", "DB1.DBD4:DINT", "DB1.DBB7", "DB1.DBX0.7", "DB65535.DBW2:INT", "DB1.DBW20:8", "DB1.DBW20:INT:8", "MW20", "MD4:REAL", "MB3", "M0.1", "IW2", "EW2", "I0.0", "Q1.7", "A1.7", "QW4"})
        EXPECT_TRUE(SiemensClient::validNode(ok)) << ok;
    for (const char* bad : {"", "DB0.DBW0", "DB1", "DB1.", "DB1.DBX0", "DB1.DBX0.8", "DB1.DBW", "DB1.DBW0:REAL", "DB1.DBD0:INT", "DB1.DBW65535", "DB1.DBW0.1", "DB1.DBQ0", "M0", "M0.8", "MX0.1", "MW", "T1", "DB1.DBW-1", "DB70000.DBW0", "db1.dbw0",
                            "DB1.DBB0:INT", "DB1.DBX0.0:4", "DB1.DBW0 "})
        EXPECT_FALSE(SiemensClient::validNode(bad)) << bad;
    for (const char* ok : {"s7://10.0.0.1", "s7://plc:1102", "s7://plc/0,2", "s7://plc:102/1,3"}) EXPECT_TRUE(SiemensClient::validEndpoint(ok)) << ok;
    for (const char* bad : {"s7://", "s7://plc/", "s7://plc/0", "s7://plc/0,", "s7://plc/0,2,3", "s7://plc/8,1", "s7://plc/0,32", "opc.tcp://plc"}) EXPECT_FALSE(SiemensClient::validEndpoint(bad)) << bad;
}

TEST(Siemens, ReadsTypes) {
    SiemensServer plc;
    fill(plc);
    plc.set(1, 0, 0xFFFE);
    plc.set(1, 2, 70'000, 4);
    plc.real(1, 6, -2.5f);
    plc.set(1, 10, 0b0000'1000, 1);
    plc.set(20, 398, 7);
    plc.set(0, 4, 300);
    auto c = make(plc.url());
    c->connect({"DB1.DBW0", "DB1.DBW0:INT", "DB1.DBD2", "DB1.DBD6:REAL", "DB1.DBX10.3", "DB1.DBX10.2", "DB1.DBB10", "DB20.DBW398", "MW4", "DB20.DBW394:3", "DB20.DBW400", "DB9.DBW0"});
    for (int pass = 0; pass < 2; ++pass) {
        const auto v = c->read();
        EXPECT_EQ(one(v[0]), 65534);
        EXPECT_EQ(one(v[1]), -2);
        EXPECT_EQ(one(v[2]), 70'000);
        EXPECT_EQ(one(v[3]), -2.5);
        EXPECT_EQ(one(v[4]), 1);
        EXPECT_EQ(one(v[5]), 0);
        EXPECT_EQ(one(v[6]), 8);
        EXPECT_EQ(one(v[7]), 7);
        EXPECT_EQ(one(v[8]), 300);
        EXPECT_EQ(v[9].numbers, (std::vector<double>{0, 0, 7}));
        EXPECT_NE(v[10].error, "");  // oltre la fine del blocco
        EXPECT_NE(v[11].error, "");  // blocco inesistente
        EXPECT_TRUE(c->connected());
    }
}

TEST(Siemens, BrowseFindsBlocksAndTheirSize) {
    SiemensServer plc;
    fill(plc);
    plc.set(1, 2, 70'000, 4);
    auto c = make(plc.url());
    c->connect({});
    EXPECT_EQ(names(c->browse("")), (std::vector<std::string>{"DB1", "DB20", "Merker M"}));
    const auto kinds = c->browse("DB1|");
    ASSERT_EQ(kinds.size(), 5u);
    const auto words = c->browse(kinds[0].id);
    ASSERT_EQ(words.size(), 32u);
    EXPECT_EQ(words.back().id, "DB1.DBW62");
    const auto dints = c->browse(kinds[1].id);
    ASSERT_EQ(dints.size(), 31u);
    EXPECT_EQ(dints[1].id, "DB1.DBD2:DINT");
    EXPECT_EQ(one(dints[1].value), 70'000);
    const auto pages = c->browse("DB20|W|");
    ASSERT_EQ(pages.size(), 2u);
    EXPECT_EQ(c->browse(pages[1].id).back().id, "DB20.DBW398");
    for (const char* place : {"DB1|", "M|"})
        for (const auto& k : c->browse(place))
            for (const auto& n : c->browse(k.id)) if (n.variable) { EXPECT_TRUE(SiemensClient::validNode(n.id)) << n.id; EXPECT_EQ(n.value.error.find("ind"), std::string::npos) << n.id; }
    EXPECT_TRUE(c->browse("DB7|W|").empty());
}

TEST(MemoryClients, LostPlcIsReportedAndRecovered) {
    auto schneider = std::make_unique<SchneiderServer>();
    auto siemens = std::make_unique<SiemensServer>();
    fill(*siemens);
    const auto schneiderPort = schneider->port(), siemensPort = siemens->port();
    auto a = make(schneider->url()), b = make(siemens->url());
    a->connect({"%MW0"});
    b->connect({"DB1.DBW0"});
    EXPECT_EQ(one(a->read()[0]), 0);
    EXPECT_EQ(one(b->read()[0]), 0);
    schneider.reset();
    siemens.reset();
    EXPECT_THROW(a->read(), std::runtime_error);
    EXPECT_THROW(b->read(), std::runtime_error);
    EXPECT_FALSE(a->connected());
    EXPECT_FALSE(b->connected());
    EXPECT_THROW(b->connect({"DB1.DBW0"}), std::runtime_error);
    EXPECT_THROW(b->read(), std::runtime_error);
    schneider = std::make_unique<SchneiderServer>(schneiderPort);
    siemens = std::make_unique<SiemensServer>(siemensPort);
    fill(*siemens);
    a->connect({"%MW0"});
    b->connect({"DB1.DBW0"});
    EXPECT_EQ(one(a->read()[0]), 0);
    EXPECT_EQ(one(b->read()[0]), 0);
}

TEST(MemoryClients, MappedMachinesRunLive) {
    SchneiderServer schneider;
    SiemensServer siemens;
    fill(siemens);
    schneider.dword(2, 70'010);
    schneider.dword(4, 70'000);
    schneider.real(6, 61.5f);
    schneider.bit(5, true);
    schneider.word(21, 113);
    siemens.set(1, 2, 80'010, 4);
    siemens.set(1, 6, 80'000, 4);
    siemens.real(1, 10, 30.5f);
    siemens.set(1, 14, 8, 1);
    siemens.set(20, 24, 105);

    test::TempDir dir;
    std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.str()), std::filesystem::copy_options::overwrite_existing);
    auto s = setupOf(loadConfig(dir.str()));
    s.machines.resize(2);
    saveSetup(loadConfig(dir.str()), s);
    test::QueueDispatcher ui;
    auto config = loadConfig(dir.str());
    config.simulation.historyDays = 0;
    config.mode = RunMode::Live;
    config.pollIntervalMs = 100;
    PlantSnapshotPtr last;
    Application app(config, dir.str(), ui);
    app.onSnapshot = [&](const auto& snapshot) { last = snapshot; };
    const auto save = [&](int id, const PlcMapping& m) {
        std::string error = "?";
        app.saveMapping(id, m, [&](const std::string& e) { error = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return error != "?"; }));
        return error;
    };
    app.start();
    auto wrong = siemensMap(siemens.url());
    wrong.total = "%MW2";  // indirizzo di un'altra marca
    EXPECT_NE(save(2, wrong).find("DB1.DBW10"), std::string::npos);
    ASSERT_EQ(save(1, schneiderMap(schneider.url())), "");
    ASSERT_EQ(save(2, siemensMap(siemens.url())), "");
    ASSERT_TRUE(ui.waitUntil([&] { return last && last->machines.size() == 2 && last->machines[0].status == MachineStatus::Running && last->machines[1].status == MachineStatus::Running && last->machines[0].activeAlarms == 2 && last->machines[1].activeAlarms == 2; }));
    EXPECT_DOUBLE_EQ(last->machines[0].speedPpm, 61.5);
    EXPECT_DOUBLE_EQ(last->machines[1].speedPpm, 30.5);
    EXPECT_EQ(app.config()->liveSourceName(), "Schneider Modbus + Siemens S7");
    app.stop();

    // Tutto resta nei file e passa intatto attraverso la rete.
    const auto stored = loadConfig(dir.str());
    EXPECT_EQ(stored.machines[0].protocol, "schneider_modbus");
    EXPECT_EQ(PlcDataProvider::nodes(stored.machines[0].schneider), PlcDataProvider::nodes(schneiderMap("")));
    EXPECT_EQ(PlcDataProvider::nodes(stored.machines[1].siemens), PlcDataProvider::nodes(siemensMap("")));
    EXPECT_EQ(setupOf(stored).machines[1].mapped, 8u);
    wire::Writer out;
    out(MachineMapping{stored.machines[1], 2, "M02", "siemens_s7"});
    const auto back = wire::Reader(out.data).value<MachineMapping>();
    EXPECT_EQ(back.siemens.good, "DB1.DBD6:DINT");
    EXPECT_EQ(back.siemens.endpointUrl, siemens.url());
}

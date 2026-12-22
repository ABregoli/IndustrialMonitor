#include "EipTestServer.h"  // prima di windows.h

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <optional>

#include "../TestSupport.h"
#include "auth/UserStore.h"
#include "communication/EtherNetIpClient.h"
#include "communication/PlcDataProvider.h"
#include "communication/PlcExplorer.h"
#include "core/Application.h"
#include "network/PlantServer.h"
#include "network/RemotePlant.h"
#include "network/SignIn.h"

using namespace im;
using test::EipServer;

namespace {
struct EtherNetIpDataProvider : PlcDataProvider {
    EtherNetIpDataProvider(const std::vector<MachineConfig>& machines, int timeoutMs)
        : PlcDataProvider(kPlcProtocols[1], machines, [=](const std::string& url) { return std::make_unique<EtherNetIpClient>(url, timeoutMs); }) {}
};

void fill(EipServer& s) {
    s.addUdt(1, "Zona_T", {{"Temperatura", EipServer::Real}, {"Attiva", EipServer::Bool}});
    s.addUdt(2, "Pressa_T", {{"Stato", EipServer::Dint}, {"Totali", EipServer::Dint}, {"Buoni", EipServer::Dint}, {"Velocita", EipServer::Real}, {"Riparo", EipServer::Bool},
                             {"Codici", EipServer::Dint, 4}, {"Zone", 0, 3, 1}});
    s.addTag("Pressa", 0, 2);
    s.addTag("Parola", EipServer::Int);
    s.addTag("Piccolo", EipServer::Sint);
    s.addTag("Flags", EipServer::Dword, 0, {2});
    s.addTag("Matrice", EipServer::Dint, 0, {2, 3});
    s.addTag("Program:Main.Stato", EipServer::Dint);
    s.addTag("__interno", EipServer::Dint);
}

MachineConfig eipMachine(int id, const std::string& url) {
    MachineConfig m;
    m.id = id;
    m.code = "M0" + std::to_string(id);
    m.protocol = "ethernet_ip";
    auto& e = m.ethernetIp;
    e.endpointUrl = url;
    e.status = "Pressa.Stato";
    e.total = "Pressa.Totali";
    e.good = "Pressa.Buoni";
    e.speed = "Pressa.Velocita";
    e.alarms = {{"Pressa.Riparo", 105}, {"Pressa.Codici{4}", 0}};
    return m;
}

const PlcClient::Node* named(const std::vector<PlcClient::Node>& nodes, const std::string& name) {
    const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.name == name; });
    return it == nodes.end() ? nullptr : &*it;
}

template <typename F>
std::string errorOf(F f) {
    try { f(); } catch (const std::exception& e) { return e.what(); }
    return "";
}
using Numbers = std::vector<double>;
}  // namespace

TEST(EtherNetIp, ReadsEveryKindOfTag) {
    EipServer plc;
    fill(plc);
    plc.set("Pressa.Totali", 123456);
    plc.set("Pressa.Velocita", 61.5);
    plc.set("Pressa.Riparo", 1);
    plc.set("Pressa.Codici[2]", 107);
    plc.set("Pressa.Zone[1].Temperatura", 180.25);
    plc.set("Parola", -32);  // ...1110 0000
    plc.set("Piccolo", -5);
    plc.set("Matrice[1][2]", 77);
    plc.set("Program:Main.Stato", 3);
    EtherNetIpClient c(plc.url(), 2000);
    c.connect({"Pressa.Totali", "", "Pressa.Velocita", "Pressa.Riparo", "Pressa.Codici[2]", "Pressa.Codici{4}", "Pressa.Zone[1].Temperatura", "Parola", "Parola.4", "Parola.5", "Piccolo", "Matrice[1,2]",
               "Program:Main.Stato", "Manca", "Pressa", "a&name=b"});
    for (int round = 0; round < 2; ++round) {
        const auto v = c.read();
        ASSERT_EQ(v.size(), 16u);
        const auto numbers = [&](std::size_t i) { EXPECT_EQ(v[i].error, "") << i; return v[i].numbers; };
        EXPECT_EQ(numbers(0), Numbers{123456.0 + round});
        EXPECT_FALSE(v[1].error.empty());
        EXPECT_EQ(numbers(2), Numbers{61.5});
        EXPECT_EQ(numbers(3), Numbers{1});
        EXPECT_EQ(numbers(4), Numbers{107});
        EXPECT_EQ(numbers(5), (Numbers{0, 0, 107, 0}));
        EXPECT_EQ(numbers(6), Numbers{180.25});
        EXPECT_EQ(numbers(7), Numbers{-32});
        EXPECT_EQ(numbers(8), Numbers{0});
        EXPECT_EQ(numbers(9), Numbers{1});
        EXPECT_EQ(numbers(10), Numbers{-5});
        EXPECT_EQ(numbers(11), Numbers{77});
        EXPECT_EQ(numbers(12), Numbers{3});
        EXPECT_NE(v[13].error.find("inesistente"), std::string::npos) << v[13].error;
        EXPECT_EQ(v[14].error, PlcClient::kNotNumeric);
        EXPECT_FALSE(v[15].error.empty());
        plc.set("Pressa.Totali", 123457);
    }
}

TEST(EtherNetIp, BrowsesProgramsStructuresAndArrays) {
    EipServer plc;
    fill(plc);
    plc.set("Pressa.Stato", 4);
    plc.set("Flags[1]", 8);
    EtherNetIpClient c(plc.url(), 2000);
    c.connect({});
    const auto root = c.browse("");
    ASSERT_EQ(root.size(), 6u);  // programma e cinque tag; quello interno resta nascosto
    EXPECT_EQ(root[0].id, "Program:Main");
    ASSERT_TRUE(named(root, "Pressa"));
    EXPECT_FALSE(named(root, "Pressa")->variable);
    EXPECT_EQ(named(root, "Parola")->value.numbers, Numbers{0});

    const auto program = c.browse("Program:Main");
    ASSERT_EQ(program.size(), 1u);
    EXPECT_EQ(program[0].id, "Program:Main.Stato");
    EXPECT_EQ(program[0].name, "Stato");

    const auto press = c.browse("Pressa");
    ASSERT_EQ(press.size(), 7u);
    EXPECT_EQ(press[0].id, "Pressa.Stato");
    EXPECT_EQ(press[0].value.numbers, Numbers{4});
    EXPECT_EQ(named(press, "Codici")->id, "Pressa.Codici{4}");
    EXPECT_EQ(named(press, "Codici")->value.numbers.size(), 4u);
    EXPECT_EQ(c.browse("Pressa.Codici{4}").at(3).id, "Pressa.Codici[3]");
    EXPECT_EQ(c.browse("Pressa.Zone").at(2).id, "Pressa.Zone[2]");
    EXPECT_EQ(c.browse("Pressa.Zone[2]").at(0).id, "Pressa.Zone[2].Temperatura");

    const auto flags = c.browse("Flags");
    ASSERT_EQ(flags.size(), 64u);
    EXPECT_EQ(flags[35].name, "[35]");
    EXPECT_EQ(flags[35].id, "Flags[1].3");
    EXPECT_EQ(flags[35].value.numbers, Numbers{1});
    EXPECT_EQ(flags[34].value.numbers, Numbers{0});
    EXPECT_EQ(c.browse("Matrice").at(5).id, "Matrice[1,2]");
    EXPECT_NE(errorOf([&] { c.browse("Pressa.Niente"); }), "");
    EXPECT_TRUE(c.connected());  // un nome sbagliato non chiude il collegamento
}

TEST(EtherNetIp, LongListsArriveInSeveralBlocks) {
    EipServer plc;
    for (int i = 0; i < 300; ++i) plc.addTag("Variabile_con_nome_lungo_" + std::to_string(i), EipServer::Dint);
    plc.set("Variabile_con_nome_lungo_299", 42);
    EtherNetIpClient c(plc.url(), 3000);
    c.connect({});
    const auto root = c.browse("");
    ASSERT_EQ(root.size(), 300u);
    EXPECT_EQ(named(root, "Variabile_con_nome_lungo_299")->value.numbers, Numbers{42});
}

TEST(EtherNetIp, FindsTheCpuAndExplainsAWrongSlot) {
    EipServer plc({.slot = 3});
    fill(plc);
    EtherNetIpClient wrong(plc.url(), 1000);
    wrong.connect({"Pressa.Stato"});
    const auto error = errorOf([&] { wrong.read(); });
    EXPECT_NE(error.find("slot"), std::string::npos) << error;
    EXPECT_FALSE(wrong.connected());
    EtherNetIpClient right(plc.url("1,3"), 1000);
    right.connect({"Pressa.Stato"});
    EXPECT_EQ(right.read().at(0).error, "");
}

TEST(EtherNetIp, WithoutATagListNamesCanStillBeWritten) {
    EipServer plc({.lists = false});
    fill(plc);
    EtherNetIpClient c(plc.url(), 1000);
    c.connect({});
    EXPECT_NE(errorOf([&] { c.browse(""); }).find("a mano"), std::string::npos);
    EXPECT_EQ(c.read({"Pressa.Stato"}).at(0).error, "");
}

TEST(EtherNetIp, MalformedTagListIsRefused) {
    EipServer plc({.brokenLists = true});
    fill(plc);
    EtherNetIpClient c(plc.url(), 1000);
    c.connect({});
    EXPECT_NE(errorOf([&] { c.browse(""); }).find("non valido"), std::string::npos);
    EXPECT_FALSE(c.connected());
}

TEST(EtherNetIp, AddressAndTagSyntax) {
    for (const char* ok : {"eip://10.0.0.5", "eip://plc-1:44818", "eip://10.0.0.5/1,3", "eip://10.0.0.5:2222/18,10.0.0.5"}) EXPECT_TRUE(EtherNetIpClient::validEndpoint(ok)) << ok;
    for (const char* bad : {"", "eip://", "10.0.0.5", "eip://a:0", "eip://a:x", "eip://a&plc=slc", "eip://a/1,0&name=x", "opc.tcp://a"}) EXPECT_FALSE(EtherNetIpClient::validEndpoint(bad)) << bad;
    for (const char* ok : {"Stato", "Pressa.Stato", "Program:Main.Stato", "V[1,2]", "V{8}", "Local:1:I.Data.0", "_a"}) EXPECT_TRUE(EtherNetIpClient::validNode(ok)) << ok;
    for (const char* bad : {"", "1a", "a b", "a&b=c", "V{0}", "V{x}", "V[1", "a..b", "a.", "ns=2;s=Stato", "@tags", "P.3{2}"}) EXPECT_FALSE(EtherNetIpClient::validNode(bad)) << bad;
}

TEST(EtherNetIpProvider, ReadsMachinesOnOneConnection) {
    EipServer plc;
    fill(plc);
    plc.set("Pressa.Totali", 40);
    plc.set("Pressa.Buoni", 38);
    plc.set("Pressa.Velocita", 30);
    plc.set("Pressa.Riparo", 1);
    plc.set("Pressa.Codici[0]", 107);
    auto wrong = eipMachine(2, plc.url());
    wrong.ethernetIp.total = "Pressa.Inesistente";
    EtherNetIpDataProvider p({eipMachine(1, plc.url()), wrong}, 2000);
    p.connect();
    const auto s = p.read();
    ASSERT_EQ(s.samples.size(), 2u);
    EXPECT_TRUE(s.samples[0].online);
    EXPECT_EQ(s.samples[0].status, MachineStatus::Running);
    EXPECT_EQ(s.samples[0].totalCount, 40u);
    EXPECT_EQ(s.samples[0].scrapCount, 2u);
    EXPECT_DOUBLE_EQ(s.samples[0].speedPpm, 30);
    ASSERT_EQ(s.samples[0].alarms.size(), 2u);
    EXPECT_EQ(s.samples[0].alarms[0].code, 105);
    EXPECT_EQ(s.samples[0].alarms[1].code, 107);
    EXPECT_FALSE(s.samples[1].online);
    EXPECT_EQ(plc.connectionsOpened(), 1);
}

TEST(EtherNetIpProvider, RecoversWhenThePlcComesBack) {
    auto plc = std::make_unique<EipServer>();
    fill(*plc);
    const auto port = plc->port();
    EtherNetIpDataProvider p({eipMachine(1, plc->url())}, 500);
    p.connect();
    EXPECT_TRUE(p.read().samples[0].online);
    plc.reset();
    EXPECT_NE(errorOf([&] { for (int i = 0; i < 5; ++i) p.read(); }), "");
    EXPECT_NE(errorOf([&] { p.connect(); }), "");
    plc = std::make_unique<EipServer>(EipServer::Options{.port = port});
    fill(*plc);
    bool online = false;
    for (int i = 0; i < 40 && !online; ++i) {
        if (errorOf([&] { p.connect(); online = p.read().samples.at(0).online; }).size()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    EXPECT_TRUE(online);
}

TEST(EtherNetIpProvider, RejectsTheWrongProtocolNamingTheMachine) {
    auto m = eipMachine(1, "opc.tcp://plc:4840");
    m.ethernetIp.status = m.ethernetIp.total = m.ethernetIp.good = "ns=2;s=A";
    m.ethernetIp.speed.clear();
    m.ethernetIp.alarms.clear();
    const auto error = errorOf([&] { EtherNetIpDataProvider p({m}, 500); });
    EXPECT_NE(error.find("M01.ethernetip"), std::string::npos) << error;
    auto bad = eipMachine(1, "eip://plc");
    bad.ethernetIp.status = "a b";
    EXPECT_NE(errorOf([&] { EtherNetIpDataProvider p({bad}, 500); }), "");
}

namespace {
struct EipMappingTest : ::testing::Test {
    test::TempDir dir;
    test::QueueDispatcher ui;
    EipServer plc;
    AppConfig config;

    void SetUp() override {
        fill(plc);
        plc.set("Pressa.Totali", 40);
        plc.set("Pressa.Buoni", 38);
        std::filesystem::create_directory(pathFromUtf8(dir.file("config")));
        std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.file("config")));
        config = loadConfig(dir.file("config"));
        config.simulation.historyDays = 0;
        config.pollIntervalMs = 50;
    }
    std::string save(PlantService& s, int id, const PlcMapping& m) {
        std::optional<std::string> result;
        s.saveMapping(id, m, [&](const std::string& e) { result = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return result.has_value(); }));
        return result.value_or("nessuna risposta");
    }
};
}  // namespace

TEST_F(EipMappingTest, SavedMappingIsUsedAtOnce) {
    config.mode = RunMode::Live;
    PlantSnapshotPtr last;
    Application app(config, dir.str(), ui);
    app.onSnapshot = [&](PlantSnapshotPtr s) { last = s; };
    app.start();
    auto m = eipMachine(1, plc.url()).ethernetIp;
    m.statusMap = {{0, MachineStatus::Maintenance}, {3, MachineStatus::Running}};
    ASSERT_EQ(save(app, 1, m), "");
    EXPECT_TRUE(ui.waitUntil([&] {
        if (!last) return false;
        for (const auto& x : last->machines) if (x.machineId == 1) return x.status == MachineStatus::Maintenance;
        return false;
    }));
    app.stop();

    const auto stored = loadConfig(dir.file("config"));
    EXPECT_EQ(stored.machines[0].protocol, "ethernet_ip");
    EXPECT_EQ(PlcDataProvider::nodes(stored.machines[0].ethernetIp), PlcDataProvider::nodes(m));
    EXPECT_EQ(stored.machines[0].ethernetIp.statusMap, m.statusMap);
    EXPECT_EQ(stored.machines[0].ethernetIp.endpointUrl, plc.url());
    EXPECT_NE(stored.machines[1].protocol, "ethernet_ip");
    EXPECT_NE(stored.liveSourceName().find("EtherNet/IP"), std::string::npos);
}

TEST_F(EipMappingTest, WorksThroughTheServer) {
    struct Inline : IUiDispatcher { void post(std::function<void()> f) override { f(); } } direct;
    UserStore users(dir.file("users.db"), 1000);
    users.save({0, "capo", "Capo", Role::Administrator}, "password-capo");
    users.save({0, "manut", "Manutentore", Role::Maintainer}, "password-manut");
    Application app(config, dir.str(), direct);
    PlantServer server(app, users, ServerIdentity::loadOrCreate(dir.file("server.pem")), {"127.0.0.1", 0, 8});
    app.start();
    auto r = remoteLogin({"127.0.0.1", server.port()}, server.fingerprint(), "manut", "password-manut", config);
    ASSERT_EQ(r.status, RemoteLogin::Status::Ok) << r.message;
    RemotePlant p(std::move(r.session), config, dir.str(), ui);
    p.start();
    std::vector<PlcClient::Node> nodes;
    std::string error = "nessuna risposta";
    p.browsePlc(plc.url(), "Pressa", [&](auto n, const std::string& e) { nodes = std::move(n); error = e; });
    EXPECT_TRUE(ui.waitUntil([&] { return error.empty(); })) << error;
    EXPECT_EQ(nodes.size(), 7u);
    const auto m = eipMachine(1, plc.url()).ethernetIp;
    EXPECT_EQ(save(p, 1, m), "");
    std::vector<MachineMapping> mappings;
    p.requestMappings([&](auto v, const std::string&) { mappings = std::move(v); });
    ASSERT_TRUE(ui.waitUntil([&] { return !mappings.empty(); }));
    EXPECT_EQ(mappings[0].protocol, "ethernet_ip");
    EXPECT_EQ(PlcDataProvider::nodes(mappings[0].ethernetIp), PlcDataProvider::nodes(m));
    p.stop();
    server.stop();
    app.stop();
}

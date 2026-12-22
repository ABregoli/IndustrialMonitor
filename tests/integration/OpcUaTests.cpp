#include "OpcUaTestServer.h"

#include <fstream>
#include <future>
#include <optional>

#include "../TestSupport.h"
#include "communication/AcquisitionService.h"
#include "communication/CompositeDataProvider.h"
#include "communication/PlcDataProvider.h"
#include "communication/PlcExplorer.h"
#include "core/Application.h"
#include "network/PlantServer.h"
#include "network/RemotePlant.h"

using namespace im;
using test::OpcUaServer, test::ServerOptions, test::kNamespace, test::freePort;

namespace {
struct OpcUaDataProvider : PlcDataProvider {
    OpcUaDataProvider(const std::vector<MachineConfig>& machines, const OpcUaClient::Options& options)
        : PlcDataProvider(kPlcProtocols[0], machines, [&](const std::string& url) { return std::make_unique<OpcUaClient>(url, options); }) {}
};

std::string node(const std::string& name) { return std::string("nsu=") + kNamespace + ";s=" + name; }

MachineConfig opcuaMachine(int id, const std::string& url) {
    auto m = test::machine(id);
    m.protocol = "opc_ua";
    m.opcua.endpointUrl = url;
    m.opcua.status = node("M01.Status");
    m.opcua.total = node("M01.Total");
    m.opcua.good = node("M01.Good");
    m.opcua.speed = node("M01.Speed");
    m.opcua.cycle = node("M01.Cycle");
    m.opcua.alarms = {{node("M01.Jam"), 105}};
    return m;
}

OpcUaClient::Options options(int timeoutMs = 2000) {
    OpcUaClient::Options o;
    o.timeoutMs = timeoutMs;
    return o;
}

OpcUaClient::Options secureOptions(const test::TempDir& pki) {
    auto o = options(5000);
    o.securityMode = "SignAndEncrypt";
    o.pkiDirectory = pki.str();
    return o;
}

// Sposta in trusted il certificato rifiutato, come farebbe l'utente.
int trustRejected(const test::TempDir& pki) {
    int moved = 0;
    const auto root = pathFromUtf8(pki.str());
    if (!std::filesystem::exists(root / "rejected")) return 0;
    for (const auto& e : std::filesystem::directory_iterator(root / "rejected")) {
        std::filesystem::rename(e.path(), root / "trusted" / e.path().filename());
        ++moved;
    }
    return moved;
}

std::string connectError(IDataProvider& p) {
    try {
        p.connect();
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

// Motivo del rifiuto: il provider lo scrive solo nel log.
std::string clientError(const OpcUaServer& server, const OpcUaClient::Options& o) {
    try {
        OpcUaClient(server.url(), o).connect({});
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

testing::AssertionResult mentions(const std::string& text, const std::string& expected) {
    return text.find(expected) != std::string::npos ? testing::AssertionSuccess() : testing::AssertionFailure() << "'" << text << "' senza " << expected;
}

using Value = PlcClient::Value;
std::vector<Value> values(double status, double total, double good) {
    const Value none{{}, "nodo non configurato"};
    return {Value{{status}, {}}, none, Value{{total}, {}}, Value{{good}, {}}, none, Value{{10}, {}}, Value{{5}, {}}, Value{{0}, {}}};
}

class FakeProvider : public IDataProvider {
public:
    FakeProvider(int id, std::atomic<bool>& up) : id_(id), up_(up) {}
    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override { return "Fake" + std::to_string(id_); }
    void connect() override { if (!up_) throw std::runtime_error("spento"); }
    void disconnect() override {}
    AcquisitionSnapshot read() override {
        if (!up_) throw std::runtime_error("perso");
        MachineSample s;
        s.machineId = id_;
        s.online = true;
        return {timeutil::now(), true, {s}};
    }

private:
    int id_;
    std::atomic<bool>& up_;
};
}  // namespace

TEST(OpcUa, ReadsAndDecodesMachine) {
    OpcUaServer server;
    server.set<UA_Int32>("M01.Status", 3, UA_TYPES_INT32);
    server.set<UA_UInt32>("M01.Total", 502, UA_TYPES_UINT32);
    server.set<UA_UInt32>("M01.Good", 500, UA_TYPES_UINT32);
    server.set<UA_Boolean>("M01.Jam", true, UA_TYPES_BOOLEAN);
    server.setCodes("M01.Codes", {113, 0, 105, 0});
    auto m = opcuaMachine(1, server.url());
    m.opcua.alarms.push_back({node("M01.Codes"), 0});
    OpcUaDataProvider p({m}, options());
    p.connect();
    const auto s = p.read();
    ASSERT_EQ(s.samples.size(), 1u);
    const auto& x = s.samples[0];
    EXPECT_TRUE(x.online);
    EXPECT_EQ(x.status, MachineStatus::Warning);
    EXPECT_EQ(x.totalCount, 502u);
    EXPECT_EQ(x.goodCount, 500u);
    EXPECT_EQ(x.scrapCount, 2u);  // ricavato dagli altri due
    EXPECT_DOUBLE_EQ(x.speedPpm, 12.5);
    EXPECT_DOUBLE_EQ(x.lastCycleSec, 4.8);
    ASSERT_EQ(x.alarms.size(), 2u);  // il codice ripetuto conta una volta
    EXPECT_EQ(x.alarms[0].code, 105);
    EXPECT_EQ(x.alarms[1].code, 113);
}

TEST(OpcUa, BadQualityOrMissingNodeAffectsOnlyThatMachine) {
    OpcUaServer server;
    auto wrong = opcuaMachine(2, server.url());
    wrong.opcua.total = node("M99.Inesistente");
    auto indexed = opcuaMachine(3, server.url());
    indexed.opcua.status = "ns=2;s=M01.Status";
    OpcUaDataProvider p({opcuaMachine(1, server.url()), wrong, indexed}, options());
    p.connect();
    auto s = p.read();
    EXPECT_TRUE(s.samples[0].online);
    EXPECT_FALSE(s.samples[1].online);
    EXPECT_TRUE(s.samples[2].online);
    server.setBad("M01.Good");
    EXPECT_FALSE(p.read().samples[0].online);
    server.set<UA_UInt32>("M01.Good", 1, UA_TYPES_UINT32);
    EXPECT_TRUE(p.read().samples[0].online);
}

TEST(OpcUa, OneUnreachableServerDoesNotStopTheOthers) {
    OpcUaServer server;
    OpcUaDataProvider p({opcuaMachine(1, server.url()), opcuaMachine(2, "opc.tcp://127.0.0.1:1")}, options(500));
    p.connect();
    const auto s = p.read();
    ASSERT_EQ(s.samples.size(), 2u);
    for (const auto& x : s.samples) EXPECT_EQ(x.online, x.machineId == 1);
}

TEST(OpcUa, RespectsTheServerReadLimit) {
    OpcUaServer server({.maxNodesPerRead = 5});
    std::vector<MachineConfig> machines;
    for (int i = 1; i <= 20; ++i) machines.push_back(opcuaMachine(i, server.url()));
    OpcUaDataProvider p(machines, options());
    p.connect();
    const auto s = p.read();
    ASSERT_EQ(s.samples.size(), 20u);
    for (const auto& x : s.samples) EXPECT_TRUE(x.online);
}

TEST(OpcUa, KeepsReadingWhileTheChannelIsRenewed) {
    OpcUaServer server({.channelLifetimeMs = 1000});
    OpcUaDataProvider p({opcuaMachine(1, server.url())}, options());
    p.connect();
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(p.read().samples[0].online);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

TEST(OpcUa, ReconnectsAfterTheServerComesBack) {
    auto server = std::make_unique<OpcUaServer>();
    const auto port = server->port();
    std::atomic<int> state{-1};
    AcquisitionService a(std::make_unique<OpcUaDataProvider>(std::vector{opcuaMachine(1, server->url())}, options(500)), {50, 50, 200},
                         [&](AcquisitionSnapshot s) { state = s.connected ? 1 : 0; });
    const auto waitFor = [&](int wanted) {
        for (int i = 0; i < 1000 && state != wanted; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return state == wanted;
    };
    EXPECT_TRUE(waitFor(1));
    server.reset();
    EXPECT_TRUE(waitFor(0));
    server = std::make_unique<OpcUaServer>(ServerOptions{}, port);
    EXPECT_TRUE(waitFor(1));
    a.stop();
}

TEST(OpcUaSecurity, EncryptedServerMustBeTrustedFirst) {
    test::TempDir pki;
    auto server = std::make_unique<OpcUaServer>(ServerOptions{.secureOnly = true});
    const auto url = server->url();
    const auto port = server->port();
    OpcUaDataProvider p({opcuaMachine(1, url)}, secureOptions(pki));
    EXPECT_TRUE(mentions(clientError(*server, secureOptions(pki)), "BadCertificateUntrusted"));
    ASSERT_EQ(trustRejected(pki), 1);
    ASSERT_EQ(connectError(p), "");  // senza riavviare il programma
    EXPECT_TRUE(p.read().samples[0].online);

    // Un altro server allo stesso indirizzo ha un certificato diverso.
    p.disconnect();
    server.reset();
    server = std::make_unique<OpcUaServer>(ServerOptions{.secureOnly = true}, port);
    EXPECT_TRUE(mentions(clientError(*server, secureOptions(pki)), "BadCertificate"));
    EXPECT_FALSE(connectError(p).empty());
}

TEST(OpcUaSecurity, SignAndAllPoliciesWork) {
    test::TempDir pki;
    OpcUaServer server({.secureOnly = true});
    auto o = secureOptions(pki);
    { OpcUaDataProvider first({opcuaMachine(1, server.url())}, o); connectError(first); }
    ASSERT_EQ(trustRejected(pki), 1);
    for (const char* policy : {"Basic256Sha256", "Aes128_Sha256_RsaOaep", "Aes256_Sha256_RsaPss"})
        for (const char* mode : {"Sign", "SignAndEncrypt"}) {
            o.securityPolicy = policy;
            o.securityMode = mode;
            OpcUaDataProvider p({opcuaMachine(1, server.url())}, o);
            EXPECT_EQ(connectError(p), "") << policy << " " << mode;
        }
}

TEST(OpcUaSecurity, UnencryptedClientIsRefusedByASecureServer) {
    OpcUaServer server({.secureOnly = true});
    EXPECT_TRUE(mentions(clientError(server, options()), "Bad"));
}

TEST(OpcUaSecurity, UsernameAndPassword) {
    test::TempDir pki;
    OpcUaServer server({.secureOnly = true, .login = true});
    auto o = secureOptions(pki);
    o.username = "monitor";
    o.password = "segreta";
    OpcUaDataProvider good({opcuaMachine(1, server.url())}, o);
    connectError(good);
    ASSERT_EQ(trustRejected(pki), 1);
    EXPECT_EQ(connectError(good), "");
    EXPECT_TRUE(good.read().samples[0].online);
    o.password = "sbagliata";
    EXPECT_TRUE(mentions(clientError(server, o), "BadUserAccessDenied"));
    o.username.clear();
    EXPECT_TRUE(mentions(clientError(server, o), "BadIdentityTokenRejected"));
}

TEST(OpcUaSecurity, PasswordIsNeverSentInClear) {
    test::TempDir pki;
    OpcUaServer server({.login = true});  // nessun certificato: la password viaggerebbe in chiaro
    auto o = secureOptions(pki);
    o.securityMode = "None";
    o.username = "monitor";
    o.password = "segreta";
    EXPECT_TRUE(mentions(clientError(server, o), "BadIdentityTokenRejected"));
}

TEST(OpcUaDecode, StatusMapAndInvalidValues) {
    auto m = opcuaMachine(1, "opc.tcp://plc:4840");
    EXPECT_EQ(PlcDataProvider::decode(m.opcua, m.id, values(0, 5, 4).data()).status, MachineStatus::Running);
    EXPECT_THROW(PlcDataProvider::decode(m.opcua, m.id, values(9, 5, 4).data()), std::runtime_error);
    EXPECT_THROW(PlcDataProvider::decode(m.opcua, m.id, values(0, -5, 4).data()), std::runtime_error);
    m.opcua.statusMap = {{10, MachineStatus::Running}, {20, MachineStatus::Stopped}};
    EXPECT_EQ(PlcDataProvider::decode(m.opcua, m.id, values(20, 5, 4).data()).status, MachineStatus::Stopped);
    EXPECT_THROW(PlcDataProvider::decode(m.opcua, m.id, values(0, 5, 4).data()), std::runtime_error);
    auto unreadableAlarm = values(10, 5, 4);
    unreadableAlarm[7] = {{}, "BadNodeIdUnknown"};
    EXPECT_THROW(PlcDataProvider::decode(m.opcua, m.id, unreadableAlarm.data()), std::runtime_error);
    auto unreadableSpeed = values(10, 5, 4);
    unreadableSpeed[5] = {{}, "BadNodeIdUnknown"};
    EXPECT_TRUE(PlcDataProvider::decode(m.opcua, m.id, unreadableSpeed.data()).online);
}

TEST(OpcUaDecode, IncompleteConfigurationNamesTheMachine) {
    const auto rejected = [](auto change) {
        auto m = opcuaMachine(1, "opc.tcp://plc:4840");
        change(m.opcua);
        try {
            OpcUaDataProvider p({m}, options());
            return false;
        } catch (const std::runtime_error& e) {
            return std::string(e.what()).find("M01") != std::string::npos;
        }
    };
    EXPECT_FALSE(rejected([](PlcMapping&) {}));
    EXPECT_TRUE(rejected([](PlcMapping& o) { o.endpointUrl = "plc:4840"; }));
    EXPECT_TRUE(rejected([](PlcMapping& o) { o.status.clear(); }));
    EXPECT_TRUE(rejected([](PlcMapping& o) { o.good.clear(); }));
    EXPECT_TRUE(rejected([](PlcMapping& o) { o.speed = "velocita"; }));
}

TEST(CompositeProvider, OneSourceCanFailAndRecover) {
    std::atomic<bool> first{true}, second{false};
    std::vector<std::unique_ptr<IDataProvider>> v;
    v.push_back(std::make_unique<FakeProvider>(1, first));
    v.push_back(std::make_unique<FakeProvider>(2, second));
    CompositeDataProvider p(std::move(v));
    EXPECT_EQ(p.name(), "Fake1 + Fake2");
    p.connect();
    EXPECT_EQ(p.read().samples.size(), 1u);
    second = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));  // attesa minima fra i tentativi
    EXPECT_EQ(p.read().samples.size(), 2u);
    first = second = false;
    EXPECT_THROW(p.read(), std::runtime_error);
    EXPECT_THROW(p.connect(), std::runtime_error);
}

TEST(OpcUaApplication, LiveDataReachesTheDashboard) {
    test::TempDir dir;
    test::QueueDispatcher ui;
    std::filesystem::create_directory(pathFromUtf8(dir.file("config")));
    std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.file("config")));
    OpcUaServer server;
    auto config = loadConfig(dir.file("config"));
    config.mode = RunMode::Live;
    config.liveProtocol = "opc_ua";
    config.pollIntervalMs = 50;
    config.machines = {opcuaMachine(1, server.url())};
    PlantSnapshotPtr last;
    Application app(config, dir.str(), ui);
    app.onSnapshot = [&](PlantSnapshotPtr s) { last = s; };
    app.start();
    UA_UInt32 n = 0;
    EXPECT_TRUE(ui.waitUntil([&] {
        ++n;
        server.set<UA_UInt32>("M01.Total", n / 10, UA_TYPES_UINT32);
        server.set<UA_UInt32>("M01.Good", n / 10, UA_TYPES_UINT32);
        return last && last->connected && last->plantShift.total > 5;
    }));
    ASSERT_TRUE(last);
    EXPECT_EQ(last->source, "OPC UA");
    EXPECT_EQ(last->machines[0].status, MachineStatus::Running);
    app.stop();
}

// ---- Esplorazione e mappatura ------------------------------------------------

TEST(OpcUaBrowse, ListsFoldersAndVariablesWithStableIdentifiers) {
    OpcUaServer server;
    server.addFolder("Pressa", {"Stato", "Pezzi"});
    server.set<UA_Int32>("Pressa.Stato", 7, UA_TYPES_INT32);
    OpcUaClient c(server.url(), options());
    c.connect({});
    const auto root = c.browse("");
    ASSERT_EQ(root.size(), 7u);  // 6 variabili e una cartella; i nodi interni del server non compaiono
    EXPECT_EQ(root[0].name, "Pressa");
    EXPECT_FALSE(root[0].variable);
    EXPECT_EQ(root[0].id, node("Pressa"));
    const auto inside = c.browse(root[0].id);
    ASSERT_EQ(inside.size(), 2u);
    EXPECT_EQ(inside[1].name, "Stato");
    EXPECT_EQ(inside[1].id, node("Pressa.Stato"));
    EXPECT_EQ(inside[1].value.numbers, std::vector<double>{7});
    const auto read = c.read({inside[1].id, "", node("Assente"), "non valido"});
    ASSERT_EQ(read.size(), 4u);
    EXPECT_EQ(read[0].numbers, std::vector<double>{7});
    for (int i : {1, 2, 3}) EXPECT_FALSE(read[static_cast<std::size_t>(i)].error.empty()) << i;
    EXPECT_THROW(c.browse("non valido"), std::runtime_error);
}

TEST(OpcUaBrowse, LargeFoldersArePagedAndLimited) {
    OpcUaServer server({.maxNodesPerRead = 300});
    std::vector<std::string> names;
    for (int i = 0; i < 2300; ++i) names.push_back("V" + std::to_string(10000 + i));
    server.addFolder("Grande", names);
    names.resize(1200);
    server.addFolder("Media", names);
    OpcUaClient c(server.url(), options(10000));
    c.connect({});
    const auto medium = c.browse(node("Media"));
    ASSERT_EQ(medium.size(), 1200u);
    EXPECT_EQ(medium.back().name, "V11199");
    EXPECT_TRUE(medium.back().value.error.empty());
    EXPECT_EQ(c.browse(node("Grande")).size(), PlcClient::kMaxChildren);
    EXPECT_EQ(c.browse("").size(), 8u);  // il collegamento resta utilizzabile
}

TEST(OpcUaBrowse, ExplorerReportsErrorsAndReconnects) {
    PlcExplorer explorer([](const std::string& url) { return createPlcClient(url, [] { return options(1000); }, 1000); }, 100);
    const auto browse = [&](const std::string& url) {
        std::promise<std::pair<std::size_t, std::string>> p;
        explorer.browse(url, "", [&](std::vector<PlcClient::Node> n, const std::string& e) { p.set_value({n.size(), e}); });
        return p.get_future().get();
    };
    EXPECT_FALSE(browse("http://plc").second.empty());
    const auto port = freePort();
    const auto url = "opc.tcp://127.0.0.1:" + std::to_string(port);
    EXPECT_FALSE(browse(url).second.empty());
    for (int i = 0; i < 2; ++i) {
        OpcUaServer server({}, port);
        EXPECT_EQ(browse(url), (std::pair<std::size_t, std::string>{6, ""}));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));  // chiusura per inutilizzo
        EXPECT_EQ(browse(url).first, 6u);
    }
}

TEST(PlcMappingTest, StatusCodes) {
    std::string error;
    const auto defaults = PlcDataProvider::statusCodes({});
    EXPECT_EQ(PlcDataProvider::parseStatusCodes(defaults, error).at(0), MachineStatus::Running);
    const std::map<int, MachineStatus> map{{1, MachineStatus::Running}, {5, MachineStatus::Running}, {-2, MachineStatus::Alarm}};
    const auto codes = PlcDataProvider::statusCodes(map);
    EXPECT_EQ(codes[0], "1, 5");
    EXPECT_EQ(PlcDataProvider::parseStatusCodes(codes, error), map);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(PlcDataProvider::parseStatusCodes({}, error).size(), static_cast<std::size_t>(kStatusCount));
    for (const PlcDataProvider::StatusCodes& bad : {PlcDataProvider::StatusCodes{"1", "1"}, {"uno"}, {"1.5"}, {"99999999999"}}) {
        EXPECT_TRUE(PlcDataProvider::parseStatusCodes(bad, error).empty());
        EXPECT_FALSE(error.empty());
    }
}

namespace {
struct MappingTest : ::testing::Test {
    test::TempDir dir;
    test::QueueDispatcher ui;
    OpcUaServer plc;
    AppConfig config;

    void SetUp() override {
        std::filesystem::create_directory(pathFromUtf8(dir.file("config")));
        std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.file("config")));
        config = loadConfig(dir.file("config"));
        config.simulation.historyDays = 0;
        config.pollIntervalMs = 50;
        plc.set<UA_UInt32>("M01.Total", 40, UA_TYPES_UINT32);
        plc.set<UA_UInt32>("M01.Good", 38, UA_TYPES_UINT32);
    }
    std::string save(PlantService& s, int id, const PlcMapping& m) {
        std::optional<std::string> result;
        s.saveMapping(id, m, [&](const std::string& e) { result = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return result.has_value(); }));
        return result.value_or("nessuna risposta");
    }
};
}  // namespace

TEST_F(MappingTest, SavedMappingIsUsedAtOnceAndPreservesTheFile) {
    config.mode = RunMode::Live;
    PlantSnapshotPtr last;
    Application app(config, dir.str(), ui);
    app.onSnapshot = [&](PlantSnapshotPtr s) { last = s; };
    app.start();
    auto m = opcuaMachine(1, plc.url()).opcua;
    m.statusMap = {{0, MachineStatus::Maintenance}, {3, MachineStatus::Running}};
    auto broken = m;
    broken.status.clear();
    EXPECT_FALSE(save(app, 1, broken).empty());
    EXPECT_FALSE(save(app, 999, m).empty());
    EXPECT_EQ(loadConfig(dir.file("config")).machines[0].opcua.status, "");
    ASSERT_EQ(save(app, 1, m), "");
    EXPECT_TRUE(ui.waitUntil([&] {
        if (!last) return false;
        for (const auto& x : last->machines) if (x.machineId == 1) return x.status == MachineStatus::Maintenance;
        return false;
    }));
    app.stop();

    const auto stored = loadConfig(dir.file("config"));
    ASSERT_EQ(stored.machines.size(), config.machines.size());
    const auto& a = stored.machines[0];
    EXPECT_EQ(a.name, config.machines[0].name);
    EXPECT_EQ(a.protocol, "opc_ua");
    EXPECT_EQ(PlcDataProvider::nodes(a.opcua), PlcDataProvider::nodes(m));
    EXPECT_EQ(a.opcua.statusMap, m.statusMap);
    EXPECT_EQ(a.opcua.alarms.at(0).code, 105);
    EXPECT_NE(stored.machines[1].protocol, "opc_ua");
}

TEST_F(MappingTest, WorksThroughTheServerForMaintainersOnly) {
    struct Inline : IUiDispatcher { void post(std::function<void()> f) override { f(); } } direct;
    UserStore users(dir.file("users.db"), 1000);
    users.save({0, "capo", "Capo", Role::Administrator}, "password-capo");
    users.save({0, "manut", "Manutentore", Role::Maintainer}, "password-manut");
    users.save({0, "oper", "Operatore", Role::Operator}, "password-oper");
    Application app(config, dir.str(), direct);
    PlantServer server(app, users, ServerIdentity::loadOrCreate(dir.file("server.pem")), {"127.0.0.1", 0, 8});
    app.start();
    const auto client = [&](const std::string& name) {
        auto r = remoteLogin({"127.0.0.1", server.port()}, server.fingerprint(), name, "password-" + name, config);
        EXPECT_EQ(r.status, RemoteLogin::Status::Ok) << r.message;
        auto p = std::make_unique<RemotePlant>(std::move(r.session), config, dir.str(), ui);
        p->start();
        return p;
    };
    const auto m = opcuaMachine(1, plc.url()).opcua;
    {
        auto p = client("manut");
        std::vector<PlcClient::Node> nodes;
        std::string error = "nessuna risposta";
        p->browsePlc(plc.url(), "", [&](auto n, const std::string& e) { nodes = std::move(n); error = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return error.empty(); })) << error;
        EXPECT_EQ(nodes.size(), 6u);
        std::vector<PlcClient::Value> values;
        p->readPlc(plc.url(), {node("M01.Total"), "x"}, [&](auto v, const std::string&) { values = std::move(v); });
        ASSERT_TRUE(ui.waitUntil([&] { return values.size() == 2; }));
        EXPECT_EQ(values[0].numbers, std::vector<double>{40});
        EXPECT_FALSE(values[1].error.empty());
        EXPECT_EQ(save(*p, 1, m), "");
        std::vector<MachineMapping> mappings;
        p->requestMappings([&](auto v, const std::string&) { mappings = std::move(v); });
        ASSERT_TRUE(ui.waitUntil([&] { return !mappings.empty(); }));
        EXPECT_EQ(mappings[0].protocol, "opc_ua");
        EXPECT_EQ(PlcDataProvider::nodes(mappings[0].opcua), PlcDataProvider::nodes(m));
        p->stop();
    }
    {
        auto p = client("oper");
        std::string browse, list;
        p->browsePlc(plc.url(), "", [&](auto, const std::string& e) { browse = e; });
        p->requestMappings([&](auto v, const std::string& e) { EXPECT_TRUE(v.empty()); list = e; });
        EXPECT_TRUE(ui.waitUntil([&] { return !browse.empty() && !list.empty(); }));
        EXPECT_NE(save(*p, 1, m), "");
        p->stop();
    }
    server.stop();
    app.stop();
}

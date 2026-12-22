#include <winsock2.h>
#include <ws2tcpip.h>

#include <gtest/gtest.h>
#include <open62541/plugin/accesscontrol_default.h>
#include <open62541/plugin/certificategroup_default.h>
#include <open62541/plugin/create_certificate.h>
#include <open62541/server.h>
#include <open62541/server_config_default.h>

#include <atomic>
#include <fstream>

#include "../TestSupport.h"
#include "communication/AcquisitionService.h"
#include "communication/CompositeDataProvider.h"
#include "communication/OpcUaDataProvider.h"
#include "core/Application.h"

using namespace im;

namespace {
constexpr const char* kNamespace = "urn:test:plant";

UA_String ua(const char* s) { return UA_STRING(const_cast<char*>(s)); }

std::uint16_t freePort() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    int len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    closesocket(s);
    WSACleanup();
    return ntohs(a.sin_port);
}

struct ServerOptions {
    bool secureOnly = false;  // solo endpoint cifrati, con certificato generato all'avvio
    bool login = false;       // solo utente "monitor" con password "segreta"
    int maxNodesPerRead = 0;
    int channelLifetimeMs = 0;
};

// Server OPC UA reale (open62541) su localhost, con i nodi della macchina M01.
class OpcUaServer {
public:
    explicit OpcUaServer(ServerOptions o = {}, std::uint16_t port = freePort()) : port_(port) {
        server_ = UA_Server_new();
        auto* c = UA_Server_getConfig(server_);
        c->logging->clear = nullptr;
        c->logging->log = [](void*, UA_LogLevel, UA_LogCategory, const char*, va_list) {};
        UA_StatusCode code = UA_STATUSCODE_GOOD;
        if (o.secureOnly) {
            UA_ByteString key{}, certificate{};
            const UA_String subject[] = {ua("O=Test"), ua("CN=Test Server")}, names[] = {ua("DNS:localhost"), ua("URI:urn:test:server")};
            UA_UInt16 bits = 2048;
            UA_KeyValuePair pair{};
            pair.key = UA_QUALIFIEDNAME(0, const_cast<char*>("key-size-bits"));
            UA_Variant_setScalar(&pair.value, &bits, &UA_TYPES[UA_TYPES_UINT16]);
            UA_KeyValueMap parameters{1, &pair};
            code |= UA_CreateCertificate(c->logging, subject, 2, names, 2, UA_CERTIFICATEFORMAT_DER, &parameters, &key, &certificate);
            code |= UA_ServerConfig_setDefaultWithSecureSecurityPolicies(c, port, &certificate, &key, nullptr, 0, nullptr, 0, nullptr, 0);
            acceptAnyClient(c);
            // Come i server reali: senza cifratura si puo' solo chiedere l'elenco degli endpoint.
            code |= UA_ServerConfig_addSecurityPolicyNone(c, &certificate);
            c->securityPolicyNoneDiscoveryOnly = true;
            UA_String_clear(&c->applicationDescription.applicationUri);
            c->applicationDescription.applicationUri = UA_STRING_ALLOC("urn:test:server");
            UA_ByteString_clear(&key);
            UA_ByteString_clear(&certificate);
        } else {
            code |= UA_ServerConfig_setMinimal(c, port, nullptr);
        }
        if (o.login || o.secureOnly) {
            const UA_UsernamePasswordLogin user{ua("monitor"), ua("segreta")};
            if (c->accessControl.clear) c->accessControl.clear(&c->accessControl);
            code |= UA_AccessControl_default(c, !o.login, nullptr, 1, &user);
        }
        c->maxNodesPerRead = static_cast<UA_UInt32>(o.maxNodesPerRead);
        if (o.channelLifetimeMs) c->maxSecurityTokenLifetime = static_cast<UA_UInt32>(o.channelLifetimeMs);
        ns_ = UA_Server_addNamespace(server_, kNamespace);
        set<UA_Int32>("M01.Status", 0, UA_TYPES_INT32);
        set<UA_UInt32>("M01.Total", 0, UA_TYPES_UINT32);
        set<UA_UInt32>("M01.Good", 0, UA_TYPES_UINT32);
        set<UA_Float>("M01.Speed", 12.5f, UA_TYPES_FLOAT);
        set<UA_Double>("M01.Cycle", 4.8, UA_TYPES_DOUBLE);
        set<UA_Boolean>("M01.Jam", false, UA_TYPES_BOOLEAN);
        code |= UA_Server_run_startup(server_);
        if (code != UA_STATUSCODE_GOOD) throw std::runtime_error("avvio del server di prova non riuscito");
        thread_ = std::thread([this] {
            while (!stop_) {
                { std::lock_guard l(mutex_); UA_Server_run_iterate(server_, false); }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }
    ~OpcUaServer() {
        stop_ = true;
        thread_.join();
        UA_Server_run_shutdown(server_);
        UA_Server_delete(server_);
    }
    std::uint16_t port() const { return port_; }
    std::string url() const { return "opc.tcp://127.0.0.1:" + std::to_string(port_); }

    template <typename T>
    void set(const char* name, T value, int type) {
        UA_Variant v;
        UA_Variant_init(&v);
        UA_Variant_setScalar(&v, &value, &UA_TYPES[type]);
        write(name, v, UA_STATUSCODE_GOOD);
    }
    void setCodes(const char* name, std::vector<UA_UInt16> codes) {
        UA_Variant v;
        UA_Variant_init(&v);
        UA_Variant_setArray(&v, codes.data(), codes.size(), &UA_TYPES[UA_TYPES_UINT16]);
        write(name, v, UA_STATUSCODE_GOOD);
    }
    void setBad(const char* name) {
        UA_Variant v;
        UA_Variant_init(&v);
        write(name, v, UA_STATUSCODE_BADDEVICEFAILURE);
    }

private:
    static void acceptAnyClient(UA_ServerConfig* c) {
        for (auto* g : {&c->secureChannelPKI, &c->sessionPKI}) {
            if (g->clear) g->clear(g);
            UA_CertificateGroup_AcceptAll(g);
        }
    }
    void write(const char* name, const UA_Variant& v, UA_StatusCode status) {
        std::lock_guard l(mutex_);
        const UA_NodeId id = UA_NODEID_STRING(ns_, const_cast<char*>(name));
        UA_NodeClass existing;
        if (UA_Server_readNodeClass(server_, id, &existing) != UA_STATUSCODE_GOOD) {
            UA_VariableAttributes a = UA_VariableAttributes_default;
            a.valueRank = UA_VALUERANK_ANY;
            a.dataType = UA_TYPES[UA_TYPES_VARIANT].typeId;
            a.value = v;
            UA_Server_addVariableNode(server_, id, UA_NS0ID(OBJECTSFOLDER), UA_NS0ID(ORGANIZES), UA_QUALIFIEDNAME(ns_, const_cast<char*>(name)),
                                      UA_NS0ID(BASEDATAVARIABLETYPE), a, nullptr, nullptr);
        }
        UA_DataValue d;
        UA_DataValue_init(&d);
        d.value = v;
        d.hasValue = v.type != nullptr;
        d.status = status;
        d.hasStatus = true;
        EXPECT_EQ(UA_Server_writeDataValue(server_, id, d), UA_STATUSCODE_GOOD) << name;
    }

    UA_Server* server_ = nullptr;
    std::uint16_t port_;
    UA_UInt16 ns_ = 0;
    std::mutex mutex_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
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

using Value = OpcUaClient::Value;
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
    EXPECT_EQ(OpcUaDataProvider::decode(m, values(0, 5, 4).data()).status, MachineStatus::Running);
    EXPECT_THROW(OpcUaDataProvider::decode(m, values(9, 5, 4).data()), std::runtime_error);
    EXPECT_THROW(OpcUaDataProvider::decode(m, values(0, -5, 4).data()), std::runtime_error);
    m.opcua.statusMap = {{10, MachineStatus::Running}, {20, MachineStatus::Stopped}};
    EXPECT_EQ(OpcUaDataProvider::decode(m, values(20, 5, 4).data()).status, MachineStatus::Stopped);
    EXPECT_THROW(OpcUaDataProvider::decode(m, values(0, 5, 4).data()), std::runtime_error);
    auto unreadableAlarm = values(10, 5, 4);
    unreadableAlarm[7] = {{}, "BadNodeIdUnknown"};
    EXPECT_THROW(OpcUaDataProvider::decode(m, unreadableAlarm.data()), std::runtime_error);
    auto unreadableSpeed = values(10, 5, 4);
    unreadableSpeed[5] = {{}, "BadNodeIdUnknown"};
    EXPECT_TRUE(OpcUaDataProvider::decode(m, unreadableSpeed.data()).online);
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
    EXPECT_FALSE(rejected([](OpcUaMapping&) {}));
    EXPECT_TRUE(rejected([](OpcUaMapping& o) { o.endpointUrl = "plc:4840"; }));
    EXPECT_TRUE(rejected([](OpcUaMapping& o) { o.status.clear(); }));
    EXPECT_TRUE(rejected([](OpcUaMapping& o) { o.good.clear(); }));
    EXPECT_TRUE(rejected([](OpcUaMapping& o) { o.speed = "velocita"; }));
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

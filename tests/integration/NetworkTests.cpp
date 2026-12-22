#include <gtest/gtest.h>

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <cmath>
#include <fstream>
#include <future>
#include <iterator>
#include <thread>

#include "../TestSupport.h"
#include "auth/LocalUsers.h"
#include "network/PlantServer.h"
#include "network/SignIn.h"

using namespace im;

namespace {
constexpr int kFast = 1000;

SOCKET connectTo(int port) {
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    return s;
}

// Inoltra i byte fra client e server e puo' interrompere il collegamento, come un cavo staccato.
class Proxy {
public:
    explicit Proxy(int target) : target_(target), listener_("127.0.0.1", 0), thread_([this] { run(); }) {}
    ~Proxy() { stop_ = true; thread_.join(); }
    int port() const { return listener_.port(); }
    void setOpen(bool open) { open_ = open; }

private:
    void run() {
        SOCKET a = INVALID_SOCKET, b = INVALID_SOCKET;
        const auto close = [&] { closesocket(a); closesocket(b); a = b = INVALID_SOCKET; };
        while (!stop_) {
            if (a != INVALID_SOCKET && !open_) close();
            if (a == INVALID_SOCKET) {
                std::uintptr_t s = 0;
                std::string peer;
                if (!listener_.accept(s, peer, 20)) continue;
                a = static_cast<SOCKET>(s);
                if (!open_) { closesocket(a); a = INVALID_SOCKET; continue; }
                u_long blocking = 0;
                ioctlsocket(a, FIONBIO, &blocking);
                b = connectTo(target_);
            }
            fd_set set;
            FD_ZERO(&set); FD_SET(a, &set); FD_SET(b, &set);
            timeval tv{0, 20'000};
            if (select(0, &set, nullptr, nullptr, &tv) <= 0) continue;
            char buffer[16384];
            for (auto [from, to] : {std::pair{a, b}, std::pair{b, a}}) {
                if (!FD_ISSET(from, &set)) continue;
                const int n = recv(from, buffer, sizeof buffer, 0);
                if (n <= 0) { close(); break; }
                send(to, buffer, n, 0);
            }
        }
        if (a != INVALID_SOCKET) close();
    }
    int target_;
    Listener listener_;
    std::atomic<bool> stop_{false}, open_{true};
    std::thread thread_;
};

struct NetworkTest : ::testing::Test {
    test::TempDir dir;
    test::QueueDispatcher ui;
    AppConfig config;
    std::unique_ptr<UserStore> users;
    std::unique_ptr<UserStore> cache;
    InlineDispatcher inlineUi;
    std::unique_ptr<Application> app;
    std::unique_ptr<PlantServer> server;
    User admin, maintainer, op;

    PlantSnapshotPtr last;
    bool ready = false;
    std::string message, notice, ended;

    void SetUp() override {
        std::filesystem::create_directory(pathFromUtf8(dir.file("config")));
        std::filesystem::copy(IM_CONFIG_DIR, pathFromUtf8(dir.file("config")));
        config = loadConfig(dir.file("config"));
        config.simulation.historyDays = 2;
        config.simulation.updateIntervalMs = 50;
        config.simulation.machineCount = 60;  // piu' allarmi, attese piu' brevi
        config.liveIntervalSec = 5;
        config.network.client = true;
        config.network.server = "127.0.0.1";
        users = std::make_unique<UserStore>(dir.file("users.db"), kFast);
        cache = std::make_unique<UserStore>(dir.file("client.db"), kFast);
        admin = users->save({0, "capo", "Anna Capo", Role::Administrator}, "password-capo");
        maintainer = users->save({0, "manut", "Bruno Manutentore", Role::Maintainer}, "password-manut");
        op = users->save({0, "oper", "Carla Operatrice", Role::Operator}, "password-oper");
        startServer(0);
    }
    void TearDown() override { stopServer(); }

    void startServer(int port) {
        app = std::make_unique<Application>(config, dir.str(), inlineUi);
        server = std::make_unique<PlantServer>(*app, *users, ServerIdentity::loadOrCreate(dir.file("server.pem")), PlantServer::Options{"127.0.0.1", port, 8});
        config.network.port = server->port();
        app->start();
    }
    void stopServer() {
        if (server) server->stop();
        if (app) app->stop();
        server.reset();
        app.reset();
    }
    RemoteLogin login(const std::string& name, int port = 0) {
        return remoteLogin({"127.0.0.1", port ? port : server->port()}, server->fingerprint(), name, "password-" + name, config);
    }
    std::unique_ptr<RemotePlant> client(const std::string& name, int port = 0) {
        auto r = login(name, port);
        EXPECT_EQ(r.status, RemoteLogin::Status::Ok) << r.message;
        if (r.status != RemoteLogin::Status::Ok) return nullptr;
        auto p = std::make_unique<RemotePlant>(std::move(r.session), config, dir.str(), ui);
        ready = false;
        last.reset();
        ended.clear();
        p->onSnapshot = [this](PlantSnapshotPtr s) { last = std::move(s); };
        p->onStatus = [this](const std::string& m, bool r2) { message = m; ready = r2; };
        p->onNotice = [this](const std::string& m, bool) { notice = m; };
        p->onSessionEnded = [this](const std::string& m) { ended = m; };
        p->start();
        EXPECT_TRUE(ui.waitUntil([&] { return ready && last; })) << message;
        return p;
    }
};
}  // namespace

TEST_F(NetworkTest, ClientSeesTheSameDataAsTheServer) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    EXPECT_EQ(last->machines.size(), 60u);
    EXPECT_EQ(last->source, "Simulatore");
    EXPECT_EQ(c->config()->machines.size(), 60u);
    EXPECT_TRUE(c->config()->operatorById(operatorIdOf(op)));

    // Intervallo chiuso nel passato: i due risultati devono coincidere.
    FilterState f{.range = QuickRange::Custom, .customFrom = timeutil::now() - 20 * timeutil::kHour, .customTo = timeutil::now() - 2 * timeutil::kHour};
    std::shared_ptr<const AnalyticsResult> remote;
    c->requestAnalytics(f, [&](auto r) { remote = r; });
    ASSERT_TRUE(ui.waitUntil([&] { return remote != nullptr; }));
    std::promise<std::shared_ptr<const AnalyticsResult>> local;
    app->requestAnalytics(f, [&](auto r) { local.set_value(r); });
    const auto expected = local.get_future().get();
    EXPECT_GT(remote->total.total, 1000);
    EXPECT_DOUBLE_EQ(remote->total.total, expected->total.total);
    EXPECT_EQ(remote->trend.size(), expected->trend.size());
    EXPECT_EQ(remote->alarmEvents.size(), expected->alarmEvents.size());
    EXPECT_EQ(remote->alarms.byHour, expected->alarms.byHour);
    EXPECT_EQ(remote->filter, f);

    for (bool pdf : {true, false}) {
        const auto path = dir.file(pdf ? "r.pdf" : "r.csv");
        std::string error = "?";
        c->requestReport(ReportType::ShiftOee, f, pdf, path, [&](const auto&, const auto& e) { error = e; });
        ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
        EXPECT_EQ(error, "");
        std::ifstream in(pathFromUtf8(path), std::ios::binary);
        const std::string content{std::istreambuf_iterator<char>(in), {}};
        EXPECT_GT(content.size(), 200u);
        if (pdf) EXPECT_EQ(content.substr(0, 5), "%PDF-");
    }
}

TEST_F(NetworkTest, WrongCredentialsAndLockout) {
    const ServerAddress a{"127.0.0.1", server->port()};
    for (int i = 0; i < UserStore::kMaxFailures; ++i)
        EXPECT_EQ(remoteLogin(a, server->fingerprint(), "oper", "sbagliata", config).status, RemoteLogin::Status::Rejected);
    const auto r = login("oper");
    EXPECT_EQ(r.status, RemoteLogin::Status::Refused);
    EXPECT_NE(r.message.find("secondi"), std::string::npos) << r.message;
    EXPECT_EQ(login("manut").status, RemoteLogin::Status::Ok);  // gli altri non sono coinvolti
}

TEST_F(NetworkTest, UnknownOrChangedCertificateReceivesNoCredentials) {
    const ServerAddress a{"127.0.0.1", server->port()};
    auto r = remoteLogin(a, "", "oper", "password-oper", config);
    EXPECT_EQ(r.status, RemoteLogin::Status::UnknownServer);
    EXPECT_EQ(r.fingerprint, server->fingerprint());
    r = remoteLogin(a, "AA:BB", "oper", "password-oper", config);
    EXPECT_EQ(r.status, RemoteLogin::Status::ServerChanged);
    EXPECT_EQ(users->find(op.id)->lastLogin, 0);  // nessun accesso e' arrivato al server
    // Un'altra identita' ha un'altra impronta; la stessa si conserva fra gli avvii.
    EXPECT_NE(ServerIdentity::loadOrCreate(dir.file("altro.pem")).fingerprint, server->fingerprint());
    EXPECT_EQ(ServerIdentity::loadOrCreate(dir.file("server.pem")).fingerprint, server->fingerprint());
}

TEST_F(NetworkTest, ServerEnforcesRoles) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    notice.clear();
    c->setThresholds(0.5, 0.4);
    ASSERT_TRUE(ui.waitUntil([&] { return !notice.empty(); }));
    EXPECT_NE(notice.find("Operatore macchina"), std::string::npos) << notice;
    EXPECT_DOUBLE_EQ(app->config()->thresholdGood, 0.85);
    std::string error = "?";
    c->requestUsers([&](auto, const std::string& e) { error = e; });
    ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
    EXPECT_NE(error, "");
    error = "?";
    User promoted = op;
    promoted.role = Role::Administrator;
    c->saveUser(promoted, "", [&](const std::string& e) { error = e; });
    ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
    EXPECT_NE(error, "");
    EXPECT_EQ(users->find(op.id)->role, Role::Operator);
    c.reset();

    c = client("manut");
    ASSERT_TRUE(c);
    c->setThresholds(0.7, 0.4);
    EXPECT_TRUE(ui.waitUntil([&] { return c->config()->thresholdGood == 0.7; }));  // la modifica torna al client
    error = "?";
    c->saveUser(promoted, "", [&](const std::string& e) { error = e; });
    ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
    EXPECT_NE(error, "");
}

TEST_F(NetworkTest, RejectsInvalidParameters) {
    auto c = client("manut");
    ASSERT_TRUE(c);
    notice.clear();
    c->setThresholds(std::nan(""), 0.4);
    EXPECT_TRUE(ui.waitUntil([&] { return !notice.empty(); }));
    notice.clear();
    auto s = app->config()->simulation;
    s.machineCount = 1'000'000;
    c->setSimulation(s);
    EXPECT_TRUE(ui.waitUntil([&] { return !notice.empty(); }));
    EXPECT_EQ(app->config()->simulation.machineCount, 60);
    EXPECT_DOUBLE_EQ(app->config()->thresholdGood, 0.85);
}

TEST_F(NetworkTest, AcknowledgementCarriesTheLoggedInUser) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    const auto pending = [&]() -> const AlarmEvent* {
        for (const auto& a : last->activeAlarms) if (!a.ack) return &a;
        return nullptr;
    };
    auto frequent = app->config()->simulation;
    frequent.alarmRateMultiplier = 50;  // un nuovo allarme entro pochi secondi, non affidato al caso
    app->setSimulation(frequent);
    ASSERT_TRUE(ui.waitUntil([&] { return pending() != nullptr; }));
    const auto id = pending()->id;
    const auto byCarla = [&] {
        std::promise<AlarmPage> result;
        AlarmQuery q;
        q.to = timeutil::now() + 1;
        q.text = "Carla Operatrice";
        app->requestAlarmPage(q, [&](AlarmPage p) { result.set_value(std::move(p)); });
        return result.get_future().get();
    };
    EXPECT_EQ(byCarla().totalCount, 0);  // il simulatore non usa i nomi degli utenti
    c->acknowledgeAlarm(id, operatorIdOf(admin));  // identita' falsa: il server la ignora
    AlarmPage page;
    ASSERT_TRUE(ui.waitUntil([&] { page = byCarla(); return page.totalCount > 0; }));
    EXPECT_EQ(page.totalCount, 1);
    EXPECT_EQ(page.events[0].id, id);
    EXPECT_EQ(page.events[0].operatorId, operatorIdOf(op));
    EXPECT_EQ(c->config()->operatorById(page.events[0].operatorId)->name, "Carla Operatrice");
}

TEST_F(NetworkTest, RoleChangeEndsTheOpenSession) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    auto r = login("capo");
    ASSERT_EQ(r.status, RemoteLogin::Status::Ok);
    test::QueueDispatcher ui2;
    RemotePlant boss(std::move(r.session), config, dir.str(), ui2);
    User u = op;
    u.active = false;
    std::string error = "?";
    boss.saveUser(u, "", [&](const std::string& e) { error = e; });
    ASSERT_TRUE(ui2.waitUntil([&] { return error != "?"; }));
    EXPECT_EQ(error, "");
    EXPECT_TRUE(ui.waitUntil([&] { return !ended.empty(); }));
    EXPECT_EQ(login("oper").status, RemoteLogin::Status::Rejected);
}

TEST_F(NetworkTest, ResumesAfterTheLinkDrops) {
    Proxy proxy(server->port());
    auto c = client("oper", proxy.port());
    ASSERT_TRUE(c);
    proxy.setOpen(false);
    ASSERT_TRUE(ui.waitUntil([&] { return !ready; }));
    EXPECT_NE(message.find("non raggiungibile"), std::string::npos);
    last.reset();
    proxy.setOpen(true);
    EXPECT_TRUE(ui.waitUntil([&] { return ready && last; }));
    EXPECT_EQ(ended, "");
}

TEST_F(NetworkTest, ServerRestartRequiresANewLogin) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    const int port = server->port();
    stopServer();
    ASSERT_TRUE(ui.waitUntil([&] { return !ready; }));
    startServer(port);
    EXPECT_TRUE(ui.waitUntil([&] { return !ended.empty(); }));
}

TEST_F(NetworkTest, SignInFallsBackToTheLocalKey) {
    using Status = SignInResult::Status;
    SignIn s(config, *cache);
    auto r = s.attempt("oper", "password-oper");
    ASSERT_EQ(r.status, Status::TrustRequired);
    EXPECT_TRUE(cache->empty());
    s.trust(r.fingerprint);
    r = s.attempt("oper", "password-oper");
    ASSERT_EQ(r.status, Status::Server) << r.message;
    r = {};
    EXPECT_FALSE(cache->empty());  // chiave inserita nel database locale

    // Password cambiata sul server: la vecchia chiave locale sparisce al primo rifiuto.
    users->save({maintainer.id, "manut", "Bruno Manutentore", Role::Maintainer}, "password-manut");
    ASSERT_EQ(s.attempt("manut", "password-manut").status, Status::Server);
    users->save({maintainer.id, "manut", "Bruno Manutentore", Role::Maintainer}, "password-nuova");
    EXPECT_EQ(s.attempt("manut", "password-manut").status, Status::Failed);

    stopServer();
    r = s.attempt("oper", "password-oper");
    EXPECT_EQ(r.status, Status::Offline) << r.message;
    EXPECT_EQ(r.user.role, Role::Operator);
    EXPECT_EQ(s.attempt("oper", "sbagliata").status, Status::Failed);
    EXPECT_EQ(s.attempt("manut", "password-manut").status, Status::Failed);
    EXPECT_EQ(s.attempt("capo", "password-capo").status, Status::Failed);  // mai entrato da questo PC
}

TEST_F(NetworkTest, OfferLocalUserOnlyWithoutServerAndKeys) {
    using Status = SignInResult::Status;
    SignIn s(config, *cache);
    EXPECT_EQ(s.attempt("x", "password-x").status, Status::TrustRequired);
    stopServer();
    EXPECT_EQ(s.attempt("x", "password-x").status, Status::CreateUser);
    cache->save({0, "locale", "Utente Locale", Role::Administrator}, "password-locale");
    EXPECT_EQ(s.attempt("locale", "password-locale").status, Status::Offline);
    EXPECT_EQ(s.attempt("x", "password-x").status, Status::Failed);
}

TEST_F(NetworkTest, ChangedServerDoesNotFallBackToTheLocalKey) {
    using Status = SignInResult::Status;
    SignIn s(config, *cache);
    cache->cache({0, "oper", "Carla Operatrice", Role::Operator}, "password-oper");
    s.trust("AA:BB");
    EXPECT_EQ(s.attempt("oper", "password-oper").status, Status::Failed);
}

TEST_F(NetworkTest, SurvivesGarbageAndUnauthenticatedRequests) {
    {   // byte casuali al posto di TLS
        const SOCKET s = connectTo(server->port());
        const std::string junk(5000, '\x5A');
        send(s, junk.data(), static_cast<int>(junk.size()), 0);
        closesocket(s);
    }
    auto channel = SecureChannel::connect("127.0.0.1", server->port(), 3000);
    std::string answer;
    for (int type = static_cast<int>(wire::Message::State); type < 40; ++type) {
        channel->send(std::string(1, static_cast<char>(type)) + "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 3000);
        ASSERT_TRUE(channel->receive(answer, 1 << 20, 3000));
        EXPECT_EQ(answer[0], static_cast<char>(wire::Status::SessionEnded)) << type;
    }
    // Oltre il limite il server chiude, anche a invio non ancora concluso.
    const auto oversized = [&] {
        channel->send(std::string(100'000, 'x'), 3000);
        if (!channel->receive(answer, 1 << 20, 3000)) throw NetworkError("chiuso");
    };
    EXPECT_THROW(oversized(), NetworkError);
    EXPECT_EQ(login("oper").status, RemoteLogin::Status::Ok);
}

TEST_F(NetworkTest, ManyClientsAndLimit) {
    std::vector<RemoteLogin> open;
    for (int i = 0; i < 8; ++i) {
        open.push_back(login(i % 2 ? "oper" : "manut"));
        EXPECT_EQ(open.back().status, RemoteLogin::Status::Ok) << i << open.back().message;
    }
    EXPECT_EQ(login("oper").status, RemoteLogin::Status::Unreachable);
    open.clear();
    bool ok = false;
    for (int i = 0; i < 50 && !ok; ++i) ok = login("oper").status == RemoteLogin::Status::Ok;
    EXPECT_TRUE(ok);
}

TEST_F(NetworkTest, SecondProgramOnTheSameDataIsRefused) {
    auto c = client("oper");
    ASSERT_TRUE(c);
    std::string status;
    Application second(config, dir.str(), ui);
    second.onStatus = [&](const std::string& m, bool) { status = m; };
    second.start();
    ASSERT_TRUE(ui.waitUntil([&] { return status.rfind("Errore", 0) == 0; }));
    EXPECT_NE(status.find("in uso"), std::string::npos) << status;
}

TEST_F(NetworkTest, OnlyAdministratorsChangeThePlant) {
    const auto original = setupOf(loadConfig(config.directory));
    for (const char* name : {"oper", "manut"}) {
        auto c = client(name);
        ASSERT_TRUE(c);
        std::string read = "?", write = "?";
        c->requestSetup([&](PlantSetup, const std::string& e) { read = e; });
        c->saveSetup(original, [&](const std::string& e) { write = e; });
        ASSERT_TRUE(ui.waitUntil([&] { return read != "?" && write != "?"; }));
        EXPECT_NE(read.find("non consentita"), std::string::npos) << read;
        EXPECT_NE(write.find("non consentita"), std::string::npos) << write;
    }
    auto c = client("capo");
    ASSERT_TRUE(c);
    std::optional<PlantSetup> s;
    c->requestSetup([&](PlantSetup x, const std::string&) { s = std::move(x); });
    ASSERT_TRUE(ui.waitUntil([&] { return s.has_value(); }));
    EXPECT_EQ(s->machines[0].config.modbus.unitId, 1);
    EXPECT_DOUBLE_EQ(s->machines[0].config.simulation.scrapRate, 0.012);
    s->plantName = "Stabilimento Sud";
    // Oltre il limite dei messaggi piccoli: una configurazione grande deve passare.
    while (s->machines.size() < 200) {
        auto m = s->machines[0];
        m.config.id = 0;
        m.config.code = "Z" + std::to_string(s->machines.size());
        m.config.description = std::string(390, 'x');
        s->machines.push_back(m);
    }
    std::string error = "?";
    c->saveSetup(*s, [&](const std::string& e) { error = e; });
    ASSERT_TRUE(ui.waitUntil([&] { return error != "?"; }));
    EXPECT_EQ(error, "");
    EXPECT_TRUE(ui.waitUntil([&] { return c->config()->plantName == "Stabilimento Sud" && c->config()->machines.size() == 200; }));  // torna a tutti i client
    EXPECT_EQ(loadConfig(config.directory).machines.size(), 200u);
}

TEST_F(NetworkTest, DashboardFollowsTheUserAndSurvivesWithoutServer) {
    const auto load = [&](DashboardStore& d) {
        std::optional<std::pair<std::string, std::string>> r;
        d.requestDashboard([&](std::string layout, const std::string& error) { r = {std::move(layout), error}; });
        EXPECT_TRUE(ui.waitUntil([&] { return r.has_value(); }));
        return r.value_or(std::pair<std::string, std::string>{});
    };
    cache->cache(op, "password-oper");
    auto c = client("oper"), other = client("manut");
    ASSERT_TRUE(c && other);
    LocalDashboards mine(*cache, "oper", c.get(), "ok");
    std::optional<std::string> saved;
    mine.saveDashboard("1;trend:4", [&](const std::string& e) { saved = e; });
    ASSERT_TRUE(ui.waitUntil([&] { return saved.has_value(); }));
    EXPECT_EQ(*saved, "");
    EXPECT_EQ(users->dashboard("oper"), "1;trend:4");
    EXPECT_EQ(cache->dashboard("oper"), "1;trend:4");
    EXPECT_EQ(load(*other).first, "");
    users->setDashboard("oper", "1;kpi:6");  // modificata da un altro PC
    EXPECT_EQ(load(mine).first, "1;kpi:6");
    EXPECT_EQ(cache->dashboard("oper"), "1;kpi:6");
    stopServer();
    const auto offline = load(mine);
    EXPECT_EQ(offline.first, "1;kpi:6");
    EXPECT_NE(offline.second, "");
    c->stop();
    other->stop();
}

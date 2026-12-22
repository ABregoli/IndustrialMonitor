#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <thread>

#include "../TestSupport.h"
#include "auth/UserStore.h"
#include "network/Wire.h"

using namespace im;

namespace {
constexpr int kFast = 1000;  // iterazioni ridotte: qui si prova la logica, non il costo
User user(const std::string& username, Role role) { return {0, username, "Nome " + username, role, true, 0}; }

struct AuthTest : ::testing::Test {
    test::TempDir dir;
    UserStore store{dir.file("users.db"), kFast};
    User admin = store.save(user("admin", Role::Administrator), "password-admin");
};

template <typename T>
std::string encode(const T& v) { wire::Writer w; w(v); return w.data; }
}  // namespace

TEST(Permissions, FollowTheRole) {
    EXPECT_TRUE(allows(Role::Operator, Permission::AcknowledgeAlarms));
    EXPECT_FALSE(allows(Role::Operator, Permission::Configure));
    EXPECT_FALSE(allows(Role::Operator, Permission::ManageUsers));
    EXPECT_TRUE(allows(Role::Maintainer, Permission::Configure));
    EXPECT_FALSE(allows(Role::Maintainer, Permission::ManageUsers));
    EXPECT_TRUE(allows(Role::Administrator, Permission::ManageUsers));
    User u = user("x", Role::Administrator);
    u.active = false;
    EXPECT_FALSE(u.can(Permission::AcknowledgeAlarms));
}

TEST_F(AuthTest, LoginAndPersistence) {
    store.save(user("mario", Role::Maintainer), "chiave-inglese");
    EXPECT_EQ(store.login("mario", "sbagliata").status, LoginStatus::Invalid);
    EXPECT_EQ(store.login("nessuno", "chiave-inglese").status, LoginStatus::Invalid);
    UserStore reopened(dir.file("users.db"), kFast);
    const auto r = reopened.login("MARIO", "chiave-inglese");  // il nome non distingue le maiuscole
    ASSERT_EQ(r.status, LoginStatus::Ok);
    EXPECT_EQ(r.user.role, Role::Maintainer);
    EXPECT_GT(r.user.lastLogin, 0);
}

TEST_F(AuthTest, PasswordIsNeverStored) {
    store.save(user("mario", Role::Operator), "SegretoDaNonTrovare");
    std::string all;
    for (const char* name : {"users.db", "users.db-wal"}) {
        std::ifstream in(pathFromUtf8(dir.file(name)), std::ios::binary);
        all.append(std::istreambuf_iterator<char>(in), {});
    }
    ASSERT_NE(all.find("mario"), std::string::npos);
    EXPECT_EQ(all.find("SegretoDaNonTrovare"), std::string::npos);
}

TEST_F(AuthTest, LocksAfterRepeatedFailures) {
    for (int i = 0; i < UserStore::kMaxFailures; ++i) EXPECT_EQ(store.login("admin", "no").status, LoginStatus::Invalid);
    const auto r = store.login("admin", "password-admin");  // anche con la password giusta
    EXPECT_EQ(r.status, LoginStatus::Locked);
    EXPECT_GT(r.retrySec, 20);
    store.save(admin, "nuova-password");  // la reimpostazione sblocca
    EXPECT_EQ(store.login("admin", "nuova-password").status, LoginStatus::Ok);
}

TEST_F(AuthTest, SuccessResetsTheFailureCount) {
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < UserStore::kMaxFailures - 1; ++i) store.login("admin", "no");
        EXPECT_EQ(store.login("admin", "password-admin").status, LoginStatus::Ok);
    }
}

TEST_F(AuthTest, RejectsInvalidUsers) {
    EXPECT_THROW(store.save(user("ADMIN", Role::Operator), "password1"), std::invalid_argument);  // duplicato
    EXPECT_THROW(store.save(user("a b", Role::Operator), "password1"), std::invalid_argument);
    EXPECT_THROW(store.save(user("mario", Role::Operator), "corta"), std::invalid_argument);
    EXPECT_THROW(store.save(user("mario", static_cast<Role>(7)), "password1"), std::invalid_argument);
    EXPECT_EQ(store.users().size(), 1u);
}

TEST_F(AuthTest, KeepsAnActiveAdministrator) {
    User u = admin;
    u.role = Role::Maintainer;
    EXPECT_THROW(store.save(u, ""), std::invalid_argument);
    u = admin;
    u.active = false;
    EXPECT_THROW(store.save(u, ""), std::invalid_argument);
    EXPECT_EQ(store.login("admin", "password-admin").status, LoginStatus::Ok);  // modifica annullata
    store.save(user("altro", Role::Administrator), "password-altro");
    store.save(u, "");
    EXPECT_EQ(store.login("admin", "password-admin").status, LoginStatus::Invalid);  // disattivato
}

TEST_F(AuthTest, ChangePassword) {
    EXPECT_THROW(store.changePassword(admin.id, "sbagliata", "nuova-password"), std::invalid_argument);
    store.changePassword(admin.id, "password-admin", "nuova-password");
    EXPECT_EQ(store.login("admin", "password-admin").status, LoginStatus::Invalid);
    EXPECT_EQ(store.login("admin", "nuova-password").status, LoginStatus::Ok);
}

TEST_F(AuthTest, CachedKeysExpireLocalOnesDoNot) {
    store.cache(user("mario", Role::Operator), "chiave-mario");
    EXPECT_EQ(store.login("mario", "chiave-mario", timeutil::kDay).status, LoginStatus::Ok);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(store.login("mario", "chiave-mario", 5).status, LoginStatus::Expired);
    EXPECT_EQ(store.login("admin", "password-admin", 5).status, LoginStatus::Ok);
}

TEST_F(AuthTest, ServerRejectionRemovesOnlyTheOutdatedKey) {
    store.cache(user("mario", Role::Operator), "chiave-mario");
    store.rejectedByServer("mario", "errore di battitura");
    EXPECT_EQ(store.login("mario", "chiave-mario").status, LoginStatus::Ok);
    store.rejectedByServer("mario", "chiave-mario");  // cambiata sul server
    EXPECT_EQ(store.login("mario", "chiave-mario").status, LoginStatus::Invalid);
    store.rejectedByServer("admin", "password-admin");  // utente locale: il server non c'entra
    EXPECT_EQ(store.login("admin", "password-admin").status, LoginStatus::Ok);
}

TEST_F(AuthTest, DashboardBelongsToTheUser) {
    const auto user = store.save({0, "oper", "Carla", Role::Operator}, "password-2");
    EXPECT_EQ(store.dashboard("oper"), "");
    store.setDashboard("OPER", "1;kpi:6");
    EXPECT_EQ(store.dashboard("oper"), "1;kpi:6");
    EXPECT_EQ(store.dashboard("admin"), "");
    auto renamed = user;
    renamed.username = "carla";
    store.save(renamed, "");
    EXPECT_EQ(store.dashboard("carla"), "1;kpi:6");
    EXPECT_THROW(store.setDashboard("nessuno", "1;"), std::invalid_argument);
    EXPECT_THROW(store.setDashboard("carla", std::string(5000, 'x')), std::invalid_argument);
}

TEST_F(AuthTest, UsersOfAnOlderVersionAreKept) {
    { Database db(dir.file("users.db"), Database::Access::ReadWrite); db.exec("ALTER TABLE Users DROP COLUMN dashboard; PRAGMA user_version=1;"); }
    UserStore upgraded(dir.file("users.db"), kFast);
    EXPECT_EQ(upgraded.login("admin", "password-admin").status, LoginStatus::Ok);
    EXPECT_EQ(upgraded.dashboard("admin"), "");
}

TEST(Wire, RoundTripAndTruncation) {
    PlantSnapshot s;
    s.ts = 123456789;
    s.mode = RunMode::Live;
    s.source = "Modbus TCP";
    s.statusCounts[2] = 7;
    MachineLive m;
    m.machineId = 3;
    m.oee.quality = 0.98;
    m.worstSeverity = AlarmSeverity::High;
    s.machines = {m, m};
    AlarmEvent e;
    e.description = "Pressione àèì";
    e.ack = 42;
    s.activeAlarms = {e};
    const std::string data = encode(s);

    wire::Reader in(data);
    const auto back = in.value<PlantSnapshot>();
    in.finish();
    EXPECT_EQ(encode(back), data);
    EXPECT_EQ(back.source, "Modbus TCP");
    EXPECT_EQ(back.machines[1].oee.quality, 0.98);
    EXPECT_FALSE(back.machines[1].oee.oee);
    EXPECT_EQ(back.activeAlarms[0].ack, 42);

    for (std::size_t n = 0; n < data.size(); ++n) {
        wire::Reader cut(std::string_view(data).substr(0, n));
        EXPECT_THROW(cut.value<PlantSnapshot>(), std::runtime_error) << n;
    }
    // Una lunghezza falsa non provoca allocazioni.
    wire::Reader huge(std::string_view("\xFF\xFF\xFF\xFF", 4));
    EXPECT_THROW(huge.value<std::vector<User>>(), std::runtime_error);
}

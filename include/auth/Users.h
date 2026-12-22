#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/Types.h"

namespace im {

enum class Role : int { Operator, Maintainer, Administrator };
inline constexpr int kRoleCount = 3;

enum class Permission {
    AcknowledgeAlarms,  // tutti
    Configure,          // modalita', simulatore, soglie, backup: manutentori e amministratori
    ManageUsers,        // solo amministratori
    ManagePlant,        // macchine, linee, turni: solo amministratori
};

std::string_view toString(Role role);
constexpr bool allows(Role role, Permission p) {
    switch (p) {
        case Permission::AcknowledgeAlarms: return true;
        case Permission::Configure: return role >= Role::Maintainer;
        case Permission::ManageUsers:
        case Permission::ManagePlant: return role == Role::Administrator;
    }
    return false;
}

struct User {
    int id = 0;
    std::string username;
    std::string name;
    Role role = Role::Operator;
    bool active = true;
    TimeMs lastLogin = 0;
    bool can(Permission p) const { return active && allows(role, p); }
};

// Gli utenti compaiono fra gli operatori che riconoscono gli allarmi. L'intervallo
// distinto evita conflitti con gli id di application.json.
inline constexpr int kUserOperatorBase = 1'000'000;
inline int operatorIdOf(const User& u) { return kUserOperatorBase + u.id; }
std::vector<OperatorConfig> toOperators(const std::vector<User>& users);

// Gestione degli utenti vista dalla GUI: locale oppure sul server.
// Le callback arrivano nel thread GUI; error vuoto = riuscito.
class UserService {
public:
    using ListCallback = std::function<void(std::vector<User> users, const std::string& error)>;
    using DoneCallback = std::function<void(const std::string& error)>;

    virtual ~UserService() = default;
    virtual void requestUsers(ListCallback done) = 0;
    // id = 0 crea l'utente; password vuota = invariata.
    virtual void saveUser(const User& user, const std::string& password, DoneCallback done) = 0;
    virtual void changePassword(const std::string& current, const std::string& next, DoneCallback done) = 0;
};

// Dashboard composta dall'utente collegato (testo di DashboardLayout; vuoto = quella iniziale).
class DashboardStore {
public:
    using DoneCallback = std::function<void(const std::string& error)>;
    virtual ~DashboardStore() = default;
    // Con un errore `layout` puo' comunque contenere l'ultima copia nota.
    virtual void requestDashboard(std::function<void(std::string layout, const std::string& error)> done) = 0;
    virtual void saveDashboard(const std::string& layout, DoneCallback done) = 0;
    virtual std::string savedMessage() const { return "Dashboard salvata"; }
};

}  // namespace im

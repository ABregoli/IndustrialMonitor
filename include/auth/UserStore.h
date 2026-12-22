#pragma once
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "auth/Users.h"
#include "database/Database.h"

namespace im {

enum class LoginStatus { Ok, Invalid, Locked, Expired };

struct LoginResult {
    LoginStatus status = LoginStatus::Invalid;
    User user;           // valido solo con Ok
    int retrySec = 0;    // con Locked
};

// Utenti e chiavi in un database SQLite. Della password resta solo la chiave
// derivata (PBKDF2-HMAC-SHA256 con sale casuale). Utilizzabile da piu' thread.
class UserStore {
public:
    static constexpr int kIterations = 600'000;
    static constexpr int kMaxFailures = 5;

    // iterations ridotto solo nei test.
    explicit UserStore(const std::string& utf8Path, int iterations = kIterations);

    bool empty();
    std::vector<User> users();
    std::optional<User> find(int id);

    // Le chiavi ricevute dal server scadono dopo maxCacheAge; 0 = nessuna scadenza.
    // Dopo kMaxFailures errori l'accesso si blocca per un tempo crescente.
    LoginResult login(const std::string& username, const std::string& password, TimeMs maxCacheAge = 0);

    // Lanciano std::invalid_argument con un messaggio per l'utente.
    User save(const User& user, const std::string& password);
    void changePassword(int id, const std::string& current, const std::string& next);

    // Client: conserva la chiave di un utente appena accettato dal server.
    void cache(const User& user, const std::string& password);
    // Client: il server ha rifiutato le credenziali. Se la chiave locale le accetterebbe
    // e' superata (password cambiata, utente disattivato) e viene cancellata.
    void rejectedByServer(const std::string& username, const std::string& password);

    // Dashboard dell'utente; vuota se non l'ha mai personalizzata.
    std::string dashboard(const std::string& username);
    void setDashboard(const std::string& username, const std::string& layout);

    std::string setting(const std::string& key);
    void setSetting(const std::string& key, const std::string& value);  // valore vuoto = cancella

private:
    struct Key { std::string salt, hash; int iterations = 0; };
    Key derive(const std::string& password) const;
    static bool matches(const Key& key, const std::string& password);

    std::mutex mutex_;
    Database db_;
    int iterations_;
    Key decoy_;  // confronto a vuoto: un nome inesistente richiede lo stesso tempo
};

}  // namespace im

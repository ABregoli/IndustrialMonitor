#pragma once
#include <optional>
#include <string>

#include "auth/UserStore.h"
#include "core/Config.h"
#include "network/RemotePlant.h"

namespace im {

struct SignInResult {
    enum class Status {
        Local,          // postazione autonoma, utente nel database locale
        Server,         // accettato dal server: `session` e' aperta
        Offline,        // server assente, chiave locale valida: si lavora in locale
        TrustRequired,  // primo collegamento: l'utente deve confermare l'impronta
        CreateUser,     // server assente e nessuna chiave: si puo' creare un utente locale
        Failed,
    };
    Status status = Status::Failed;
    std::string message;
    std::string fingerprint;
    User user;
    RemoteSession session;
};

// Decide dove verificare le credenziali. In modalita' client:
//   server presente  -> decide il server e la chiave viene copiata in client.db;
//   server assente   -> vale la chiave in client.db, entro offlineDays dall'ultimo accesso;
//   server cambiato  -> accesso negato, senza ripiegare sulla chiave locale.
class SignIn {
public:
    SignIn(AppConfig config, UserStore& store) : config_(std::move(config)), store_(store) {}

    // Bloccante: non chiamare dal thread GUI.
    SignInResult attempt(const std::string& username, const std::string& password);
    void trust(const std::string& fingerprint) { store_.setSetting(trustKey(address()), fingerprint); }

    ServerAddress address() const { return {config_.network.server, config_.network.port}; }
    static std::string trustKey(const ServerAddress& a) { return "server:" + a.label(); }
    // users.db: utenti della postazione autonoma o del server; client.db: chiavi copiate sui client.
    static const char* storeName(bool client) { return client ? "client.db" : "users.db"; }

private:
    SignInResult local(const std::string& username, const std::string& password, SignInResult::Status success, const std::string& prefix);
    AppConfig config_;
    UserStore& store_;
};

}  // namespace im

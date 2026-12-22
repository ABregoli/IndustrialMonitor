#pragma once
#include <atomic>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "auth/UserStore.h"
#include "core/Application.h"
#include "network/SecureChannel.h"
#include "network/Wire.h"

namespace im {

// Esegue le azioni nel thread che le richiede: il server non ha un ciclo eventi.
class InlineDispatcher : public IUiDispatcher {
public:
    void post(std::function<void()> action) override { action(); }
};

// Pubblica un'Application ai client. Un thread per client, richieste e risposte in sequenza.
// Ogni comando viene controllato qui secondo il ruolo: il client non e' considerato affidabile.
class PlantServer {
public:
    struct Options {
        std::string bindAddress = "0.0.0.0";
        int port = 47800;
        int maxClients = 32;
    };

    // Va creato prima di app.start(); app deve usare un InlineDispatcher.
    PlantServer(Application& app, UserStore& users, ServerIdentity identity, const Options& options);
    ~PlantServer();
    void stop();  // chiude i collegamenti; da chiamare prima di app.stop()

    int port() const { return listener_.port(); }
    const std::string& fingerprint() const { return identity_.fingerprint; }

private:
    // Condiviso con le callback di app, che possono arrivare dopo la distruzione del server.
    struct Shared {
        std::mutex mutex;
        PlantSnapshotPtr snapshot;
        std::string message = "Avvio in corso...";
        bool ready = false;
    };
    struct Session { User user; TimeMs lastUse = 0; };
    struct Client {
        std::string peer;
        std::thread thread;
        std::atomic<bool> finished{false};
        std::mutex mutex;
        std::shared_ptr<SecureChannel> channel;
    };

    void acceptLoop();
    void serve(Client& client, std::uintptr_t socket);
    std::string login(wire::Reader& in, std::string& token, const std::string& peer);
    std::string handle(wire::Message type, wire::Reader& in, const std::string& token, const User& user);
    std::string state(wire::Reader& in);
    std::string report(wire::Reader& in);
    std::string backup();
    std::string openSession(const User& user);
    std::optional<User> sessionUser(const std::string& token);
    void refreshSessions(const User& user, bool passwordChanged, const std::string& keep);
    std::int64_t configVersion(std::shared_ptr<const AppConfig>& config);

    Application& app_;
    UserStore& users_;
    ServerIdentity identity_;
    Options options_;
    Listener listener_;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();

    std::mutex sessionsMutex_;
    std::map<std::string, Session> sessions_;
    std::mutex loginMutex_;  // il calcolo delle chiavi e' costoso: uno alla volta
    std::mutex configMutex_;
    std::shared_ptr<const AppConfig> lastConfig_;
    std::int64_t configVersion_;

    std::atomic<bool> stopping_{false};
    std::mutex clientsMutex_;
    std::list<Client> clients_;
    std::thread acceptThread_;
};

}  // namespace im

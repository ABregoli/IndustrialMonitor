#pragma once
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "auth/Users.h"
#include "communication/RetryTimer.h"
#include "core/IUiDispatcher.h"
#include "core/PlantService.h"
#include "core/TaskWorker.h"
#include "network/SecureChannel.h"
#include "network/Wire.h"

namespace im {

struct ServerAddress {
    std::string host;
    int port = 0;
    std::string label() const { return host + ":" + std::to_string(port); }
};

// Accesso riuscito: collegamento aperto e tutto cio' che serve per riprenderlo.
struct RemoteSession {
    std::shared_ptr<SecureChannel> channel;
    ServerAddress address;
    std::string fingerprint;
    std::string token;
    User user;
    std::shared_ptr<const AppConfig> config;
    std::int64_t configVersion = 0;
};

struct RemoteLogin {
    enum class Status { Ok, Unreachable, UnknownServer, ServerChanged, Rejected, Refused };
    Status status = Status::Unreachable;
    std::string message;
    std::string fingerprint;  // presentata dal server
    RemoteSession session;
};

// Bloccante. Le credenziali partono solo se l'impronta del server coincide con quella nota.
// `local` fornisce le impostazioni proprie del client (tema, cartelle, esportazione).
RemoteLogin remoteLogin(const ServerAddress& address, const std::string& knownFingerprint, const std::string& username, const std::string& password, const AppConfig& local);

// Lo stabilimento visto attraverso il server. Un solo thread usa il collegamento;
// se cade viene ripristinato con il gettone della sessione.
class RemotePlant : public PlantService, public UserService, public DashboardStore {
public:
    RemotePlant(RemoteSession session, AppConfig local, std::string baseDirectory, IUiDispatcher& ui);
    ~RemotePlant() override;

    void start() override;
    void stop() override;
    std::shared_ptr<const AppConfig> config() const override;
    bool ready() const override { return ready_; }

    void setMode(RunMode mode) override;
    void setSimulation(const SimulationSettings& settings) override;
    void setThresholds(double good, double warning) override;
    void acknowledgeAlarm(std::int64_t id, int operatorId) override;
    void requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) override;
    void requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done) override;
    void requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done) override;
    void backupDatabase(const std::string& path, FileCallback done) override;
    void requestMappings(MappingsCallback done) override;
    void browsePlc(const std::string& endpoint, const std::string& parent, NodesCallback done) override;
    void readPlc(const std::string& endpoint, const std::vector<std::string>& nodes, ValuesCallback done) override;
    void saveMapping(int machineId, const PlcMapping& mapping, std::function<void(const std::string& error)> done) override;
    void requestSetup(std::function<void(PlantSetup, const std::string& error)> done) override;
    void saveSetup(const PlantSetup& setup, std::function<void(const std::string& error)> done) override;
    std::string exportDirectory() const override;
    std::string databasePath(RunMode mode) const override;

    void requestUsers(ListCallback done) override;
    void saveUser(const User& user, const std::string& password, UserService::DoneCallback done) override;
    void changePassword(const std::string& current, const std::string& next, UserService::DoneCallback done) override;
    void requestDashboard(std::function<void(std::string layout, const std::string& error)> done) override;
    void saveDashboard(const std::string& layout, DashboardStore::DoneCallback done) override;

private:
    template <typename... T> std::string call(wire::Message type, const T&... args);
    template <typename... T> void command(wire::Message type, T... args);
    template <typename R, typename... T> void query(std::function<void(R, const std::string&)> done, wire::Message type, T... args);
    void poll();
    bool reconnect();
    void fetchConfig();
    void lost(const std::string& reason);
    void status(const std::string& message, bool ready);
    void tick();

    RemoteSession session_;  // usata solo dal thread `net_`, tranne channel (channelMutex_)
    AppConfig local_;
    std::string baseDirectory_;
    IUiDispatcher& ui_;

    mutable std::mutex configMutex_;
    std::shared_ptr<const AppConfig> config_;
    std::mutex channelMutex_;
    bool ended_ = false;       // la sessione non puo' essere ripresa
    TimeMs lastSnapshot_ = 0;
    std::string lastMessage_;
    bool reported_ = false;    // stato gia' comunicato alla GUI
    RetryTimer retry_;
    std::atomic<bool> ready_{false}, stopping_{false}, busy_{false};

    std::mutex tickMutex_;
    std::condition_variable tickWake_;
    std::thread ticker_;
    TaskWorker net_{"network"};
};

}  // namespace im

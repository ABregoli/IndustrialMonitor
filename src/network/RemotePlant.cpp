#include "network/RemotePlant.h"

#include <filesystem>
#include <fstream>

#include "core/Path.h"
#include "core/Time.h"
#include "logging/Log.h"

namespace im {
using namespace wire;
namespace {
constexpr int kConnectTimeoutMs = 3000, kLoginTimeoutMs = 20'000, kRequestTimeoutMs = 70'000, kPollMs = 1000;
constexpr std::size_t kMaxReply = 256u * 1024 * 1024;

// Il server ha risposto con un errore: il collegamento resta valido.
struct RemoteError : std::runtime_error { using std::runtime_error::runtime_error; };
struct SessionEnded : std::runtime_error { using std::runtime_error::runtime_error; };

std::string exchange(SecureChannel& channel, const std::string& request, int timeoutMs) {
    std::string answer;
    channel.send(request, timeoutMs);
    if (!channel.receive(answer, kMaxReply, timeoutMs)) throw NetworkError("Il server ha chiuso il collegamento");
    return answer;
}

template <typename... T>
std::string request(Message type, const T&... args) {
    Writer w;
    w(type, args...);
    return std::move(w.data);
}

std::shared_ptr<const AppConfig> readConfig(Reader& in, const AppConfig& local) {
    auto c = std::make_shared<AppConfig>(local);
    in(*c);
    return c;
}

// Un messaggio malformato equivale a un collegamento guasto.
template <typename Fn>
auto decode(Fn&& fn) {
    try {
        return fn();
    } catch (const std::exception& e) {
        throw NetworkError(e.what());
    }
}
}  // namespace

RemoteLogin remoteLogin(const ServerAddress& address, const std::string& known, const std::string& username, const std::string& password, const AppConfig& local) {
    RemoteLogin r;
    try {
        std::shared_ptr<SecureChannel> channel = SecureChannel::connect(address.host, address.port, kConnectTimeoutMs);
        r.fingerprint = channel->fingerprint();
        if (r.fingerprint != known) {
            r.status = known.empty() ? RemoteLogin::Status::UnknownServer : RemoteLogin::Status::ServerChanged;
            r.message = known.empty() ? "Server mai visto prima" : "Il certificato del server è cambiato: accesso bloccato. Avvisare l'amministratore.";
            return r;
        }
        const std::string answer = exchange(*channel, request(Message::Login, kProtocolVersion, username, password), kLoginTimeoutMs);
        Reader in(answer);
        if (const auto s = in.value<Status>(); s != Status::Ok) {
            r.status = s == Status::Rejected ? RemoteLogin::Status::Rejected : RemoteLogin::Status::Refused;
            r.message = in.value<std::string>();
            if (s == Status::Locked) r.message += ": riprovare fra " + std::to_string(in.value<int>()) + " secondi";
            return r;
        }
        in(r.session.user, r.session.token);
        const std::string config = exchange(*channel, request(Message::Config), kLoginTimeoutMs);
        Reader c(config);
        if (c.value<Status>() != Status::Ok) throw NetworkError("Configurazione non ricevuta");
        r.session.configVersion = c.value<std::int64_t>();
        r.session.config = readConfig(c, local);
        r.session.channel = std::move(channel);
        r.session.address = address;
        r.session.fingerprint = r.fingerprint;
        r.status = RemoteLogin::Status::Ok;
    } catch (const std::exception& e) {
        r.status = RemoteLogin::Status::Unreachable;
        r.message = e.what();
        log::warn("client", "server non raggiungibile indirizzo={} errore={}", address.label(), e.what());
    }
    return r;
}

RemotePlant::RemotePlant(RemoteSession session, AppConfig local, std::string baseDirectory, IUiDispatcher& ui)
    : session_(std::move(session)), local_(std::move(local)), baseDirectory_(std::move(baseDirectory)), ui_(ui), config_(session_.config) {}

RemotePlant::~RemotePlant() { stop(); }

void RemotePlant::start() {
    ticker_ = std::thread([this] { tick(); });
}

void RemotePlant::tick() {
    std::unique_lock lock(tickMutex_);
    while (!stopping_) {
        net_.submit([this] { poll(); }, "poll");
        tickWake_.wait_for(lock, std::chrono::milliseconds(kPollMs), [this] { return stopping_.load(); });
    }
}

void RemotePlant::stop() {
    if (stopping_.exchange(true)) return;
    ready_ = false;
    { std::lock_guard lock(tickMutex_); }
    tickWake_.notify_all();
    if (ticker_.joinable()) ticker_.join();
    net_.clearPending();
    {
        // Una richiesta in corso viene interrotta; altrimenti la chiusura regolare annulla la sessione sul server.
        std::lock_guard lock(channelMutex_);
        if (busy_ && session_.channel) session_.channel->abort();
    }
    net_.stop(false);
    session_.channel.reset();
}

std::shared_ptr<const AppConfig> RemotePlant::config() const {
    std::lock_guard lock(configMutex_);
    return config_;
}

void RemotePlant::status(const std::string& message, bool ready) {
    ready_ = ready && !stopping_;
    lastMessage_ = message;
    reported_ = true;
    ui_.post([this, message, ready] { if (onStatus) onStatus(message, ready); });
}

// ---- Collegamento -------------------------------------------------------------

template <typename... T>
std::string RemotePlant::call(Message type, const T&... args) {
    std::shared_ptr<SecureChannel> channel;
    {
        std::lock_guard lock(channelMutex_);
        channel = session_.channel;
        if (channel && !stopping_) busy_ = true;
    }
    if (!channel || stopping_) throw NetworkError("Server non collegato");
    std::string answer;
    try {
        answer = exchange(*channel, request(type, args...), kRequestTimeoutMs);
        busy_ = false;
    } catch (const NetworkError& e) {
        busy_ = false;
        lost(e.what());
        throw;
    }
    Reader in(answer);
    const auto s = in.value<Status>();
    if (s == Status::Ok) return answer.substr(sizeof s);
    const auto text = in.value<std::string>();
    if (s == Status::SessionEnded) {
        lost(text);
        ended_ = true;
        ui_.post([this, text] { if (onSessionEnded) onSessionEnded(text); });
        throw SessionEnded(text);
    }
    throw RemoteError(text);
}

void RemotePlant::lost(const std::string& reason) {
    {
        std::lock_guard lock(channelMutex_);
        if (session_.channel) session_.channel->abort();  // senza chiusura regolare il server conserva la sessione
        session_.channel.reset();
    }
    if (stopping_) return;
    log::warn("client", "collegamento perso server={} motivo={}", session_.address.label(), reason);
    lastSnapshot_ = 0;
    status("Server " + session_.address.label() + " non raggiungibile: nuovo tentativo in corso...", false);
}

bool RemotePlant::reconnect() {
    if (!retry_.due()) return false;
    try {
        std::shared_ptr<SecureChannel> channel = SecureChannel::connect(session_.address.host, session_.address.port, kConnectTimeoutMs);
        if (channel->fingerprint() != session_.fingerprint) throw NetworkError("il certificato del server è cambiato");
        const std::string answer = exchange(*channel, request(Message::Resume, kProtocolVersion, session_.token), kLoginTimeoutMs);
        Reader in(answer);
        if (in.value<Status>() != Status::Ok) {
            ended_ = true;
            ui_.post([this, text = in.value<std::string>()] { if (onSessionEnded) onSessionEnded(text); });
            return false;
        }
        std::lock_guard lock(channelMutex_);
        if (stopping_) return false;
        session_.channel = std::move(channel);
        retry_.succeeded();
        log::info("client", "collegamento ripristinato server={}", session_.address.label());
        return true;
    } catch (const std::exception& e) {
        retry_.failed();
        log::debug("client", "server non raggiungibile errore={}", e.what());
        return false;
    }
}

void RemotePlant::fetchConfig() {
    const auto answer = call(Message::Config);
    decode([&] {
        Reader in(answer);
        session_.configVersion = in.value<std::int64_t>();
        auto c = readConfig(in, local_);
        std::lock_guard lock(configMutex_);
        config_ = std::move(c);
    });
}

void RemotePlant::poll() {
    if (stopping_ || ended_) return;
    if (!session_.channel && !reconnect()) return;
    try {
        const auto answer = call(Message::State, lastSnapshot_);
        bool ready = false;
        std::string message;
        std::int64_t version = 0;
        std::shared_ptr<PlantSnapshot> snapshot;
        decode([&] {
            Reader in(answer);
            bool fresh = false;
            in(ready, message, version, fresh);
            if (fresh) { snapshot = std::make_shared<PlantSnapshot>(); in(*snapshot); }
        });
        const bool changed = version != session_.configVersion;
        if (changed) fetchConfig();
        // Dopo un cambio di configurazione la GUI va riallineata anche se il server e' gia' di nuovo pronto.
        if (!reported_ || changed || ready != ready_ || (!ready && message != lastMessage_)) status(message, ready);
        if (snapshot) {
            lastSnapshot_ = snapshot->ts;
            ui_.post([this, s = PlantSnapshotPtr(std::move(snapshot))] { if (onSnapshot) onSnapshot(s); });
        }
    } catch (const std::exception& e) {
        log::debug("client", "aggiornamento non ricevuto errore={}", e.what());
    }
}

// ---- Richieste ------------------------------------------------------------------

template <typename... T>
void RemotePlant::command(Message type, T... args) {
    net_.submit([this, type, args...] {
        try {
            call(type, args...);
        } catch (const std::exception& e) {
            ui_.post([this, text = std::string(e.what())] { if (onNotice) onNotice("Comando non eseguito: " + text, true); });
        }
    });
}

void RemotePlant::setMode(RunMode mode) { command(Message::SetMode, mode); }
void RemotePlant::setSimulation(const SimulationSettings& s) { command(Message::SetSimulation, s); }
void RemotePlant::setThresholds(double good, double warning) { command(Message::SetThresholds, good, warning); }
void RemotePlant::acknowledgeAlarm(std::int64_t id, int) { command(Message::Acknowledge, id); }

void RemotePlant::requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) {
    if (!ready_) return;
    net_.submit([this, filter, done = std::move(done)] {
        if (!ready_) return;
        auto result = std::make_shared<AnalyticsResult>();
        const auto answer = call(Message::Analytics, filter);
        Reader in(answer);
        in(*result);
        ui_.post([done, result] { done(result); });
    }, "analytics");
}

void RemotePlant::requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done) {
    if (!ready_) return;
    net_.submit([this, query, done = std::move(done)] {
        if (!ready_) return;
        auto page = std::make_shared<AlarmPage>();
        const auto answer = call(Message::AlarmPage, query);
        Reader in(answer);
        in(*page);
        ui_.post([done, page] { done(std::move(*page)); });
    }, "alarm-page");
}

void RemotePlant::requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done) {
    net_.submit([this, type, filter, pdf, path, done = std::move(done)] {
        std::string error;
        try {
            const auto answer = call(Message::Report, type, filter, pdf);
            const auto content = Reader(answer).value<std::string>();
            std::ofstream out(pathFromUtf8(path), std::ios::binary);
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.close();
            if (!out) error = "Impossibile scrivere " + path;
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, path, error] { done(path, error); });
    });
}

void RemotePlant::backupDatabase(const std::string&, FileCallback done) {
    net_.submit([this, done = std::move(done)] {
        std::string path, error;
        try {
            const auto answer = call(Message::Backup);
            path = "server: " + Reader(answer).value<std::string>();
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, path, error] { done(path, error); });
    });
}

std::string RemotePlant::exportDirectory() const {
    const auto dir = pathFromUtf8(baseDirectory_) / pathFromUtf8(local_.exportPath);
    std::filesystem::create_directories(dir);
    return pathToUtf8(dir);
}

std::string RemotePlant::databasePath(RunMode) const { return "Sul server " + session_.address.label(); }

// Richiesta con un risultato e un errore, entrambi consegnati al chiamante.
template <typename R, typename... T>
void RemotePlant::query(std::function<void(R, const std::string&)> done, Message type, T... args) {
    net_.submit([this, type, args..., done = std::move(done)] {
        R result;
        std::string error;
        try {
            const auto answer = call(type, args...);
            result = Reader(answer).value<R>();
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, result = std::move(result), error] { done(result, error); });
    });
}

void RemotePlant::requestUsers(ListCallback done) { query<std::vector<User>>(std::move(done), Message::Users); }

void RemotePlant::saveUser(const User& user, const std::string& password, UserService::DoneCallback done) {
    net_.submit([this, user, password, done = std::move(done)] {
        std::string error;
        try {
            call(Message::SaveUser, user, password);
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, error] { done(error); });
    });
}

void RemotePlant::changePassword(const std::string& current, const std::string& next, UserService::DoneCallback done) {
    net_.submit([this, current, next, done = std::move(done)] {
        std::string error;
        try {
            call(Message::ChangePassword, current, next);
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, error] { done(error); });
    });
}

void RemotePlant::requestDashboard(std::function<void(std::string, const std::string&)> done) { query<std::string>(std::move(done), Message::Dashboard); }

void RemotePlant::saveDashboard(const std::string& layout, DashboardStore::DoneCallback done) {
    net_.submit([this, layout, done = std::move(done)] {
        std::string error;
        try {
            call(Message::SaveDashboard, layout);
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, error] { done(error); });
    });
}

void RemotePlant::requestMappings(MappingsCallback done) { query<std::vector<MachineMapping>>(std::move(done), Message::Mappings); }

void RemotePlant::browsePlc(const std::string& endpoint, const std::string& parent, NodesCallback done) {
    query<std::vector<PlcClient::Node>>(std::move(done), Message::BrowsePlc, endpoint, parent);
}

void RemotePlant::readPlc(const std::string& endpoint, const std::vector<std::string>& nodes, ValuesCallback done) {
    query<std::vector<PlcClient::Value>>(std::move(done), Message::ReadPlc, endpoint, nodes);
}

void RemotePlant::saveMapping(int machineId, const PlcMapping& mapping, std::function<void(const std::string&)> done) {
    net_.submit([this, machineId, mapping, done = std::move(done)] {
        std::string error;
        try {
            call(Message::SaveMapping, machineId, mapping);
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, error] { done(error); });
    });
}

void RemotePlant::requestSetup(std::function<void(PlantSetup, const std::string&)> done) { query<PlantSetup>(std::move(done), Message::Setup); }

void RemotePlant::saveSetup(const PlantSetup& setup, std::function<void(const std::string&)> done) {
    net_.submit([this, setup, done = std::move(done)] {
        std::string error;
        try {
            call(Message::SaveSetup, setup);
        } catch (const std::exception& e) {
            error = e.what();
        }
        ui_.post([done, error] { done(error); });
    });
}

}  // namespace im

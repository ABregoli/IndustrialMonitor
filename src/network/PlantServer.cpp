#include "network/PlantServer.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>

#include "core/Path.h"
#include "core/Time.h"
#include "logging/Log.h"

namespace im {
using namespace wire;
namespace {
constexpr int kLoginTimeoutMs = 15'000, kIdleTimeoutMs = 60'000, kSendTimeoutMs = 60'000;
constexpr std::size_t kMaxRequest = 64 * 1024;           // prima dell'accesso
constexpr std::size_t kMaxUserRequest = 2 * 1024 * 1024;  // dati dello stabilimento
constexpr int kMaxAttempts = 5;  // per collegamento
constexpr TimeMs kSessionLife = 12 * timeutil::kHour;

struct Forbidden : std::runtime_error { using std::runtime_error::runtime_error; };

template <typename... T>
std::string reply(Status s, const T&... v) {
    Writer w;
    w(s, v...);
    return std::move(w.data);
}

// Attende la risposta di un metodo asincrono di Application.
template <typename R, typename Start>
R await(Start&& start) {
    auto promise = std::make_shared<std::promise<R>>();
    auto future = promise->get_future();
    start([promise](R value) { promise->set_value(std::move(value)); });
    promise.reset();
    if (future.wait_for(std::chrono::seconds(60)) != std::future_status::ready) throw std::runtime_error("Il server non ha risposto in tempo");
    try {
        return future.get();
    } catch (const std::future_error&) {  // richiesta scartata da un riavvio della pipeline
        throw std::runtime_error("Il sistema si sta riavviando");
    }
}

// Come await, per le risposte accompagnate da un errore.
template <typename R, typename Start>
R awaitResult(Start&& start) {
    auto [value, error] = await<std::pair<R, std::string>>([&](auto done) { start([done](R v, const std::string& e) { done({std::move(v), e}); }); });
    if (!error.empty()) throw std::runtime_error(error);
    return value;
}

void checkFilter(const FilterState& f) {
    const bool custom = f.range == QuickRange::Custom;
    if (static_cast<int>(f.range) < 0 || f.range > QuickRange::Custom) throw std::runtime_error("Periodo non valido");
    if (custom && !(f.customFrom >= 0 && f.customFrom < f.customTo && f.customTo - f.customFrom <= 3660 * timeutil::kDay)) throw std::runtime_error("Periodo non valido");
}

void require(const User& user, Permission p) {
    if (!user.can(p)) throw Forbidden("Operazione non consentita al ruolo " + std::string(toString(user.role)));
}
}  // namespace

PlantServer::PlantServer(Application& app, UserStore& users, ServerIdentity identity, const Options& options)
    : app_(app), users_(users), identity_(std::move(identity)), options_(options), listener_(options.bindAddress, options.port), configVersion_(timeutil::now()) {
    app_.setUsers(toOperators(users_.users()));
    app_.onSnapshot = [s = shared_](PlantSnapshotPtr p) { std::lock_guard lock(s->mutex); s->snapshot = std::move(p); };
    app_.onStatus = [s = shared_](const std::string& m, bool ready) {
        std::lock_guard lock(s->mutex);
        s->message = m;
        s->ready = ready;
        if (!ready) s->snapshot.reset();
    };
    acceptThread_ = std::thread([this] { acceptLoop(); });
    log::info("server", "in ascolto indirizzo={} porta={} impronta={}", options_.bindAddress, port(), identity_.fingerprint);
}

PlantServer::~PlantServer() { stop(); }

void PlantServer::stop() {
    if (stopping_.exchange(true)) return;
    acceptThread_.join();
    for (auto& c : clients_) {
        std::lock_guard lock(c.mutex);
        if (c.channel) c.channel->abort();
    }
    for (auto& c : clients_) c.thread.join();
    clients_.clear();
}

void PlantServer::acceptLoop() {
    while (!stopping_) {
        std::uintptr_t socket = 0;
        std::string peer;
        const bool incoming = listener_.accept(socket, peer, 200);
        std::lock_guard lock(clientsMutex_);
        for (auto it = clients_.begin(); it != clients_.end();) {
            if (!it->finished) { ++it; continue; }
            it->thread.join();
            it = clients_.erase(it);
        }
        if (!incoming) continue;
        if (clients_.size() >= static_cast<std::size_t>(options_.maxClients)) {
            log::warn("server", "collegamento rifiutato indirizzo={} motivo=troppi client", peer);
            Listener::reject(socket);
            continue;
        }
        auto& client = clients_.emplace_back();
        client.peer = peer;
        client.thread = std::thread([this, &client, socket] {
            try {
                serve(client, socket);
            } catch (const std::exception& e) {
                log::info("server", "collegamento chiuso indirizzo={} motivo={}", client.peer, e.what());
            }
            {
                std::lock_guard guard(client.mutex);
                client.channel.reset();
            }
            client.finished = true;
        });
    }
}

void PlantServer::serve(Client& client, std::uintptr_t socket) {
    std::shared_ptr<SecureChannel> channel = SecureChannel::accept(socket, identity_, kLoginTimeoutMs);
    {
        std::lock_guard lock(client.mutex);
        client.channel = channel;
    }
    std::string message, token;
    int attempts = 0;
    while (!stopping_) {
        const auto user = token.empty() ? std::nullopt : sessionUser(token);
        if (!channel->receive(message, user ? kMaxUserRequest : kMaxRequest, token.empty() ? kLoginTimeoutMs : kIdleTimeoutMs)) {
            // Chiusura regolare: l'utente e' uscito e il gettone non serve piu'.
            std::lock_guard lock(sessionsMutex_);
            sessions_.erase(token);
            return;
        }
        std::string answer;
        try {
            Reader in(message);
            const auto type = in.value<Message>();
            if (type == Message::Login || type == Message::Resume) {
                if (++attempts > kMaxAttempts) throw NetworkError("troppi tentativi di accesso");
                if (in.value<int>() != kProtocolVersion) {
                    answer = reply(Status::Incompatible, std::string("Client e server sono di versioni diverse: aggiornare il programma"));
                } else if (type == Message::Login) {
                    answer = login(in, token, client.peer);
                } else {
                    token = in.value<std::string>();
                    const auto resumed = sessionUser(token);
                    if (!resumed) token.clear();
                    answer = resumed ? reply(Status::Ok, *resumed) : reply(Status::SessionEnded, std::string("Sessione scaduta: accedere di nuovo"));
                }
            } else if (const auto current = token.empty() ? std::nullopt : sessionUser(token); !current) {
                token.clear();
                answer = reply(Status::SessionEnded, std::string("Sessione terminata: accedere di nuovo"));
            } else {
                answer = handle(type, in, token, *current);
            }
        } catch (const NetworkError&) {
            throw;
        } catch (const Forbidden& e) {
            log::warn("server", "comando negato utente={} indirizzo={}", user ? user->username : "-", client.peer);
            answer = reply(Status::Error, std::string(e.what()));
        } catch (const std::exception& e) {
            answer = reply(Status::Error, std::string(e.what()));
        }
        channel->send(answer, kSendTimeoutMs);
    }
}

// ---- Sessioni ---------------------------------------------------------------

std::string PlantServer::login(Reader& in, std::string& token, const std::string& peer) {
    std::string username, password;
    in(username, password);
    in.finish();
    LoginResult r;
    {
        std::lock_guard lock(loginMutex_);
        r = users_.login(username, password);
    }
    if (r.status == LoginStatus::Locked) return reply(Status::Locked, std::string("Troppi tentativi"), r.retrySec);
    if (r.status != LoginStatus::Ok) {
        log::warn("server", "accesso rifiutato indirizzo={}", peer);
        return reply(Status::Rejected, std::string("Nome utente o password non corretti"));
    }
    token = openSession(r.user);
    log::info("server", "client collegato utente={} indirizzo={}", r.user.username, peer);
    return reply(Status::Ok, r.user, token);
}

std::string PlantServer::openSession(const User& user) {
    std::string token(32, '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(token.data()), static_cast<ULONG>(token.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("Generatore casuale non disponibile");
    const TimeMs now = timeutil::now();
    std::lock_guard lock(sessionsMutex_);
    std::erase_if(sessions_, [now](const auto& s) { return now - s.second.lastUse > kSessionLife; });
    sessions_[token] = {user, now};
    return token;
}

std::optional<User> PlantServer::sessionUser(const std::string& token) {
    const TimeMs now = timeutil::now();
    std::lock_guard lock(sessionsMutex_);
    const auto it = sessions_.find(token);
    if (it == sessions_.end() || now - it->second.lastUse > kSessionLife) return std::nullopt;
    it->second.lastUse = now;
    return it->second.user;
}

void PlantServer::refreshSessions(const User& user, bool passwordChanged, const std::string& keep) {
    std::lock_guard lock(sessionsMutex_);
    std::erase_if(sessions_, [&](auto& s) {
        if (s.second.user.id != user.id) return false;
        const bool ends = !user.active || s.second.user.role != user.role || (passwordChanged && s.first != keep);
        s.second.user = user;
        return ends;
    });
}

// ---- Richieste ----------------------------------------------------------------

std::int64_t PlantServer::configVersion(std::shared_ptr<const AppConfig>& config) {
    std::lock_guard lock(configMutex_);
    config = app_.config();
    if (config != lastConfig_) { lastConfig_ = config; ++configVersion_; }
    return configVersion_;
}

std::string PlantServer::handle(Message type, Reader& in, const std::string& token, const User& user) {
    switch (type) {
        case Message::State: return state(in);
        case Message::Config: {
            in.finish();
            std::shared_ptr<const AppConfig> c;
            const auto version = configVersion(c);
            return reply(Status::Ok, version, *c);
        }
        case Message::Analytics: {
            const auto filter = in.value<FilterState>();
            checkFilter(filter);
            using Result = std::shared_ptr<const AnalyticsResult>;
            return reply(Status::Ok, *await<Result>([&](auto done) { app_.requestAnalyticsFor({}, filter, std::move(done)); }));
        }
        case Message::AlarmPage: {
            auto q = in.value<AlarmQuery>();
            if (static_cast<int>(q.sort) < 0 || q.sort > AlarmSort::Operator) throw std::runtime_error("Ordinamento non valido");
            q.limit = std::clamp(q.limit, 1, 500);
            q.offset = std::max(0, q.offset);
            return reply(Status::Ok, await<AlarmPage>([&](auto done) { app_.requestAlarmPageFor({}, q, std::move(done)); }));
        }
        case Message::Report: return report(in);
        case Message::Acknowledge: {
            require(user, Permission::AcknowledgeAlarms);
            app_.acknowledgeAlarm(in.value<std::int64_t>(), operatorIdOf(user));
            return reply(Status::Ok);
        }
        case Message::SetMode: {
            require(user, Permission::Configure);
            const auto mode = in.value<RunMode>();
            if (mode != RunMode::Simulation && mode != RunMode::Live) throw std::runtime_error("Modalità non valida");
            log::info("server", "cambio modalita utente={} modalita={}", user.username, toString(mode));
            app_.setMode(mode);
            return reply(Status::Ok);
        }
        case Message::SetSimulation: {
            require(user, Permission::Configure);
            const auto s = in.value<SimulationSettings>();
            validateSimulation(s);
            const auto c = app_.config();
            if (std::none_of(c->scenarios.begin(), c->scenarios.end(), [&](const auto& x) { return x.id == s.scenario; })) throw std::runtime_error("Scenario sconosciuto");
            log::info("server", "parametri del simulatore utente={}", user.username);
            app_.setSimulation(s);
            return reply(Status::Ok);
        }
        case Message::SetThresholds: {
            require(user, Permission::Configure);
            double good = 0, warning = 0;
            in(good, warning);
            if (!(good >= 0 && good <= 1 && warning >= 0 && warning <= good)) throw std::runtime_error("Soglie non valide");
            log::info("server", "soglie utente={} verde={} giallo={}", user.username, good, warning);
            app_.setThresholds(good, warning);
            return reply(Status::Ok);
        }
        case Message::Backup:
            require(user, Permission::Configure);
            return backup();
        case Message::Users:
            require(user, Permission::ManageUsers);
            return reply(Status::Ok, users_.users());
        case Message::SaveUser: {
            require(user, Permission::ManageUsers);
            User u;
            std::string password;
            in(u, password);
            const User saved = users_.save(u, password);
            log::info("server", "utente salvato da={} utente={}", user.username, saved.username);
            refreshSessions(saved, !password.empty(), token);
            app_.setUsers(toOperators(users_.users()));
            return reply(Status::Ok);
        }
        case Message::ChangePassword: {
            std::string current, next;
            in(current, next);
            std::lock_guard lock(loginMutex_);
            users_.changePassword(user.id, current, next);
            refreshSessions(user, true, token);
            return reply(Status::Ok);
        }
        case Message::Mappings:
            require(user, Permission::Configure);
            return reply(Status::Ok, awaitResult<std::vector<MachineMapping>>([&](auto done) { app_.requestMappings(std::move(done)); }));
        case Message::BrowsePlc: {
            require(user, Permission::Configure);
            std::string endpoint, parent;
            in(endpoint, parent);
            return reply(Status::Ok, awaitResult<std::vector<PlcClient::Node>>([&](auto done) { app_.browsePlc(endpoint, parent, std::move(done)); }));
        }
        case Message::ReadPlc: {
            require(user, Permission::Configure);
            std::string endpoint;
            std::vector<std::string> nodes;
            in(endpoint, nodes);
            return reply(Status::Ok, awaitResult<std::vector<PlcClient::Value>>([&](auto done) { app_.readPlc(endpoint, nodes, std::move(done)); }));
        }
        case Message::SaveMapping: {
            require(user, Permission::Configure);
            int machine = 0;
            PlcMapping mapping;
            in(machine, mapping);
            for (const auto& [value, status] : mapping.statusMap)
                if (static_cast<int>(status) < 0 || static_cast<int>(status) >= kStatusCount) throw std::runtime_error("Stato non valido");
            for (const auto& a : mapping.alarms) if (a.code < 0) throw std::runtime_error("Codice di allarme non valido");
            log::info("server", "mappatura utente={} macchina={}", user.username, machine);
            const auto error = await<std::string>([&](auto done) { app_.saveMapping(machine, mapping, std::move(done)); });
            if (!error.empty()) throw std::runtime_error(error);
            return reply(Status::Ok);
        }
        case Message::Setup:
            require(user, Permission::ManagePlant);
            return reply(Status::Ok, awaitResult<PlantSetup>([&](auto done) { app_.requestSetup(std::move(done)); }));
        case Message::SaveSetup: {
            require(user, Permission::ManagePlant);
            const auto setup = in.value<PlantSetup>();
            in.finish();
            log::info("server", "dati dello stabilimento utente={}", user.username);
            const auto error = await<std::string>([&](auto done) { app_.saveSetup(setup, std::move(done)); });
            if (!error.empty()) throw std::runtime_error(error);
            return reply(Status::Ok);
        }
        // Ognuno legge e modifica solo la propria: l'utente e' quello della sessione.
        case Message::Dashboard: return reply(Status::Ok, users_.dashboard(user.username));
        case Message::SaveDashboard: {
            const auto layout = in.value<std::string>();
            in.finish();
            users_.setDashboard(user.username, layout);
            return reply(Status::Ok);
        }
        case Message::Login:
        case Message::Resume: break;
    }
    throw std::runtime_error("Richiesta sconosciuta");
}

std::string PlantServer::state(Reader& in) {
    const auto since = in.value<TimeMs>();
    std::shared_ptr<const AppConfig> config;
    const auto version = configVersion(config);
    std::lock_guard lock(shared_->mutex);
    const bool fresh = shared_->snapshot && shared_->snapshot->ts != since;
    Writer w;
    w(Status::Ok, shared_->ready, shared_->message, version, fresh);
    if (fresh) w(*shared_->snapshot);
    return std::move(w.data);
}

std::string PlantServer::report(Reader& in) {
    ReportType type{};
    FilterState filter;
    bool pdf = false;
    in(type, filter, pdf);
    if (static_cast<int>(type) < 0 || static_cast<int>(type) >= kReportTypeCount) throw std::runtime_error("Report non valido");
    checkFilter(filter);
    static std::atomic<int> counter{0};
    const auto path = std::filesystem::temp_directory_path() / ("im_report_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++counter));
    const auto error = await<std::string>([&](auto done) {
        app_.requestReport(type, filter, pdf, pathToUtf8(path), [done](const std::string&, const std::string& e) { done(e); });
    });
    std::string content;
    {
        std::ifstream file(path, std::ios::binary);
        content.assign(std::istreambuf_iterator<char>(file), {});
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (!error.empty()) throw std::runtime_error(error);
    return reply(Status::Ok, content);
}

std::string PlantServer::backup() {
    const std::string name = "backup_" + timeutil::format(timeutil::now(), "%Y%m%d_%H%M%S") + ".db";
    const auto path = pathToUtf8(pathFromUtf8(app_.exportDirectory()) / name);
    const auto error = await<std::string>([&](auto done) { app_.backupDatabase(path, [done](const std::string&, const std::string& e) { done(e); }); });
    if (!error.empty()) throw std::runtime_error(error);
    return reply(Status::Ok, path);
}

}  // namespace im

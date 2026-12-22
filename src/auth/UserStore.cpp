#include "auth/UserStore.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>

#include "core/Time.h"
#include "logging/Log.h"

namespace im {
namespace {
constexpr int kSaltSize = 16, kHashSize = 32, kMinPassword = 8, kMaxPassword = 256;
constexpr const char* kColumns = "id,username,name,role,active,last_login";

std::string randomBytes(int n) {
    std::string s(static_cast<std::size_t>(n), '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(s.data()), static_cast<ULONG>(s.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("Generatore casuale non disponibile");
    return s;
}

std::string pbkdf2(const std::string& password, const std::string& salt, int iterations) {
    std::string out(kHashSize, '\0');
    const auto bytes = [](const std::string& s) { return reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())); };
    if (BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, bytes(password), static_cast<ULONG>(password.size()), bytes(salt), static_cast<ULONG>(salt.size()),
                              static_cast<ULONGLONG>(iterations), bytes(out), kHashSize, 0) != 0)
        throw std::runtime_error("Calcolo della chiave non riuscito");
    return out;
}

std::string toHex(const std::string& s) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (const unsigned char c : s) { out += digits[c >> 4]; out += digits[c & 15]; }
    return out;
}

std::string fromHex(const std::string& s) {
    const auto value = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    std::string out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out += static_cast<char>(value(s[i]) << 4 | value(s[i + 1]));
    return out;
}

void checkPassword(const std::string& p) {
    if (p.size() < kMinPassword) throw std::invalid_argument("La password deve avere almeno " + std::to_string(kMinPassword) + " caratteri");
    if (p.size() > kMaxPassword) throw std::invalid_argument("Password troppo lunga");
}

void checkUser(const User& u) {
    const bool valid = u.username.size() >= 2 && u.username.size() <= 32 &&
                       std::all_of(u.username.begin(), u.username.end(), [](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '.' || c == '_' || c == '-'); });
    if (!valid) throw std::invalid_argument("Nome utente non valido: da 2 a 32 lettere, cifre, punto, trattino");
    if (u.name.empty() || u.name.size() > 100) throw std::invalid_argument("Indicare nome e cognome");
    if (static_cast<int>(u.role) < 0 || static_cast<int>(u.role) >= kRoleCount) throw std::invalid_argument("Ruolo non valido");
}

User readUser(const Statement& st) {
    return {st.integer(0), st.text(1), st.text(2), static_cast<Role>(st.integer(3)), st.integer(4) != 0, st.int64(5)};
}
}  // namespace

std::string_view toString(Role role) {
    switch (role) {
        case Role::Operator: return "Operatore macchina";
        case Role::Maintainer: return "Manutentore";
        case Role::Administrator: return "Amministratore";
    }
    return "?";
}

std::vector<OperatorConfig> toOperators(const std::vector<User>& users) {
    std::vector<OperatorConfig> out;
    for (const auto& u : users) out.push_back({operatorIdOf(u), u.name, u.username});
    return out;
}

UserStore::UserStore(const std::string& path, int iterations) : db_(path, Database::Access::ReadWrite), iterations_(iterations) {
    int version = 0;
    if (auto st = db_.prepare("PRAGMA user_version"); st.step()) version = st.integer(0);
    if (version > 2) throw DatabaseError("Il database utenti e' stato creato da una versione piu' recente del programma", 0);
    if (version == 0)
        db_.transaction([&] {
            db_.exec(R"(
CREATE TABLE Users (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  username TEXT NOT NULL UNIQUE COLLATE NOCASE,
  name TEXT NOT NULL,
  role INTEGER NOT NULL CHECK (role BETWEEN 0 AND 2),
  active INTEGER NOT NULL DEFAULT 1,
  salt TEXT NOT NULL,
  hash TEXT NOT NULL,
  iterations INTEGER NOT NULL,
  last_login INTEGER NOT NULL DEFAULT 0,
  cached_at INTEGER NOT NULL DEFAULT 0,  -- chiave copiata dopo un accesso al server; 0 = utente locale
  failures INTEGER NOT NULL DEFAULT 0,
  locked_until INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE Settings (key TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID;
PRAGMA user_version=1;)");
        });
    if (version < 2)
        db_.transaction([&] { db_.exec("ALTER TABLE Users ADD COLUMN dashboard TEXT NOT NULL DEFAULT ''; PRAGMA user_version=2;"); });
    decoy_ = derive("decoy");
}

UserStore::Key UserStore::derive(const std::string& password) const {
    Key k{randomBytes(kSaltSize), {}, iterations_};
    k.hash = pbkdf2(password, k.salt, k.iterations);
    return k;
}

bool UserStore::matches(const Key& key, const std::string& password) {
    const std::string h = pbkdf2(password, key.salt, key.iterations);
    if (h.size() != key.hash.size()) return false;
    unsigned char diff = 0;  // tempo indipendente dal punto della differenza
    for (std::size_t i = 0; i < h.size(); ++i) diff |= static_cast<unsigned char>(h[i] ^ key.hash[i]);
    return diff == 0;
}

bool UserStore::empty() {
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("SELECT 1 FROM Users LIMIT 1");
    return !st.step();
}

std::vector<User> UserStore::users() {
    std::lock_guard lock(mutex_);
    std::vector<User> out;
    auto st = db_.prepare(std::string("SELECT ") + kColumns + " FROM Users ORDER BY name COLLATE NOCASE, id");
    while (st.step()) out.push_back(readUser(st));
    return out;
}

std::optional<User> UserStore::find(int id) {
    std::lock_guard lock(mutex_);
    auto st = db_.prepare(std::string("SELECT ") + kColumns + " FROM Users WHERE id=?");
    st.bind(1, id);
    return st.step() ? std::optional(readUser(st)) : std::nullopt;
}

LoginResult UserStore::login(const std::string& username, const std::string& password, TimeMs maxCacheAge) {
    if (password.size() > kMaxPassword) return {};
    std::optional<User> user;
    Key key = decoy_;
    TimeMs cachedAt = 0;
    const TimeMs now = timeutil::now();
    {
        // L'errore si conta prima del calcolo: tentativi in parallelo non aggirano il blocco.
        std::lock_guard lock(mutex_);
        auto st = db_.prepare(std::string("SELECT ") + kColumns + ",salt,hash,iterations,cached_at,failures,locked_until FROM Users WHERE username=?");
        st.bind(1, username);
        if (st.step()) {
            user = readUser(st);
            key = {fromHex(st.text(6)), fromHex(st.text(7)), st.integer(8)};
            cachedAt = st.int64(9);
            const int failures = st.integer(10) + 1;
            if (const TimeMs until = st.int64(11); until > now) return {LoginStatus::Locked, {}, static_cast<int>((until - now + 999) / 1000)};
            st.reset();
            // 30 s al quinto errore, poi il doppio a ogni errore fino a 15 minuti.
            const TimeMs wait = failures < kMaxFailures ? 0 : std::min<TimeMs>(15 * timeutil::kMinute, 30 * timeutil::kSecond << std::min(failures - kMaxFailures, 5));
            auto up = db_.prepare("UPDATE Users SET failures=?,locked_until=? WHERE id=?");
            up.bind(1, failures).bind(2, wait ? now + wait : std::int64_t{0}).bind(3, user->id).execute();
        }
    }
    const bool ok = matches(key, password);
    if (!user || !ok || !user->active) {
        log::warn("auth", "accesso rifiutato utente={}", user ? user->username : "sconosciuto");
        return {};
    }
    const bool expired = maxCacheAge > 0 && cachedAt > 0 && (now - cachedAt > maxCacheAge || cachedAt > now + timeutil::kHour);
    std::lock_guard lock(mutex_);
    auto up = db_.prepare("UPDATE Users SET failures=0,locked_until=0,last_login=? WHERE id=?");
    up.bind(1, expired ? user->lastLogin : now).bind(2, user->id).execute();
    if (expired) return {LoginStatus::Expired, {}, 0};
    user->lastLogin = now;
    log::info("auth", "accesso utente={} ruolo={}", user->username, toString(user->role));
    return {LoginStatus::Ok, *user, 0};
}

User UserStore::save(const User& input, const std::string& password) {
    checkUser(input);
    if (input.id == 0 || !password.empty()) checkPassword(password);
    std::optional<Key> key;
    if (!password.empty()) key = derive(password);

    std::lock_guard lock(mutex_);
    User out = input;
    db_.transaction([&] {
        {
            auto same = db_.prepare("SELECT 1 FROM Users WHERE username=? AND id<>?");
            if (same.bind(1, input.username).bind(2, input.id).step()) throw std::invalid_argument("Nome utente già esistente");
        }
        if (input.id == 0) {
            auto st = db_.prepare("INSERT INTO Users(username,name,role,active,salt,hash,iterations) VALUES(?,?,?,?,?,?,?) RETURNING id");
            st.bind(1, input.username).bind(2, input.name).bind(3, static_cast<int>(input.role)).bind(4, input.active ? 1 : 0)
                .bind(5, toHex(key->salt)).bind(6, toHex(key->hash)).bind(7, key->iterations);
            st.step();
            out.id = st.integer(0);
        } else {
            auto st = db_.prepare("UPDATE Users SET username=?,name=?,role=?,active=? WHERE id=? RETURNING id");
            if (!st.bind(1, input.username).bind(2, input.name).bind(3, static_cast<int>(input.role)).bind(4, input.active ? 1 : 0).bind(5, input.id).step())
                throw std::invalid_argument("Utente inesistente");
            st.reset();
            if (key) {
                auto up = db_.prepare("UPDATE Users SET salt=?,hash=?,iterations=?,failures=0,locked_until=0,cached_at=0 WHERE id=?");
                up.bind(1, toHex(key->salt)).bind(2, toHex(key->hash)).bind(3, key->iterations).bind(4, input.id).execute();
            }
        }
        auto admins = db_.prepare("SELECT 1 FROM Users WHERE role=2 AND active=1 LIMIT 1");
        if (!admins.step()) throw std::invalid_argument("Deve restare almeno un amministratore attivo");
    });
    log::info("auth", "utente salvato utente={} ruolo={} attivo={} password={}", out.username, toString(out.role), out.active, key ? "nuova" : "invariata");
    return out;
}

void UserStore::changePassword(int id, const std::string& current, const std::string& next) {
    const auto user = find(id);
    if (!user) throw std::invalid_argument("Utente inesistente");
    checkPassword(next);
    const auto result = login(user->username, current);
    if (result.status == LoginStatus::Locked) throw std::invalid_argument("Troppi tentativi: riprovare fra " + std::to_string(result.retrySec) + " secondi");
    if (result.status != LoginStatus::Ok) throw std::invalid_argument("La password attuale non è corretta");
    const Key key = derive(next);
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("UPDATE Users SET salt=?,hash=?,iterations=? WHERE id=?");
    st.bind(1, toHex(key.salt)).bind(2, toHex(key.hash)).bind(3, key.iterations).bind(4, id).execute();
    log::info("auth", "password cambiata utente={}", user->username);
}

void UserStore::cache(const User& u, const std::string& password) {
    const Key key = derive(password);
    const TimeMs now = timeutil::now();
    std::lock_guard lock(mutex_);
    auto st = db_.prepare(
        "INSERT INTO Users(username,name,role,active,salt,hash,iterations,last_login,cached_at) VALUES(?,?,?,1,?,?,?,?,?) "
        "ON CONFLICT(username) DO UPDATE SET name=excluded.name,role=excluded.role,active=1,salt=excluded.salt,hash=excluded.hash,"
        "iterations=excluded.iterations,last_login=excluded.last_login,cached_at=excluded.cached_at,failures=0,locked_until=0");
    st.bind(1, u.username).bind(2, u.name).bind(3, static_cast<int>(u.role)).bind(4, toHex(key.salt)).bind(5, toHex(key.hash))
        .bind(6, key.iterations).bind(7, now).bind(8, now).execute();
    log::info("auth", "chiave locale aggiornata utente={}", u.username);
}

void UserStore::rejectedByServer(const std::string& username, const std::string& password) {
    int id = 0;
    Key key;
    {
        std::lock_guard lock(mutex_);
        auto st = db_.prepare("SELECT id,salt,hash,iterations FROM Users WHERE username=? AND cached_at>0");
        if (!st.bind(1, username).step()) return;
        id = st.integer(0);
        key = {fromHex(st.text(1)), fromHex(st.text(2)), st.integer(3)};
    }
    if (!matches(key, password)) return;
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("DELETE FROM Users WHERE id=?");
    st.bind(1, id).execute();
    log::warn("auth", "chiave locale superata, cancellata utente={}", username);
}

std::string UserStore::dashboard(const std::string& username) {
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("SELECT dashboard FROM Users WHERE username=?");
    return st.bind(1, username).step() ? st.text(0) : std::string();
}

void UserStore::setDashboard(const std::string& username, const std::string& layout) {
    if (layout.size() > 4096) throw std::invalid_argument("Disposizione della Dashboard troppo lunga");
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("UPDATE Users SET dashboard=? WHERE username=? RETURNING id");
    if (!st.bind(1, layout).bind(2, username).step()) throw std::invalid_argument("Utente inesistente");
    st.reset();
}

std::string UserStore::setting(const std::string& key) {
    std::lock_guard lock(mutex_);
    auto st = db_.prepare("SELECT value FROM Settings WHERE key=?");
    return st.bind(1, key).step() ? st.text(0) : std::string();
}

void UserStore::setSetting(const std::string& key, const std::string& value) {
    std::lock_guard lock(mutex_);
    if (value.empty()) {
        auto st = db_.prepare("DELETE FROM Settings WHERE key=?");
        st.bind(1, key).execute();
    } else {
        auto st = db_.prepare("INSERT INTO Settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value");
        st.bind(1, key).bind(2, value).execute();
    }
}

}  // namespace im

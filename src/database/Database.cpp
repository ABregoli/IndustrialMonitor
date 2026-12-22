#include "database/Database.h"

#include <sqlite3.h>

namespace im {
namespace {
[[noreturn]] void raise(sqlite3* db, int rc, const std::string& context) {
    throw DatabaseError(context + ": " + (db ? sqlite3_errmsg(db) : sqlite3_errstr(rc)), rc);
}
}  // namespace

Statement::Statement(sqlite3* db, std::string_view sql) {
    const int rc = sqlite3_prepare_v2(db, sql.data(), static_cast<int>(sql.size()), &stmt_, nullptr);
    if (rc != SQLITE_OK) raise(db, rc, "Preparazione query");
}
Statement::~Statement() { sqlite3_finalize(stmt_); }

void Statement::check(int rc) const {
    if (rc != SQLITE_OK) raise(sqlite3_db_handle(stmt_), rc, "Parametro query");
}
Statement& Statement::bind(int i, std::int64_t v) { check(sqlite3_bind_int64(stmt_, i, v)); return *this; }
Statement& Statement::bind(int i, double v) { check(sqlite3_bind_double(stmt_, i, v)); return *this; }
Statement& Statement::bind(int i, const std::string& v) {
    check(sqlite3_bind_text(stmt_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT));
    return *this;
}
Statement& Statement::bindNull(int i) { check(sqlite3_bind_null(stmt_, i)); return *this; }

bool Statement::step() {
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    sqlite3* db = sqlite3_db_handle(stmt_);
    const std::string message = std::string("Esecuzione query: ") + sqlite3_errmsg(db);
    sqlite3_reset(stmt_);
    throw DatabaseError(message, rc);
}
void Statement::reset() {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
}
void Statement::execute() {
    while (step()) {}
    reset();
}
std::int64_t Statement::int64(int c) const { return sqlite3_column_int64(stmt_, c); }
double Statement::real(int c) const { return sqlite3_column_double(stmt_, c); }
std::string Statement::text(int c) const {
    const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, c));
    return p ? std::string(p, static_cast<std::size_t>(sqlite3_column_bytes(stmt_, c))) : std::string();
}
bool Statement::isNull(int c) const { return sqlite3_column_type(stmt_, c) == SQLITE_NULL; }

Database::Database(const std::string& path, Access access) {
    const int flags = (access == Access::ReadOnly ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) | SQLITE_OPEN_NOMUTEX;
    const int rc = sqlite3_open_v2(path.c_str(), &db_, flags, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message = "Apertura database " + path + ": " + (db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc));
        sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError(message, rc);
    }
    sqlite3_busy_timeout(db_, 5000);
    try {
        if (access == Access::ReadWrite) exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
        exec("PRAGMA foreign_keys=ON; PRAGMA cache_size=-8000; PRAGMA temp_store=MEMORY;");
    } catch (...) {
        sqlite3_close(db_);
        throw;
    }
}
Database::~Database() { sqlite3_close_v2(db_); }

void Database::exec(const std::string& sql) {
    char* error = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error);
    if (rc != SQLITE_OK) {
        const std::string message = error ? error : sqlite3_errstr(rc);
        sqlite3_free(error);
        throw DatabaseError("SQL: " + message, rc);
    }
}

void Database::transaction(const std::function<void()>& fn) {
    exec("BEGIN IMMEDIATE");
    try {
        fn();
        exec("COMMIT");
    } catch (...) {
        if (!sqlite3_get_autocommit(db_)) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void Database::backupTo(const std::string& path) {
    sqlite3* target = nullptr;
    int rc = sqlite3_open(path.c_str(), &target);
    if (rc == SQLITE_OK) {
        if (sqlite3_backup* b = sqlite3_backup_init(target, "main", db_, "main")) {
            // A blocchi, cosi' lo scrittore non resta fermo per tutta la copia.
            do {
                rc = sqlite3_backup_step(b, 256);
                if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) sqlite3_sleep(20);
            } while (rc == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED);
            sqlite3_backup_finish(b);
        }
        rc = sqlite3_errcode(target);
    }
    const std::string message = target ? sqlite3_errmsg(target) : "memoria insufficiente";
    sqlite3_close(target);
    if (rc != SQLITE_OK) throw DatabaseError("Backup: " + message, rc);
}

std::string Database::integrityCheck() {
    auto st = prepare("PRAGMA quick_check(1)");
    return st.step() ? st.text(0) : "nessun risultato";
}

}  // namespace im

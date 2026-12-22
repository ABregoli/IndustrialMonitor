#pragma once
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

struct sqlite3;
struct sqlite3_stmt;

namespace im {

class DatabaseError : public std::runtime_error {
public:
    DatabaseError(const std::string& what, int code) : std::runtime_error(what), code_(code) {}
    int code() const { return code_; }

private:
    int code_;
};

class Statement {
public:
    Statement(sqlite3* db, std::string_view sql);
    ~Statement();
    Statement(Statement&& o) noexcept : stmt_(o.stmt_) { o.stmt_ = nullptr; }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement& bind(int index, std::int64_t value);
    Statement& bind(int index, int value) { return bind(index, static_cast<std::int64_t>(value)); }
    Statement& bind(int index, double value);
    Statement& bind(int index, const std::string& value);
    Statement& bindNull(int index);
    Statement& bind(int index, const std::optional<std::int64_t>& value) { return value ? bind(index, *value) : bindNull(index); }

    bool step();            // vero se e' disponibile una riga
    void execute();         // step + reset, per i comandi senza risultato
    void reset();

    std::int64_t int64(int column) const;
    int integer(int column) const { return static_cast<int>(int64(column)); }
    double real(int column) const;
    std::string text(int column) const;
    bool isNull(int column) const;
    std::optional<std::int64_t> optionalInt64(int c) const { return isNull(c) ? std::nullopt : std::optional(int64(c)); }

private:
    void check(int rc) const;
    sqlite3_stmt* stmt_ = nullptr;
};

// Connessione SQLite in modalita' WAL. Ogni thread usa la propria connessione:
// un solo scrittore e lettori concorrenti che non lo bloccano.
class Database {
public:
    enum class Access { ReadWrite, ReadOnly };
    Database(const std::string& utf8Path, Access access);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void exec(const std::string& sql);
    Statement prepare(std::string_view sql) { return Statement(db_, sql); }
    // Esegue fn in una transazione; rollback se lancia.
    void transaction(const std::function<void()>& fn);
    void backupTo(const std::string& utf8Path);
    std::string integrityCheck();
    sqlite3* handle() { return db_; }

private:
    sqlite3* db_ = nullptr;
};

// Applica in ordine le migrazioni mancanti (PRAGMA user_version). Restituisce la versione finale.
int migrate(Database& db);
int latestSchemaVersion();

}  // namespace im

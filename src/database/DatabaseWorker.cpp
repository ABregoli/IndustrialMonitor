#include "database/DatabaseWorker.h"

#include <sqlite3.h>

#include "logging/Log.h"

namespace im {

// Oltre questo limite (ore di accumulo con database bloccato) si scartano i record piu' vecchi.
static constexpr std::size_t kQueueCapacity = 200'000;

DatabaseWorker::DatabaseWorker(std::unique_ptr<Database> db, int commitIntervalMs)
    : db_(std::move(db)), repository_(*db_), queue_(kQueueCapacity), commitIntervalMs_(commitIntervalMs), thread_([this] { loop(); }) {}

DatabaseWorker::~DatabaseWorker() { stop(); }

void DatabaseWorker::enqueue(Item item) {
    if (!queue_.push(std::move(item))) {
        ++failed_;
        log::error("database", "scrittura persa: coda piena o chiusa");
    }
}

void DatabaseWorker::stop() {
    queue_.close();
    if (thread_.joinable()) thread_.join();
}

void DatabaseWorker::apply(const Item& item) {
    if (const auto* p = std::get_if<ProductionRecord>(&item)) repository_.insertProduction(*p);
    else if (const auto* s = std::get_if<StateRecord>(&item)) repository_.upsertState(*s);
    else if (const auto* a = std::get_if<AlarmEvent>(&item)) repository_.upsertAlarm(*a);
}

void DatabaseWorker::commit(std::vector<Item>& batch) {
    if (batch.empty()) return;
    for (int attempt = 1; attempt <= 5; ++attempt) {
        try {
            db_->transaction([&] { for (const auto& i : batch) apply(i); });
            batch.clear();
            return;
        } catch (const DatabaseError& e) {
            const int primary = e.code() & 0xFF;
            const bool temporary = primary == SQLITE_BUSY || primary == SQLITE_LOCKED || primary == SQLITE_IOERR || primary == SQLITE_FULL;
            log::warn("database", "commit fallito tentativo={} record={} errore={}", attempt, batch.size(), e.what());
            if (!temporary) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(200 * attempt));
        } catch (const std::exception& e) {
            log::warn("database", "commit fallito record={} errore={}", batch.size(), e.what());
            break;
        }
    }
    // Un singolo record non valido non deve far perdere l'intero gruppo.
    for (const auto& i : batch) {
        try {
            db_->transaction([&] { apply(i); });
        } catch (const std::exception& e) {
            ++failed_;
            log::error("database", "record scartato errore={}", e.what());
        }
    }
    batch.clear();
}

void DatabaseWorker::loop() {
    std::vector<Item> batch;
    auto lastCommit = std::chrono::steady_clock::now();
    const auto interval = std::chrono::milliseconds(commitIntervalMs_);
    for (;;) {
        // Senza lavoro in sospeso il thread dorme finche' non arriva qualcosa.
        std::optional<Item> item = batch.empty() ? queue_.pop() : queue_.popFor(interval);
        if (item) {
            if (auto* job = std::get_if<Job>(&*item)) {
                commit(batch);
                try {
                    (*job)(*db_, repository_);
                } catch (const std::exception& e) {
                    log::error("database", "operazione fallita errore={}", e.what());
                }
                continue;
            }
            if (batch.empty()) lastCommit = std::chrono::steady_clock::now();
            batch.push_back(std::move(*item));
        }
        if (!batch.empty() && (!item || batch.size() >= 2000 || std::chrono::steady_clock::now() - lastCommit >= interval)) commit(batch);
        if (queue_.finished()) {
            commit(batch);
            return;
        }
    }
}

}  // namespace im

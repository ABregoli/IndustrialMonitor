#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "core/ThreadSafeQueue.h"
#include "core/Types.h"
#include "database/Repository.h"

namespace im {

// Thread proprietario dell'unica connessione in scrittura. Raggruppa le
// operazioni in transazioni e ritenta in caso di errore temporaneo.
class DatabaseWorker {
public:
    using Job = std::function<void(Database&, Repository&)>;

    DatabaseWorker(std::unique_ptr<Database> db, int commitIntervalMs);
    ~DatabaseWorker();

    void write(ProductionRecord r) { enqueue(std::move(r)); }
    void write(StateRecord r) { enqueue(std::move(r)); }
    void write(AlarmEvent e) { enqueue(std::move(e)); }
    void run(Job job) { enqueue(std::move(job)); }  // eseguito fuori dalla transazione dei record

    std::size_t pending() const { return queue_.size(); }
    std::uint64_t failedWrites() const { return failed_; }
    void stop();  // scrive tutto cio' che e' in coda e termina

private:
    using Item = std::variant<ProductionRecord, StateRecord, AlarmEvent, Job>;
    void enqueue(Item item);
    void loop();
    void commit(std::vector<Item>& batch);
    void apply(const Item& item);

    std::unique_ptr<Database> db_;
    Repository repository_;
    ThreadSafeQueue<Item> queue_;
    int commitIntervalMs_;
    std::atomic<std::uint64_t> failed_{0};
    std::thread thread_;
};

}  // namespace im

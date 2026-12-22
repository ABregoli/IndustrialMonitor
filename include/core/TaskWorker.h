#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace im {

// Thread singolo che esegue attivita' in ordine. Un'attivita' con chiave
// sostituisce quella pendente con la stessa chiave: cosi' una raffica di cambi
// di filtro produce un solo ricalcolo.
class TaskWorker {
public:
    explicit TaskWorker(std::string name);
    ~TaskWorker();
    TaskWorker(const TaskWorker&) = delete;
    TaskWorker& operator=(const TaskWorker&) = delete;

    void submit(std::function<void()> task, const std::string& key = {});
    void clearPending();
    // Completa l'attivita' in corso (e quelle pendenti se drain) e termina il thread.
    void stop(bool drain);

private:
    struct Item { std::string key; std::function<void()> task; };
    void run();

    std::string name_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Item> items_;
    bool stopping_ = false;
    std::thread thread_;
};

}  // namespace im

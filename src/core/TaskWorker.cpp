#include "core/TaskWorker.h"

#include <algorithm>
#include <exception>

#include "logging/Log.h"

namespace im {

TaskWorker::TaskWorker(std::string name) : name_(std::move(name)), thread_([this] { run(); }) {}
TaskWorker::~TaskWorker() { stop(false); }

void TaskWorker::submit(std::function<void()> task, const std::string& key) {
    {
        std::lock_guard lock(mutex_);
        if (stopping_) return;
        if (!key.empty()) {
            auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.key == key; });
            if (it != items_.end()) { it->task = std::move(task); return; }
        }
        items_.push_back({key, std::move(task)});
    }
    cv_.notify_one();
}

void TaskWorker::clearPending() {
    std::lock_guard lock(mutex_);
    items_.clear();
}

void TaskWorker::stop(bool drain) {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        if (!drain) items_.clear();
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void TaskWorker::run() {
    for (;;) {
        Item item;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !items_.empty(); });
            if (items_.empty()) return;
            item = std::move(items_.front());
            items_.pop_front();
        }
        try {
            item.task();
        } catch (const std::exception& e) {
            log::error("task", "worker={} errore={}", name_, e.what());
        }
    }
}

}  // namespace im

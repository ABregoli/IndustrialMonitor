#pragma once
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>

namespace im {

// Coda multi-produttore/multi-consumatore. Dopo close() i produttori vengono
// ignorati e i consumatori svuotano gli elementi rimasti prima di uscire.
template <typename T>
class ThreadSafeQueue {
public:
    explicit ThreadSafeQueue(std::size_t capacity = 0) : capacity_(capacity) {}

    // Se la coda e' limitata e piena scarta l'elemento piu' vecchio. Restituisce
    // falso quando un elemento e' andato perso (coda chiusa o piena).
    bool push(T value) {
        bool lossless = true;
        {
            std::lock_guard lock(mutex_);
            if (closed_) return false;
            if (capacity_ && items_.size() >= capacity_) { items_.pop_front(); lossless = false; }
            items_.push_back(std::move(value));
        }
        cv_.notify_one();
        return lossless;
    }

    std::optional<T> pop() {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [this] { return closed_ || !items_.empty(); });
        return take();
    }

    template <typename Rep, typename Period>
    std::optional<T> popFor(std::chrono::duration<Rep, Period> timeout) {
        std::unique_lock lock(mutex_);
        cv_.wait_for(lock, timeout, [this] { return closed_ || !items_.empty(); });
        return take();
    }

    void close() {
        { std::lock_guard lock(mutex_); closed_ = true; }
        cv_.notify_all();
    }

    bool finished() const { std::lock_guard lock(mutex_); return closed_ && items_.empty(); }
    std::size_t size() const { std::lock_guard lock(mutex_); return items_.size(); }

private:
    std::optional<T> take() {
        if (items_.empty()) return std::nullopt;
        std::optional<T> v(std::move(items_.front()));
        items_.pop_front();
        return v;
    }

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<T> items_;
    std::size_t capacity_;
    bool closed_ = false;
};

}  // namespace im

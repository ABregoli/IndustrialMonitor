#include "communication/AcquisitionService.h"

#include <algorithm>

#include "core/Time.h"
#include "logging/Log.h"

namespace im {

AcquisitionService::AcquisitionService(std::unique_ptr<IDataProvider> provider, Options options, Sink sink)
    : provider_(std::move(provider)), options_(options), sink_(std::move(sink)), thread_([this] { loop(); }) {}

AcquisitionService::~AcquisitionService() { stop(); }

void AcquisitionService::stop() {
    { std::lock_guard lock(mutex_); stopping_ = true; }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool AcquisitionService::waitFor(std::chrono::milliseconds d) {
    std::unique_lock lock(mutex_);
    return !cv_.wait_for(lock, d, [this] { return stopping_; });
}

void AcquisitionService::loop() {
    using clock = std::chrono::steady_clock;
    bool connected = false;
    int backoff = options_.reconnectMinMs;
    const auto period = std::chrono::milliseconds(options_.pollIntervalMs);
    auto next = clock::now();
    for (;;) {
        std::chrono::milliseconds wait = period;
        try {
            if (!connected) {
                provider_->connect();
                connected = true;
                backoff = options_.reconnectMinMs;
                next = clock::now();
                log::info("acquisition", "connesso sorgente={}", provider_->name());
            }
            sink_(provider_->read());
            next += period;
            const auto now = clock::now();
            if (next < now) next = now;  // lettura piu' lenta del periodo: nessuna rincorsa
            wait = std::chrono::duration_cast<std::chrono::milliseconds>(next - now);
        } catch (const std::exception& e) {
            log::warn("acquisition", "sorgente={} non disponibile, nuovo tentativo fra {} ms errore={}", provider_->name(), backoff, e.what());
            provider_->disconnect();
            connected = false;
            sink_({timeutil::now(), false, {}});  // le macchine risultano OFFLINE
            wait = std::chrono::milliseconds(backoff);
            backoff = std::min(backoff * 2, options_.reconnectMaxMs);
        }
        if (!waitFor(wait)) break;
    }
    provider_->disconnect();
}

}  // namespace im

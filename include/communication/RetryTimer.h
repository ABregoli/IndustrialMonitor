#pragma once
#include <algorithm>

#include "core/Time.h"

namespace im {

// Attesa crescente fra i tentativi di connessione a un singolo dispositivo:
// evita che uno spento rallenti la lettura degli altri.
class RetryTimer {
public:
    bool due() const { return timeutil::now() >= at_; }
    void reset() { at_ = 0; }
    void succeeded() { at_ = 0; backoffMs_ = kMinMs; }
    void failed() {
        at_ = timeutil::now() + backoffMs_;
        backoffMs_ = std::min(backoffMs_ * 2, kMaxMs);
    }

private:
    static constexpr int kMinMs = 1000, kMaxMs = 30000;
    TimeMs at_ = 0;
    int backoffMs_ = kMinMs;
};

}  // namespace im

#pragma once
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "communication/IDataProvider.h"

namespace im {

// Thread di acquisizione: interroga il provider a cadenza fissa e gestisce la
// riconnessione con attesa crescente.
class AcquisitionService {
public:
    struct Options { int pollIntervalMs = 1000; int reconnectMinMs = 1000; int reconnectMaxMs = 30000; };
    using Sink = std::function<void(AcquisitionSnapshot)>;

    AcquisitionService(std::unique_ptr<IDataProvider> provider, Options options, Sink sink);
    ~AcquisitionService();
    void stop();

private:
    void loop();
    bool waitFor(std::chrono::milliseconds d);  // falso se richiesto l'arresto

    std::unique_ptr<IDataProvider> provider_;
    Options options_;
    Sink sink_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::thread thread_;
};

}  // namespace im

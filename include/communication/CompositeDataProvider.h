#pragma once
#include <memory>
#include <vector>

#include "communication/IDataProvider.h"
#include "communication/RetryTimer.h"

namespace im {

// Unisce piu' sorgenti LIVE, ad esempio PLC Modbus TCP e OPC UA nello stesso
// stabilimento. La sorgente e' persa solo quando lo sono tutte.
class CompositeDataProvider : public IDataProvider {
public:
    explicit CompositeDataProvider(std::vector<std::unique_ptr<IDataProvider>> providers);

    RunMode mode() const override { return RunMode::Live; }
    std::string name() const override;
    void connect() override;
    void disconnect() override;
    AcquisitionSnapshot read() override;

private:
    struct Source {
        std::unique_ptr<IDataProvider> provider;
        RetryTimer retry;
        bool connected = false;
    };
    static bool ensureConnected(Source& s);
    static void lost(Source& s, const char* error);

    std::vector<Source> sources_;
};

}  // namespace im

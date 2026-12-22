#include "communication/CompositeDataProvider.h"

#include <iterator>
#include <stdexcept>

#include "logging/Log.h"

namespace im {

CompositeDataProvider::CompositeDataProvider(std::vector<std::unique_ptr<IDataProvider>> providers) {
    for (auto& p : providers) sources_.push_back({std::move(p), {}, false});
}

std::string CompositeDataProvider::name() const {
    std::string out;
    for (const auto& s : sources_) out += (out.empty() ? "" : " + ") + s.provider->name();
    return out;
}

void CompositeDataProvider::lost(Source& s, const char* error) {
    s.provider->disconnect();
    s.connected = false;
    s.retry.failed();
    log::warn("acquisition", "sorgente={} non disponibile errore={}", s.provider->name(), error);
}

bool CompositeDataProvider::ensureConnected(Source& s) {
    if (s.connected) return true;
    if (!s.retry.due()) return false;
    try {
        s.provider->connect();
        s.connected = true;
        s.retry.succeeded();
        log::info("acquisition", "connesso sorgente={}", s.provider->name());
    } catch (const std::exception& e) {
        lost(s, e.what());
    }
    return s.connected;
}

void CompositeDataProvider::connect() {
    bool any = false;
    for (auto& s : sources_) {
        s.retry.reset();
        any = ensureConnected(s) || any;
    }
    if (!any) throw std::runtime_error("nessuna sorgente raggiungibile");
}

void CompositeDataProvider::disconnect() {
    for (auto& s : sources_) {
        s.provider->disconnect();
        s.connected = false;
    }
}

AcquisitionSnapshot CompositeDataProvider::read() {
    // Le macchine assenti dall'istantanea risultano OFFLINE.
    AcquisitionSnapshot out;
    for (auto& s : sources_) {
        if (!ensureConnected(s)) continue;
        try {
            auto part = s.provider->read();
            out.samples.insert(out.samples.end(), std::make_move_iterator(part.samples.begin()), std::make_move_iterator(part.samples.end()));
            out.connected = true;
        } catch (const std::exception& e) {
            lost(s, e.what());
        }
    }
    if (!out.connected) throw std::runtime_error("tutte le sorgenti sono disconnesse");
    out.ts = timeutil::now();
    return out;
}

}  // namespace im

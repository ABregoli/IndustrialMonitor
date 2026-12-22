#include "communication/PlcExplorer.h"

#include <chrono>
#include <stdexcept>

namespace im {

PlcExplorer::PlcExplorer(OptionsSource options, int idleMs) : options_(std::move(options)), idleMs_(idleMs), thread_([this] { run(); }) {}
PlcExplorer::~PlcExplorer() { stop(); }

void PlcExplorer::stop() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        tasks_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void PlcExplorer::submit(std::function<void()> task) {
    {
        std::lock_guard lock(mutex_);
        if (stopping_) return;
        tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void PlcExplorer::run() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        if (!wake_.wait_for(lock, std::chrono::milliseconds(idleMs_), [this] { return stopping_ || !tasks_.empty(); })) {
            client_.reset();
            continue;
        }
        if (stopping_) break;
        auto task = std::move(tasks_.front());
        tasks_.pop_front();
        lock.unlock();
        task();
        task = nullptr;
        lock.lock();
    }
    client_.reset();
}

OpcUaClient& PlcExplorer::client(const std::string& endpoint) {
    if (!endpoint.starts_with("opc.tcp://") || endpoint.size() == 10) throw std::runtime_error("L'indirizzo deve avere la forma opc.tcp://host:porta");
    if (client_ && endpoint_ == endpoint && client_->connected()) return *client_;
    client_.reset();
    auto fresh = std::make_unique<OpcUaClient>(endpoint, options_());
    fresh->connect({});
    client_ = std::move(fresh);
    endpoint_ = endpoint;
    return *client_;
}

void PlcExplorer::browse(const std::string& endpoint, const std::string& parent, NodesCallback done) {
    submit([this, endpoint, parent, done = std::move(done)] {
        std::vector<OpcUaClient::Node> nodes;
        std::string error;
        try {
            nodes = client(endpoint).browse(parent);
        } catch (const std::exception& e) {
            error = e.what();
        }
        done(std::move(nodes), error);
    });
}

void PlcExplorer::read(const std::string& endpoint, std::vector<std::string> nodes, ValuesCallback done) {
    submit([this, endpoint, nodes = std::move(nodes), done = std::move(done)] {
        std::vector<OpcUaClient::Value> values;
        std::string error;
        try {
            values = client(endpoint).read(nodes);
        } catch (const std::exception& e) {
            error = e.what();
        }
        done(std::move(values), error);
    });
}

}  // namespace im

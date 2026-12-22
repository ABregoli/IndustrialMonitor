#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "communication/PlcClient.h"

namespace im {

// Consultazione dei nodi di un PLC per la mappatura, separata dall'acquisizione.
// Un solo collegamento alla volta, chiuso dopo un breve inutilizzo: molti PLC
// accettano poche sessioni. Le callback arrivano dal thread interno.
class PlcExplorer {
public:
    using Factory = std::function<std::unique_ptr<PlcClient>(const std::string& endpoint)>;  // usata a ogni connessione; puo' lanciare
    using NodesCallback = std::function<void(std::vector<PlcClient::Node> nodes, const std::string& error)>;
    using ValuesCallback = std::function<void(std::vector<PlcClient::Value> values, const std::string& error)>;

    explicit PlcExplorer(Factory create, int idleMs = 15'000);
    ~PlcExplorer();
    void browse(const std::string& endpoint, const std::string& parent, NodesCallback done);
    void read(const std::string& endpoint, std::vector<std::string> nodes, ValuesCallback done);
    void stop();

private:
    void submit(std::function<void()> task);
    void run();
    PlcClient& client(const std::string& endpoint);

    Factory create_;
    int idleMs_;
    std::unique_ptr<PlcClient> client_;  // solo thread interno
    std::string endpoint_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> tasks_;
    bool stopping_ = false;
    std::thread thread_;
};

}  // namespace im

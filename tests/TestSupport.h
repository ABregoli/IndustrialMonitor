#pragma once
#include <process.h>

#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/Config.h"
#include "core/IUiDispatcher.h"
#include "core/Path.h"
#include "core/Time.h"

namespace im::test {

class TempDir {
public:
    TempDir() {
        static int counter = 0;
        path_ = std::filesystem::temp_directory_path() / ("im_test_" + std::to_string(_getpid()) + "_" + std::to_string(timeutil::now()) + "_" + std::to_string(++counter));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path_, ec); }
    std::string file(const std::string& name) const { return pathToUtf8(path_ / pathFromUtf8(name)); }
    std::string str() const { return pathToUtf8(path_); }

private:
    std::filesystem::path path_;
};

inline std::vector<ShiftConfig> threeShifts() {
    return {{1, "Mattina", 360, 840, 0x7F, {{600, 15}}}, {2, "Pomeriggio", 840, 1320, 0x7F, {}}, {3, "Notte", 1320, 360, 0x7F, {{120, 15}}}};
}

inline MachineConfig machine(int id, double cycle = 10, int line = 1) {
    MachineConfig m;
    m.id = id;
    m.code = "M0" + std::to_string(id);
    m.name = "Macchina";
    m.lineId = line;
    m.shiftTarget = 1000;
    m.oee.idealCycleSec = cycle;
    return m;
}

// Esegue le azioni destinate alla GUI nel thread del test.
class QueueDispatcher : public IUiDispatcher {
public:
    void post(std::function<void()> a) override { std::lock_guard l(m_); q_.push_back(std::move(a)); }
    void drain() {
        std::vector<std::function<void()>> now;
        { std::lock_guard l(m_); now.swap(q_); }
        for (auto& a : now) a();
    }
    bool waitUntil(const std::function<bool()>& done, int timeoutMs = 30000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < end) {
            drain();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }

private:
    std::mutex m_;
    std::vector<std::function<void()>> q_;
};

}  // namespace im::test

#pragma once
#include <mutex>
#include <vector>

#include "core/IUiDispatcher.h"

namespace im::ui {

// Porta le azioni dei thread secondari nel ciclo eventi FLTK tramite Fl::awake.
class FltkDispatcher : public IUiDispatcher {
public:
    FltkDispatcher();
    ~FltkDispatcher() override;
    void post(std::function<void()> action) override;
    // Da qui in poi le azioni vengono ignorate (chiusura dell'applicazione).
    void close();

private:
    static void onAwake(void*);
    void run();
    std::mutex mutex_;
    std::vector<std::function<void()>> actions_;
    bool closed_ = false;
};

}  // namespace im::ui

#include "ui/FltkDispatcher.h"

#include <FL/Fl.H>

#include "logging/Log.h"

namespace im::ui {
namespace {
FltkDispatcher* instance = nullptr;  // letto e scritto solo dal thread GUI
}

FltkDispatcher::FltkDispatcher() {
    instance = this;
    Fl::lock();  // abilita il supporto multithread di FLTK
}

FltkDispatcher::~FltkDispatcher() {
    close();
    instance = nullptr;
}

void FltkDispatcher::close() {
    std::lock_guard lock(mutex_);
    closed_ = true;
    actions_.clear();
}

void FltkDispatcher::post(std::function<void()> action) {
    bool wake = false;
    {
        std::lock_guard lock(mutex_);
        if (closed_) return;
        wake = actions_.empty();  // un solo risveglio per gruppo di azioni
        actions_.push_back(std::move(action));
    }
    if (wake) Fl::awake(onAwake, nullptr);
}

void FltkDispatcher::onAwake(void*) { if (instance) instance->run(); }

void FltkDispatcher::run() {
    std::vector<std::function<void()>> now;
    { std::lock_guard lock(mutex_); now.swap(actions_); }
    for (auto& a : now) {
        try {
            a();
        } catch (const std::exception& e) {
            log::error("ui", "aggiornamento fallito errore={}", e.what());
        }
    }
}

}  // namespace im::ui

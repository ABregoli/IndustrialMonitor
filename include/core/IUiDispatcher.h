#pragma once
#include <functional>

namespace im {

// Unico canale consentito dai thread secondari verso la GUI.
class IUiDispatcher {
public:
    virtual ~IUiDispatcher() = default;
    virtual void post(std::function<void()> action) = 0;
};

}  // namespace im

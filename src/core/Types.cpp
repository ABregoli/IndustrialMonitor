#include "core/Types.h"

namespace im {
namespace {
template <std::size_t N>
std::string_view pick(const std::array<std::string_view, N>& names, int i) {
    return i >= 0 && i < static_cast<int>(N) ? names[static_cast<std::size_t>(i)] : std::string_view("?");
}
}  // namespace

std::string_view toString(RunMode m) { return m == RunMode::Simulation ? "SIMULATION" : "LIVE"; }

std::string_view toString(MachineStatus s) {
    static constexpr std::array<std::string_view, 6> n{"RUNNING", "STOPPED", "ALARM", "WARNING", "MAINTENANCE", "OFFLINE"};
    return pick(n, static_cast<int>(s));
}
std::string_view toString(StopReason r) {
    static constexpr std::array<std::string_view, 8> n{"-", "Microfermo", "Mancanza materiale", "Attrezzaggio",
                                                       "Assenza operatore", "Allarme", "Manutenzione", "Comunicazione assente"};
    return pick(n, static_cast<int>(r));
}
std::string_view toString(AlarmSeverity s) {
    static constexpr std::array<std::string_view, 5> n{"Critical", "High", "Medium", "Low", "Information"};
    return pick(n, static_cast<int>(s));
}
std::string_view toString(AlarmState s) {
    static constexpr std::array<std::string_view, 3> n{"Attivo", "Riconosciuto", "Risolto"};
    return pick(n, static_cast<int>(s));
}
}  // namespace im

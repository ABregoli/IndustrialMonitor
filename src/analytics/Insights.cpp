#include <algorithm>
#include <cstdio>

#include "analytics/Analytics.h"
#include "core/Time.h"
#include "oee/OeeCalculator.h"

namespace im::analytics {
namespace {
std::string pct(double v, int decimals = 1) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f%%", decimals, v * 100.0);
    std::replace(buf, buf + sizeof buf, '.', ',');
    return buf;
}
}  // namespace

// Regole esplicite, non un modello predittivo: ogni suggerimento deriva da una
// perdita misurata nel periodo e ne stima il recupero in punti di OEE.
std::vector<Insight> buildInsights(const AnalyticsResult& r, const AppConfig& config) {
    std::vector<Insight> out;
    const double planned = r.total.plannedS;
    if (planned <= 0) return out;
    const auto selected = [&](int id) { return std::find(r.scope.begin(), r.scope.end(), id) != r.scope.end(); };
    const OeeValue overall = oee::compute(r.total);
    const double pq = overall.performance.value_or(0) * overall.quality.value_or(0);

    // 1. Macchina che, portata al target, restituisce piu' OEE alla selezione.
    Insight worst;
    for (const auto& [id, s] : r.byMachine) {
        const auto* cfg = config.machine(id);
        if (!cfg || !selected(id) || s.plannedS <= 0) continue;
        const OeeValue v = oee::compute(s, cfg->oee.capPerformance);
        const double gain = (cfg->oee.targetOee - v.oee.value_or(0)) * s.plannedS / planned;
        if (gain <= worst.oeeGain) continue;
        const LossBreakdown l = oee::losses(s);
        const char* cause = "fermi";
        if (l.speedS >= l.availabilityS && l.speedS >= l.qualityS) cause = "velocità ridotta";
        else if (l.qualityS >= l.availabilityS) cause = "scarti";
        worst = {"Riportare " + cfg->code + " " + cfg->name + " al target",
                 "OEE " + pct(v.oee.value_or(0)) + " contro un target di " + pct(cfg->oee.targetOee, 0) + ". Perdita principale: " + cause + ".",
                 id, gain};
    }
    if (worst.oeeGain > 0) out.push_back(worst);

    // 2. Allarme che costa piu' tempo di fermo: recupero stimato dimezzandone la durata.
    const AlarmCodeStat* costly = nullptr;
    const auto causes = alarmCauses(r.alarmEvents);
    for (const auto& a : r.alarms.byCode) {
        const bool stops = std::any_of(causes.begin(), causes.end(), [&](const auto& e) { return e.code == a.code && e.causesStop; });
        if (stops && (!costly || a.totalDurationS > costly->totalDurationS)) costly = &a;
    }
    if (costly) {
        out.push_back({"Dimezzare i fermi per \"" + costly->description + "\"",
                       "Allarme " + std::to_string(costly->code) + ": " + std::to_string(costly->count) + " eventi, " +
                           timeutil::formatDuration(costly->totalDurationS) + " di fermo complessivo.",
                       0, 0.5 * costly->totalDurationS / planned * pq});
    }

    // 3. Causa di fermo non legata ad allarmi.
    static constexpr const char* advice[kStopReasonCount] = {
        "", "Verificare alimentazione, sensori e taratura.", "Rivedere scorte a bordo linea e logistica interna.",
        "Applicare SMED per ridurre i tempi di attrezzaggio.", "Rivedere la copertura del presidio nei turni.", "", "", ""};
    int reason = 0;
    for (int i = 1; i <= static_cast<int>(StopReason::OperatorAbsent); ++i)
        if (r.stopsByReason[static_cast<std::size_t>(i)].seconds > r.stopsByReason[static_cast<std::size_t>(reason)].seconds) reason = i;
    if (const auto& s = r.stopsByReason[static_cast<std::size_t>(reason)]; reason && s.seconds > 0) {
        out.push_back({"Ridurre i fermi per " + std::string(toString(static_cast<StopReason>(reason))),
                       std::to_string(s.count) + " fermi, " + timeutil::formatDuration(s.seconds) + " persi. " + advice[reason],
                       0, 0.5 * s.seconds / planned * pq});
    }

    // 4. Qualita': macchina piu' distante dal proprio target.
    Insight quality;
    for (const auto& [id, s] : r.byMachine) {
        const auto* cfg = config.machine(id);
        if (!cfg || !selected(id) || s.total <= 0) continue;
        const double q = s.good / s.total;
        const double gain = (cfg->oee.targetQuality - q) * std::min(s.idealS, s.operatingS) / planned;
        if (gain > quality.oeeGain)
            quality = {"Ridurre gli scarti di " + cfg->code + " " + cfg->name,
                       "Scarto " + pct(1 - q) + " contro un massimo atteso di " + pct(1 - cfg->oee.targetQuality) + ".", id, gain};
    }
    if (quality.oeeGain > 0) out.push_back(quality);

    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.oeeGain > b.oeeGain; });
    return out;
}

}  // namespace im::analytics

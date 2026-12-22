#include "oee/OeeCalculator.h"

#include <algorithm>

namespace im::oee {

OeeValue compute(const OeeSums& s, bool capPerformance) {
    OeeValue v;
    if (s.plannedS <= 0) return v;
    v.availability = std::clamp(s.operatingS / s.plannedS, 0.0, 1.0);
    if (s.operatingS > 0) {
        v.performance = s.idealS / s.operatingS;
        if (capPerformance) v.performance = std::min(*v.performance, 1.0);
    }
    if (s.total > 0) v.quality = std::clamp(s.good / s.total, 0.0, 1.0);
    v.oee = (v.performance && v.quality) ? *v.availability * *v.performance * *v.quality : 0.0;
    return v;
}

LossBreakdown losses(const OeeSums& s) {
    LossBreakdown l;
    l.availabilityS = std::max(0.0, s.plannedS - s.operatingS);
    l.speedS = std::max(0.0, s.operatingS - s.idealS);
    if (s.total > 0) l.qualityS = std::min(s.idealS, s.operatingS) * s.scrap / s.total;
    return l;
}

}  // namespace im::oee

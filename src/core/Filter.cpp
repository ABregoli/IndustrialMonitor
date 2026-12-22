#include "core/Filter.h"

namespace im {
QuickRange quickRangeFromString(const std::string& t) {
    if (t == "last1h") return QuickRange::LastHour;
    if (t == "last24h") return QuickRange::Last24Hours;
    if (t == "last7d") return QuickRange::Last7Days;
    if (t == "last30d") return QuickRange::Last30Days;
    return QuickRange::Last8Hours;
}
}  // namespace im

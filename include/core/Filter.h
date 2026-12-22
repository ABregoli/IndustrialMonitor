#pragma once
#include <string>

#include "core/Types.h"

namespace im {

enum class QuickRange { LastHour, Last8Hours, Last24Hours, Last7Days, Last30Days, Custom };

// Filtro condiviso da tutte le viste. Id 0 = nessuna selezione.
struct FilterState {
    int lineId = 0;
    int machineId = 0;
    int shiftId = 0;
    QuickRange range = QuickRange::Last8Hours;
    TimeMs customFrom = 0;
    TimeMs customTo = 0;

    struct Interval { TimeMs from; TimeMs to; };
    Interval resolve(TimeMs now) const {
        constexpr TimeMs h = 3'600'000;
        switch (range) {
            case QuickRange::LastHour: return {now - h, now};
            case QuickRange::Last8Hours: return {now - 8 * h, now};
            case QuickRange::Last24Hours: return {now - 24 * h, now};
            case QuickRange::Last7Days: return {now - 7 * 24 * h, now};
            case QuickRange::Last30Days: return {now - 30 * 24 * h, now};
            case QuickRange::Custom: break;
        }
        return {customFrom, customTo};
    }
    bool rolling() const { return range != QuickRange::Custom; }
    bool operator==(const FilterState&) const = default;
};

QuickRange quickRangeFromString(const std::string& text);

}  // namespace im

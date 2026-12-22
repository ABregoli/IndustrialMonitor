#include "oee/ShiftCalendar.h"

#include <algorithm>

#include "core/Time.h"

namespace im {

std::vector<ShiftInstance> ShiftCalendar::instancesOn(TimeMs anyTime, int dayOffset) const {
    const std::tm base = timeutil::toLocal(anyTime);
    const int y = base.tm_year + 1900, m = base.tm_mon + 1, d = base.tm_mday + dayOffset;
    // Mezzogiorno evita ambiguita' nei cambi di ora legale.
    const std::tm day = timeutil::toLocal(timeutil::fromLocal(y, m, d, 12));
    const unsigned bit = 1u << ((day.tm_wday + 6) % 7);
    std::vector<ShiftInstance> out;
    for (const auto& s : shifts_) {
        if (!(s.daysMask & bit)) continue;
        ShiftInstance i;
        i.shiftId = s.id;
        i.date = (day.tm_year + 1900) * 10000 + (day.tm_mon + 1) * 100 + day.tm_mday;
        i.start = timeutil::fromLocal(y, m, d, 0, s.startMin);
        i.end = timeutil::fromLocal(y, m, d + (s.endMin <= s.startMin ? 1 : 0), 0, s.endMin);
        out.push_back(i);
    }
    return out;
}

ShiftInstance ShiftCalendar::resolve(TimeMs ts) const {
    TimeMs gapStart = timeutil::startOfDay(ts), gapEnd = timeutil::startOfDay(ts, 1);
    for (int day = -1; day <= 1; ++day) {
        for (const auto& i : instancesOn(ts, day)) {
            if (i.contains(ts)) return i;
            if (i.end <= ts) gapStart = std::max(gapStart, i.end);
            if (i.start > ts) gapEnd = std::min(gapEnd, i.start);
        }
    }
    const std::tm t = timeutil::toLocal(ts);
    return {0, (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday, gapStart, gapEnd};
}

ShiftInstance ShiftCalendar::previous(const ShiftInstance& current) const {
    for (int day = 0; day >= -15; --day) {
        ShiftInstance best;
        for (const auto& i : instancesOn(current.start, day))
            if (i.end <= current.start && i.end > best.end) best = i;
        if (best.shiftId) return best;
    }
    return {};
}

TimeMs ShiftCalendar::plannedMs(const ShiftInstance& shift, TimeMs from, TimeMs to) const {
    if (shift.shiftId == 0 || to <= from) return 0;
    TimeMs planned = to - from;
    const auto cfg = std::find_if(shifts_.begin(), shifts_.end(), [&](const auto& s) { return s.id == shift.shiftId; });
    if (cfg == shifts_.end()) return planned;
    for (const auto& b : cfg->breaks) {
        int offset = b.startMin - cfg->startMin;
        if (offset < 0) offset += 24 * 60;  // pausa dopo la mezzanotte
        const TimeMs bs = shift.start + offset * timeutil::kMinute;
        const TimeMs be = bs + b.minutes * timeutil::kMinute;
        planned -= std::max<TimeMs>(0, std::min(to, be) - std::max(from, bs));
    }
    return std::max<TimeMs>(0, planned);
}

}  // namespace im

#include "core/Time.h"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace im::timeutil {

TimeMs now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::tm toLocal(TimeMs ts) {
    std::tm out{};
    const std::time_t t = static_cast<std::time_t>(ts >= 0 ? ts / 1000 : (ts - 999) / 1000);
    localtime_s(&out, &t);
    return out;
}

TimeMs fromLocal(int year, int month, int day, int hour, int minute, int second) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    tm.tm_isdst = -1;
    return static_cast<TimeMs>(std::mktime(&tm)) * 1000;
}

TimeMs startOfDay(TimeMs ts, int dayOffset) {
    const std::tm t = toLocal(ts);
    return fromLocal(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday + dayOffset);
}

TimeMs startOfWeek(TimeMs ts) { return startOfDay(ts, -((toLocal(ts).tm_wday + 6) % 7)); }

TimeMs startOfMonth(TimeMs ts) {
    const std::tm t = toLocal(ts);
    return fromLocal(t.tm_year + 1900, t.tm_mon + 1, 1);
}

TimeMs utcOffset(TimeMs ts) {
    std::tm t = toLocal(ts);
    const std::time_t asUtc = _mkgmtime(&t);
    return (static_cast<TimeMs>(asUtc) - ts / 1000) * 1000;
}

std::string format(TimeMs ts, const char* fmt) {
    const std::tm t = toLocal(ts);
    char buf[64];
    const std::size_t n = std::strftime(buf, sizeof buf, fmt, &t);
    return std::string(buf, n);
}

std::optional<TimeMs> parse(const std::string& text) {
    int d = 0, mo = 0, y = 0, h = 0, mi = 0;
    const int n = sscanf_s(text.c_str(), "%d/%d/%d %d:%d", &d, &mo, &y, &h, &mi);
    if (n != 3 && n != 5) return std::nullopt;
    if (y < 1980 || y > 2200 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59) return std::nullopt;
    const TimeMs ts = fromLocal(y, mo, d, h, mi);
    if (toLocal(ts).tm_mday != d) return std::nullopt;  // es. 31/02
    return ts;
}

std::string formatDuration(double seconds) {
    if (!(seconds >= 0)) return "-";
    const long long s = std::llround(seconds);
    char buf[48];
    if (s >= 86400) std::snprintf(buf, sizeof buf, "%lldg %02lldh", s / 86400, s % 86400 / 3600);
    else if (s >= 3600) std::snprintf(buf, sizeof buf, "%lldh %02lldm", s / 3600, s % 3600 / 60);
    else if (s >= 60) std::snprintf(buf, sizeof buf, "%lldm %02llds", s / 60, s % 60);
    else std::snprintf(buf, sizeof buf, "%llds", s);
    return buf;
}

}  // namespace im::timeutil

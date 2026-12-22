#pragma once
#include <ctime>
#include <optional>
#include <string>

#include "core/Types.h"

namespace im::timeutil {

inline constexpr TimeMs kSecond = 1000;
inline constexpr TimeMs kMinute = 60 * kSecond;
inline constexpr TimeMs kHour = 60 * kMinute;
inline constexpr TimeMs kDay = 24 * kHour;

TimeMs now();
std::tm toLocal(TimeMs ts);
// Istante locale; i campi fuori intervallo vengono normalizzati (es. giorno 0).
TimeMs fromLocal(int year, int month, int day, int hour = 0, int minute = 0, int second = 0);
TimeMs startOfDay(TimeMs ts, int dayOffset = 0);
TimeMs startOfWeek(TimeMs ts);   // lunedi'
TimeMs startOfMonth(TimeMs ts);
TimeMs utcOffset(TimeMs ts);     // ora locale - UTC
std::string format(TimeMs ts, const char* fmt = "%d/%m/%Y %H:%M:%S");
std::optional<TimeMs> parse(const std::string& text);  // "gg/mm/aaaa [hh:mm]"
std::string formatDuration(double seconds);            // "2h 05m", "3m 20s"

}  // namespace im::timeutil

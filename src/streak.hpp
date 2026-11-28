#pragma once
#include <cstdint>
#include <cctype>
#include <ctime>
#include <stdexcept>
#include <optional>
#include <string>

namespace pocket {
enum class StreakOutcome { Mistake, Completed, ModeChanged };
enum class StreakResultChoice { Dismiss, NewStreak };
enum class StreakRecord { None, Day, Week, Month, Year, AllTime };

inline const char* streakBestLabel(StreakRecord period) {
    switch (period) {
    case StreakRecord::Day:
        return "daily best";
    case StreakRecord::Week:
        return "7-day best";
    case StreakRecord::Month:
        return "30-day best";
    case StreakRecord::Year:
        return "365-day best";
    case StreakRecord::AllTime:
        return "all-time best";
    case StreakRecord::None:
        return "";
    }
    return "";
}

inline std::string streakResultRecords(StreakRecord beaten, std::optional<size_t> previous, StreakRecord standing,
                                       std::optional<size_t> next) {
    std::string line;
    if (beaten != StreakRecord::None && previous)
        line = std::string("Previous ") + streakBestLabel(beaten) + ": " + std::to_string(*previous);
    if (standing != StreakRecord::None && next) {
        if (!line.empty())
            line += ", ";
        line += std::string(streakBestLabel(standing)) + ": " + std::to_string(*next);
        if (beaten == StreakRecord::None)
            line[0] = static_cast<char>(std::toupper(line[0]));
    }
    return line;
}

// Gregorian calendar ordinal, independent of DST and the length of a local day.
inline int64_t calendarDay(int year, int month, int day) {
    static constexpr int preceding[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const int64_t previous = year - 1;
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return 365 * previous + previous / 4 - previous / 100 + previous / 400 + preceding[month - 1] +
           (month > 2 && leap ? 1 : 0) + day;
}

inline int64_t wallTime() { return std::time(nullptr); }

inline int64_t localDay(int64_t timestamp = wallTime()) {
    const auto now = static_cast<std::time_t>(timestamp);
    const auto* date = std::localtime(&now);
    if (!date)
        throw std::runtime_error("Cannot read local calendar date");
    return calendarDay(date->tm_year + 1900, date->tm_mon + 1, date->tm_mday);
}

struct HotStreak {
    int64_t lastSolvedDay = 0, length = 0;
    int64_t current(int64_t today) const {
        return length && (lastSolvedDay == today || lastSolvedDay == today - 1) ? length : 0;
    }
    HotStreak solved(int64_t today) const {
        if (lastSolvedDay == today)
            return *this;
        return {today, lastSolvedDay == today - 1 ? length + 1 : 1};
    }
};
} // namespace pocket

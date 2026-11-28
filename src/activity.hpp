#pragma once
#include "streak.hpp"
#include <string>
#include <vector>
#include <stdexcept>
#include <cstdint>
#include <optional>
#include <cmath>

namespace pocket {
// Last recorded rating per active local day; no invented values for inactive days.
struct RatingTrendDay {
    std::string date;
    int64_t day = 0;
    double rating = 0;
};
struct ActivityDay {
    std::string date, month;
    int count, solved = 0;
    std::optional<double> minimumRating = {}, maximumRating = {};
    int streakScore = 0;
    StreakRecord streakRecord = StreakRecord::None;
    std::optional<double> rating = {}; // Last snapshot on or before this local date.
    int ratedCount = 0, ratedSolved = 0;
    std::string streakRecordLabel() const {
        switch (streakRecord) {
        case StreakRecord::AllTime:
            return "all-time record";
        case StreakRecord::Year:
            return "1 year record";
        case StreakRecord::Month:
            return "30 day record";
        case StreakRecord::Week:
            return "7 day record";
        default:
            return "";
        }
    }
    bool active(bool solvedOnly) const { return (solvedOnly ? solved : count) > 0; }
    std::string statisticsLabel() const {
        std::string label = "Rating: " + (rating ? std::to_string(std::lround(*rating)) : "--") +
                            "  Rated puzzles: " + std::to_string(ratedSolved) + "/" + std::to_string(ratedCount) +
                            "  Best streak: " + std::to_string(streakScore);
        switch (streakRecord) {
        case StreakRecord::AllTime:
            label += " (all-time best)";
            break;
        case StreakRecord::Year:
            label += " (1 year best)";
            break;
        case StreakRecord::Month:
            label += " (30 day best)";
            break;
        case StreakRecord::Week:
            label += " (7 day best)";
            break;
        default:
            break;
        }
        return label;
    }
};
struct ActivityCalendar {
    std::vector<ActivityDay> days;
    std::vector<RatingTrendDay> ratingTrend = {};
    int streakBestEver = 0, streakBest7 = 0, streakBest30 = 0, streakBest365 = 0;
    std::string streakBestEverDate = {};
    std::string recordsLabel() const {
        std::string label;
        auto append = [&](const std::string& record) {
            if (!label.empty())
                label += "   ";
            label += record;
        };
        if (streakBest7 > 0 && streakBest7 != streakBest30 && streakBest7 != streakBest365 &&
            streakBest7 != streakBestEver)
            append("7 days: " + std::to_string(streakBest7));
        if (streakBest30 > 0 && streakBest30 != streakBest365 && streakBest30 != streakBestEver)
            append("30 days: " + std::to_string(streakBest30));
        if (streakBest365 > 0 && streakBest365 != streakBestEver)
            append("1 year: " + std::to_string(streakBest365));
        if (streakBestEver > 0)
            append("All time: " + std::to_string(streakBestEver) +
                   (streakBestEverDate.empty() ? "" : " (" + streakBestEverDate + ")"));
        return label.empty() ? "" : "Best puzzle streak:   " + label;
    }
    // Spatial, toroidal navigation in the two-by-two quilt; skip future cells.
    int move(int selected, int dx, int dy) const {
        if (days.empty())
            return -1;
        if (selected < 0 || selected >= static_cast<int>(days.size()))
            return static_cast<int>(days.size()) - 1;
        const int band = selected / 91;
        int x = (band % 2) * 13 + (selected % 91) / 7;
        int y = (band / 2) * 7 + selected % 7;
        // 182 is the longest cycle (diagonal: lcm(26,14)).
        for (int step = 0; step < 182; ++step) {
            x = (x + dx + 26) % 26;
            y = (y + dy + 14) % 14;
            const int next = ((y / 7) * 2 + x / 13) * 91 + (x % 13) * 7 + y % 7;
            if (next < static_cast<int>(days.size()))
                return next;
        }
        return selected;
    }
    int activeDays() const {
        int n = 0;
        for (const auto& day : days)
            n += day.count > 0;
        return n;
    }
    void trim() {
        size_t first = 0;
        while (first < days.size() && days[first].count == 0 && days[first].streakScore == 0)
            ++first;
        if (first == days.size()) {
            days.clear();
            return;
        }
        days.erase(days.begin(), days.begin() + (first / 7) * 7);
        if (days.front().month.empty()) {
            // The most recent month in the first retained week supplies its label.
            const size_t end = days.size() < 7 ? days.size() - 1 : 6;
            days.front().month = std::string(1, "JFMAMJJASOND"[std::stoi(days[end].date.substr(5, 2)) - 1]);
        }
    }
};
} // namespace pocket

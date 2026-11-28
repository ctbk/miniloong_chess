#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>
#include <utility>

namespace pocket {
inline constexpr std::array<int, 10> performanceDays{{1, 2, 3, 7, 10, 14, 21, 30, 60, 90}};
// Lichess PuzzleDashboard.irrelevantThemes, including its hidden checkFirst tag.
inline bool performanceTheme(const std::string& tag) {
    static const std::array<const char*, 15> excluded{{"oneMove", "short", "long", "veryLong", "mateIn1", "mateIn2",
                                                       "mateIn3", "mateIn4", "mateIn5", "equality", "advantage",
                                                       "crushing", "master", "masterVsMaster", "checkFirst"}};
    return std::none_of(excluded.begin(), excluded.end(), [&](const char* value) { return tag == value; });
}
struct ThemePerformance {
    std::string theme;
    int count = 0, solved = 0;
    double averageRating = 0;
    int performance() const {
        return count ? static_cast<int>(averageRating) - 500 + static_cast<int>(std::lround(1000.0 * solved / count))
                     : 0;
    }
};
struct PerformancePeriod {
    static constexpr int ratingStep = 100;
    int days = 0, count = 0;
    std::vector<ThemePerformance> themes;
    ThemePerformance overall;
    std::pair<int, int> axisBounds() const {
        if (themes.empty())
            return {0, 0};
        int low = themes.front().performance(), high = low;
        for (const auto& theme : themes) {
            low = std::min(low, theme.performance());
            high = std::max(high, theme.performance());
        }
        return {int(std::floor(double(low) / ratingStep)) * ratingStep,
                int(std::ceil(double(high) / ratingStep)) * ratingStep};
    }
    void selectAxes() {
        std::sort(themes.begin(), themes.end(), [](const auto& a, const auto& b) {
            return a.count != b.count ? a.count > b.count : a.theme < b.theme;
        });
        if (themes.size() > 9)
            themes.resize(9);
        std::sort(themes.begin(), themes.end(), [](const auto& a, const auto& b) { return a.theme < b.theme; });
    }
};
struct PuzzlePerformance {
    std::vector<PerformancePeriod> periods;
};
} // namespace pocket

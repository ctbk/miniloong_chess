#pragma once
#include <cstddef>
#include <iterator>

namespace pocket {
// Shared with the offline catalog builder through streak_bands.def.
// Lower bound inclusive, upper bound exclusive; -1 means outside the ladder.
struct StreakBand {
    int low, high;
    size_t count;
};
inline constexpr StreakBand streakBands[]{
#define STREAK_BAND(low, high, count) {low, high, count},
#include "streak_bands.def"
#undef STREAK_BAND
};
inline int streakBand(double rating) {
    for (size_t i = 0; i < std::size(streakBands); ++i)
        if (rating >= streakBands[i].low && rating < streakBands[i].high)
            return int(i);
    return -1;
}
} // namespace pocket

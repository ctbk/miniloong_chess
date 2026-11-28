#pragma once
#include <algorithm>
#include <cstdint>

namespace pocket {
struct ActivityColor {
    uint8_t r, g, b;
};

inline constexpr ActivityColor activityRecordColor{166, 91, 91};

// Linearly interpolate from #26303b at 1 event to #e6ecf2 at 100+ events.
inline ActivityColor activityColor(int events) {
    const int step = std::clamp(events, 1, 100) - 1;
    const auto channel = [step](int from, int to) {
        return static_cast<uint8_t>((from * (99 - step) + to * step + 49) / 99);
    };
    return {channel(38, 230), channel(48, 236), channel(59, 242)};
}
} // namespace pocket

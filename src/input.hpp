#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <algorithm>
#include <cmath>

namespace pocket {
// SDL exposes ZL/L2 as an analog trigger. Hysteresis makes one press produce
// one action, without repeat or jitter around a single threshold.
class TriggerInput {
  public:
    bool set(int64_t source, int value) {
        auto& pressed = held[source];
        if (value <= 8000)
            pressed = false;
        if (value >= 16000 && !pressed) {
            pressed = true;
            return true;
        }
        return false;
    }
    void remove(int64_t source) { held.erase(source); }
    void clear() { held.clear(); }

  private:
    std::map<int64_t, bool> held;
};

// Cursor coordinates are 0..7; each direction steps by -1, 0, or 1.
inline int wrapBoardStep(int coordinate, int step) {
    return (coordinate + step + 8) % 8;
}

struct DirectionStep {
    int x = 0, y = 0;
    bool operator==(const DirectionStep& other) const { return x == other.x && y == other.y; }
};

// One clock for keyboard and controller repeat. Opposite directions cancel;
// perpendicular directions combine, including separate events in one SDL poll.
class DirectionInput {
  public:
    static constexpr double delay = 350, interval = 100;
    enum Direction { Up, Down, Left, Right };

    void set(int64_t source, Direction direction, bool pressed, double now) {
        auto& keys = held[source];
        if (keys[direction] == pressed)
            return;
        const auto before = vector();
        keys[direction] = pressed;
        const auto after = vector();
        if (!(before == after))
            next = now + delay;
        if (pressed) {
            // Retain a tap even if its release arrives in the same poll.
            // Merge simultaneous perpendicular presses into a single step.
            if (direction == Left || direction == Right)
                pending.x = after.x;
            else
                pending.y = after.y;
            if (after.x)
                pending.x = after.x;
            if (after.y)
                pending.y = after.y;
        }
    }

    DirectionStep take(double now) {
        if (pending.x || pending.y) {
            const auto result = pending;
            pending = {};
            return result;
        }
        const auto direction = vector();
        if ((direction.x || direction.y) && now >= next) {
            next = now + interval; // No catch-up burst after a slow frame.
            return direction;
        }
        return {};
    }

    void clear() {
        held.clear();
        pending = {};
        next = 0;
    }
    std::optional<double> nextDelay(double now) const {
        if (pending.x || pending.y)
            return 0;
        const auto direction = vector();
        if (direction.x || direction.y)
            return std::max(0.0, next - now);
        return {};
    }

  private:
    DirectionStep vector() const {
        std::array<bool, 4> keys{};
        for (const auto& source : held)
            for (int i = 0; i < 4; ++i)
                keys[i] = keys[i] || source.second[i];
        return {int(keys[Right]) - int(keys[Left]), int(keys[Down]) - int(keys[Up])};
    }
    std::map<int64_t, std::array<bool, 4>> held;
    DirectionStep pending;
    double next = 0;
};

// Never drop a landing frame when engine work keeps the game busy: the
// completed animation may have no further visual deadline to trigger a draw.
inline bool animationFrameDue(bool busy, unsigned movesLanded, double sinceDraw) {
    constexpr double frameIntervalMs = 16;
    return movesLanded != 0 || !busy || sinceDraw >= frameIntervalMs;
}

// Event-loop policy is independently testable, without SDL. A static screen
// waits indefinitely; movement uses one frame deadline, holds one boundary deadline.
inline int eventWaitTimeout(bool dirty, std::optional<double> visualDelay, std::optional<double> repeatDelay) {
    if (dirty)
        return 0;
    double delay = visualDelay ? std::max(0.0, *visualDelay) : -1;
    if (repeatDelay)
        delay = delay < 0 ? *repeatDelay : std::min(delay, *repeatDelay);
    return delay < 0 ? -1 : int(std::ceil(delay));
}
} // namespace pocket

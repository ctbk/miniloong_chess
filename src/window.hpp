#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

struct SDL_Window;
struct SDL_Renderer;
namespace pocket {
struct WindowSize {
    int width, height;
};

// Follow whichever dimension the user changed most, in exact 4:3 pixel units.
inline WindowSize proportionalSize(int width, int height, int previousWidth = 0, int previousHeight = 0) {
    const bool vertical = std::abs(height - previousHeight) * 4.0 / 3 > std::abs(width - previousWidth);
    const int units = std::clamp(static_cast<int>(std::lround(vertical ? height / 3.0 : width / 4.0)), 40, 1440);
    return {units * 4, units * 3};
}
// Pure resize negotiation: remember observations, never use an unacknowledged
// request as the baseline for another correction. SIZE_CHANGED can acknowledge
// a request, but only a user RESIZED event may initiate one.
class AspectCorrection {
  public:
    AspectCorrection(int width = 0, int height = 0) : observed{width, height} {}
    std::optional<WindowSize> observe(int width, int height, bool suspended = false, bool resized = true) {
        if (width <= 0 || height <= 0)
            return {};
        const WindowSize actual{width, height};
        if (suspended || requested) {
            // Accept success, refusal, or clamping without retrying. Also cancel
            // pending work when the OS takes control (fullscreen/maximize).
            observed = actual;
            requested.reset();
            return {};
        }
        if (!resized)
            return {};
        const auto previous = observed;
        observed = actual;
        if (width == previous.width && height == previous.height)
            return {};
        const auto target = proportionalSize(width, height, previous.width, previous.height);
        if (width == target.width && height == target.height)
            return {};
        requested = target;
        return requested;
    }

  private:
    WindowSize observed;
    std::optional<WindowSize> requested;
};
// Returns true only when a native constraint was installed successfully.
bool lockWindowAspect(SDL_Window* window);
void maintainWindowAspect(SDL_Window* window, AspectCorrection& correction, bool resized);
inline WindowSize pointsForDrawable(int targetWidth, int targetHeight, int windowWidth, int windowHeight,
                                    int drawableWidth, int drawableHeight) {
    return {static_cast<int>(std::lround(double(targetWidth) * windowWidth / drawableWidth)),
            static_cast<int>(std::lround(double(targetHeight) * windowHeight / drawableHeight))};
}
bool sizeDrawable(SDL_Window* window, SDL_Renderer* renderer, int width, int height);
} // namespace pocket

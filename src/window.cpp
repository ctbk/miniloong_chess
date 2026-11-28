#include "window.hpp"
#include <SDL.h>
#include <stdexcept>

#ifdef __APPLE__
bool lockMacWindowAspect(SDL_Window* window);
#endif

namespace pocket {
bool sizeDrawable(SDL_Window* window, SDL_Renderer* renderer, int width, int height) {
    int windowWidth, windowHeight, drawableWidth, drawableHeight;
    SDL_GetWindowSize(window, &windowWidth, &windowHeight);
    if (SDL_GetRendererOutputSize(renderer, &drawableWidth, &drawableHeight) != 0 || drawableWidth <= 0 ||
        drawableHeight <= 0)
        throw std::runtime_error("Cannot measure drawable size");
    const auto points = pointsForDrawable(width, height, windowWidth, windowHeight, drawableWidth, drawableHeight);
    if (points.width == windowWidth && points.height == windowHeight)
        return false;
    SDL_SetWindowSize(window, points.width, points.height);
    SDL_PumpEvents();
    return true;
}

bool lockWindowAspect(SDL_Window* window) {
    SDL_SetWindowMinimumSize(window, 160, 120);
#ifdef __APPLE__
    return lockMacWindowAspect(window);
#else
    return false;
#endif
}

void maintainWindowAspect(SDL_Window* window, AspectCorrection& correction, bool resized) {
    int width, height;
    SDL_GetWindowSize(window, &width, &height);
    const auto flags = SDL_GetWindowFlags(window);
    const bool suspended =
        flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (const auto size = correction.observe(width, height, suspended, resized))
        SDL_SetWindowSize(window, size->width, size->height);
}
} // namespace pocket

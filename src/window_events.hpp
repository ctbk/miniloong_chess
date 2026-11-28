#pragma once
#include <SDL_events.h>

namespace pocket {
inline bool windowNeedsRedraw(Uint8 event) {
    switch (event) {
    case SDL_WINDOWEVENT_EXPOSED:
    case SDL_WINDOWEVENT_SHOWN:
    case SDL_WINDOWEVENT_SIZE_CHANGED:
    case SDL_WINDOWEVENT_RESIZED:
    case SDL_WINDOWEVENT_FOCUS_GAINED:
    case SDL_WINDOWEVENT_RESTORED:
        return true;
    default:
        return false;
    }
}
} // namespace pocket

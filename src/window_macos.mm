#include <SDL.h>
#include <SDL_syswm.h>
#import <Cocoa/Cocoa.h>

// Constrain the actual Cocoa resize interaction, not merely the SDL viewport.
// Other backends use the portable resize correction in window.cpp.
bool lockMacWindowAspect(SDL_Window* window) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_COCOA && info.info.cocoa.window) {
        [info.info.cocoa.window setContentAspectRatio:NSMakeSize(4, 3)];
        return true;
    }
    return false;
}

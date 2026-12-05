#pragma once
#include "game.hpp"
#include <SDL_gamecontroller.h>

namespace pocket {
inline Action buttonAction(Uint8 button, bool menuOpensOptions = false) {
    switch (button) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP:
        return Action::Up;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        return Action::Down;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        return Action::Left;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        return Action::Right;
    case SDL_CONTROLLER_BUTTON_A:
        return Action::Confirm;
    case SDL_CONTROLLER_BUTTON_B:
        return Action::Cancel;
    case SDL_CONTROLLER_BUTTON_Y:
        return Action::ShowSolution;
    case SDL_CONTROLLER_BUTTON_BACK:
    case SDL_CONTROLLER_BUTTON_START:
        return menuOpensOptions ? Action::Quit : Action::More;
    case SDL_CONTROLLER_BUTTON_X:
        return Action::CycleDifficulty;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        return Action::Next;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        return Action::Retry;
    case SDL_CONTROLLER_BUTTON_GUIDE:
        return menuOpensOptions ? Action::More : Action::Quit;
    default:
        return Action::None;
    }
}
} // namespace pocket

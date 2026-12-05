#pragma once
#include "game.hpp"
#include <SDL_events.h>
#include <array>

namespace pocket {
struct KeyboardUpdate {
    Action action = Action::None;
    bool clearDirections = false;
    bool screenshot = false;
    int volumeStep = 0;
};

// SDL event policy only: no SDL initialization or global keyboard-state reads.
// OS shortcuts must not trigger application actions.
class KeyboardInput {
  public:
    explicit KeyboardInput(bool handheld = false, bool menuOpensOptions = false)
        : menuKeyAction_(handheld ? (menuOpensOptions ? Action::More : Action::Quit) : Action::None) {}
    void focus(bool focused) {
        focused_ = focused;
        blocked_.fill(false);
    }
    void suppressHeld(const Uint8* keys, int count) {
        if (!keys)
            return;
        for (int i = 0; i < count && i < SDL_NUM_SCANCODES; ++i)
            blocked_[i] = keys[i] != 0;
    }
    KeyboardUpdate update(const SDL_KeyboardEvent& event) {
        if (!focused_)
            return {Action::None, true};
        const auto key = event.keysym.sym;
        const int scan = event.keysym.scancode;
        const bool validScan = scan >= 0 && scan < SDL_NUM_SCANCODES;
        if (event.type == SDL_KEYUP) {
            if (validScan)
                blocked_[scan] = false;
            return {binding(key)};
        }
        if (validScan && blocked_[scan])
            return {Action::None, true};
        const bool modifier = key == SDLK_LGUI || key == SDLK_RGUI || key == SDLK_LCTRL || key == SDLK_RCTRL ||
                              key == SDLK_LALT || key == SDLK_RALT;
        if (event.type == SDL_KEYDOWN && (modifier || (event.keysym.mod & (KMOD_GUI | KMOD_CTRL | KMOD_ALT))))
            return {Action::None, true};
        if (event.repeat)
            return {};
        if (key == SDLK_F12)
            return {Action::None, false, true};
        if (key == SDLK_VOLUMEUP || key == SDLK_VOLUMEDOWN)
            return {Action::None, false, false, key == SDLK_VOLUMEUP ? 1 : -1};
        // Key-up still releases an already held direction if a modifier was
        // pressed meanwhile. Non-direction releases never dispatch actions.
        return {binding(key)};
    }

  private:
    Action binding(SDL_Keycode key) const {
        switch (key) {
        case SDLK_UP:
            return Action::Up;
        case SDLK_DOWN:
            return Action::Down;
        case SDLK_LEFT:
            return Action::Left;
        case SDLK_RIGHT:
            return Action::Right;
        case SDLK_RETURN:
        case SDLK_SPACE:
            return Action::Confirm;
        case SDLK_BACKSPACE:
            return Action::Cancel;
        case SDLK_n:
            return Action::Next;
        case SDLK_r:
            return Action::Retry;
        case SDLK_PAGEUP:
            return Action::PreviousActivityTab;
        case SDLK_PAGEDOWN:
            return Action::NextActivityTab;
        case SDLK_h:
        case SDLK_y:
            return Action::ShowSolution;
        case SDLK_d:
            return Action::CycleDifficulty;
        case SDLK_TAB:
            return Action::More;
        case SDLK_x:
            return Action::CycleActivity;
        case SDLK_ESCAPE:
            return Action::Quit;
        case SDLK_MENU:
            return menuKeyAction_;
        default:
            return Action::None;
        }
    }
    Action menuKeyAction_;
    bool focused_ = true;
    std::array<bool, SDL_NUM_SCANCODES> blocked_{};
};
} // namespace pocket

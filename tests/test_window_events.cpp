#include "window_events.hpp"
#include "keyboard.hpp"
#include "controller_input.hpp"
#include <iostream>
#include <stdexcept>

int main() {
    for (const auto event : {SDL_WINDOWEVENT_EXPOSED, SDL_WINDOWEVENT_SHOWN,
                            SDL_WINDOWEVENT_SIZE_CHANGED, SDL_WINDOWEVENT_RESIZED,
                            SDL_WINDOWEVENT_FOCUS_GAINED, SDL_WINDOWEVENT_RESTORED})
        if (!pocket::windowNeedsRedraw(event)) throw std::runtime_error("Window recovery event must redraw");
    for (const auto event : {SDL_WINDOWEVENT_NONE, SDL_WINDOWEVENT_FOCUS_LOST,
                            SDL_WINDOWEVENT_MOVED, SDL_WINDOWEVENT_MINIMIZED})
        if (pocket::windowNeedsRedraw(event)) throw std::runtime_error("Unrelated window event should not redraw");
    using pocket::Action;
    if (pocket::buttonAction(SDL_CONTROLLER_BUTTON_GUIDE) != Action::Quit ||
        pocket::buttonAction(SDL_CONTROLLER_BUTTON_GUIDE, true) != Action::More)
        throw std::runtime_error("Menu must quit by default and toggle Options in the alternate layout");
    for (const auto button : {SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_BACK})
        if (pocket::buttonAction(button) != Action::More || pocket::buttonAction(button, true) != Action::Quit)
            throw std::runtime_error("Start and Select must share the action opposite Menu");
    pocket::KeyboardInput keyboard;
    SDL_KeyboardEvent key{};
    key.type = SDL_KEYDOWN;
    key.keysym.sym = SDLK_MENU;
    key.keysym.scancode = SDL_SCANCODE_MENU;
    pocket::KeyboardInput handheld(true);
    pocket::KeyboardInput menuOpensOptions(true, true);
    if (handheld.update(key).action != Action::Quit || keyboard.update(key).action != Action::None ||
        menuOpensOptions.update(key).action != Action::More)
        throw std::runtime_error("Menu key must follow the handheld controller layout");
    key.repeat = 1;
    if (handheld.update(key).action != Action::None)
        throw std::runtime_error("Repeated Menu press must not quit");
    key.repeat = 0;
    key.keysym.mod = KMOD_CTRL;
    if (handheld.update(key).action != Action::None)
        throw std::runtime_error("Modified Menu press must not quit");
    key = {};
    key.type = SDL_KEYDOWN;
    // Cover every keyboard binding, not just assistance. OS shortcuts must not
    // skip/restart puzzles, change preferences, open More, select or quit either.
    for (auto symbol : {SDLK_h, SDLK_y, SDLK_TAB, SDLK_n, SDLK_r, SDLK_d, SDLK_x, SDLK_e,
                        SDLK_RETURN, SDLK_SPACE, SDLK_BACKSPACE, SDLK_ESCAPE, SDLK_PAGEUP, SDLK_PAGEDOWN,
                        SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT}) {
        key.keysym.sym = symbol;
        for (auto modifiers : {KMOD_LGUI, KMOD_RGUI, KMOD_LCTRL, KMOD_RCTRL, KMOD_LALT, KMOD_RALT,
                               static_cast<SDL_Keymod>(KMOD_GUI | KMOD_SHIFT)}) {
            key.keysym.mod = modifiers;
            const auto result = keyboard.update(key);
            if (result.action != Action::None || !result.clearDirections)
                throw std::runtime_error("Modified system shortcut reached gameplay");
        }
        key.keysym.mod = KMOD_NONE;
        keyboard.focus(false);
        if (keyboard.update(key).action != Action::None)
            throw std::runtime_error("Background key reached gameplay");
        keyboard.focus(true);
    }
    for (auto modifier : {SDLK_LGUI, SDLK_RGUI, SDLK_LCTRL, SDLK_RCTRL, SDLK_LALT, SDLK_RALT}) {
        key.keysym.sym = modifier;
        key.keysym.mod = KMOD_NONE;
        if (!keyboard.update(key).clearDirections)
            throw std::runtime_error("Starting an OS shortcut must discard pending keyboard directions");
    }
    key.keysym.sym = SDLK_PAGEUP;
    if (keyboard.update(key).action != Action::PreviousActivityTab)
        throw std::runtime_error("Page Up must select the previous Activity tab");
    key.keysym.sym = SDLK_PAGEDOWN;
    if (keyboard.update(key).action != Action::NextActivityTab)
        throw std::runtime_error("Page Down must select the next Activity tab");
    key.keysym.sym = SDLK_e;
    if (keyboard.update(key).action != Action::None) throw std::runtime_error("Removed E binding must remain unbound in all builds");
    key.keysym.sym = SDLK_h;
    if (keyboard.update(key).action != Action::ShowSolution)
        throw std::runtime_error("An intentional plain H must still demonstrate");
    key.keysym.mod = KMOD_SHIFT | KMOD_CAPS;
    if (keyboard.update(key).action != Action::ShowSolution)
        throw std::runtime_error("Shift/lock modifiers should not disable plain controls");
    key.repeat = 1;
    if (keyboard.update(key).action != Action::None)
        throw std::runtime_error("OS repeats must not trigger actions");
    key.repeat = 0;
    key.type = SDL_KEYUP; key.keysym.sym = SDLK_RIGHT; key.keysym.mod = KMOD_GUI;
    if (keyboard.update(key).action != Action::Right)
        throw std::runtime_error("Modified release must not leave an earlier direction held");
    // Adversarial switch sequence, not a captured trace of the reported bug:
    // Command-Tab, background H/Y, return with Command still held.
    key.type = SDL_KEYDOWN; key.keysym.sym = SDLK_TAB; key.keysym.mod = KMOD_GUI;
    if (keyboard.update(key).action != Action::None) throw std::runtime_error("Command-Tab opened More");
    keyboard.focus(false); key.keysym.mod = KMOD_NONE;
    for (auto symbol : {SDLK_h, SDLK_y}) {
        key.keysym.sym = symbol;
        if (keyboard.update(key).action != Action::None) throw std::runtime_error("Background assistance key accepted");
    }
    keyboard.focus(true); key.keysym.mod = KMOD_GUI;
    if (keyboard.update(key).action != Action::None) throw std::runtime_error("Returning system shortcut invoked assistance");
    // SDL may resynchronize held keys on focus gain without a fresh physical
    // press. Even an unmodified H must wait for release and a new press.
    std::array<Uint8, SDL_NUM_SCANCODES> held{};
    held[SDL_SCANCODE_H] = 1;
    keyboard.suppressHeld(held.data(), static_cast<int>(held.size()));
    key.keysym.sym = SDLK_h; key.keysym.scancode = SDL_SCANCODE_H; key.keysym.mod = KMOD_NONE;
    if (keyboard.update(key).action != Action::None) throw std::runtime_error("Focus synchronization key invoked assistance");
    key.type = SDL_KEYUP; keyboard.update(key);
    key.type = SDL_KEYDOWN;
    if (keyboard.update(key).action != Action::ShowSolution) throw std::runtime_error("Fresh deliberate H must work after release");
    key = {};
    key.type = SDL_KEYDOWN; key.keysym.sym = SDLK_F12; key.keysym.scancode = SDL_SCANCODE_F12;
    auto capture = keyboard.update(key);
    if (!capture.screenshot || capture.action != Action::None || capture.clearDirections)
        throw std::runtime_error("F12 must request capture without a gameplay action");
    key.repeat = 1;
    if (keyboard.update(key).screenshot) throw std::runtime_error("Repeated F12 captured");
    key.repeat = 0;
    for (auto modifiers : {KMOD_GUI, KMOD_CTRL, KMOD_ALT}) {
        key.keysym.mod = modifiers;
        if (keyboard.update(key).screenshot) throw std::runtime_error("Modified F12 captured");
    }
    key.keysym.mod = KMOD_NONE;
    keyboard.focus(false);
    if (keyboard.update(key).screenshot) throw std::runtime_error("Unfocused F12 captured");
    keyboard.focus(true);
    held.fill(0); held[SDL_SCANCODE_F12] = 1;
    keyboard.suppressHeld(held.data(), static_cast<int>(held.size()));
    if (keyboard.update(key).screenshot) throw std::runtime_error("Focus-held F12 captured");
    key.type = SDL_KEYUP;
    if (keyboard.update(key).screenshot) throw std::runtime_error("F12 release captured");
    key.type = SDL_KEYDOWN;
    if (!keyboard.update(key).screenshot) throw std::runtime_error("Fresh F12 after release did not capture");
    for (auto symbol : {SDLK_VOLUMEDOWN, SDLK_VOLUMEUP}) {
        key = {};
        key.type = SDL_KEYDOWN;
        key.keysym.sym = symbol;
        const auto volume = handheld.update(key);
        if (volume.action != Action::None || volume.volumeStep != (symbol == SDLK_VOLUMEUP ? 1 : -1))
            throw std::runtime_error("Volume key must step without a gameplay action");
        key.repeat = 1;
        if (handheld.update(key).volumeStep) throw std::runtime_error("Repeated volume key changed volume");
        key.repeat = 0;
        key.type = SDL_KEYUP;
        if (handheld.update(key).volumeStep) throw std::runtime_error("Volume key release changed volume");
        key.type = SDL_KEYDOWN;
        handheld.focus(false);
        if (handheld.update(key).volumeStep) throw std::runtime_error("Background volume key changed volume");
        handheld.focus(true);
    }
    std::cout << "Window/keyboard event policy tests passed (no SDL initialization)\n";
}

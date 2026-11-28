#pragma once
#include <SDL.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "game.hpp"
#include "controller.hpp"
#include "more.hpp"

// Development-only input replay. Events enter the normal SDL event queue;
// there is no alternate implementation of the game's input or move handling.
struct ReplayCommand {
    std::string kind, name, value;
    int line;
};
struct ReplayContext {
    const pocket::PuzzleController& puzzle;
    const pocket::MoreScreen& more;
    bool handheld;
    SDL_Window* window;
    SDL_Renderer* renderer;
    size_t moveSounds = 0, solutionSounds = 0, streakFailureSounds = 0;
    std::string evaluationLabel = {};
    bool explanationVisible = false;
    std::string explanationLabel = {};
};
void assertReplay(const ReplayCommand& command, const ReplayContext& context);
inline std::vector<ReplayCommand> loadReplay(const std::string& path) {
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("Cannot open replay: " + path);
    std::vector<ReplayCommand> commands;
    std::string line;
    int number = 0;
    while (std::getline(file, line)) {
        ++number;
        if (auto comment = line.find('#'); comment != std::string::npos)
            line.resize(comment);
        std::istringstream row(line);
        ReplayCommand command;
        command.line = number;
        if (!(row >> command.kind))
            continue;
        if (command.kind != "key" && command.kind != "button" && command.kind != "key-down" &&
            command.kind != "key-up" && command.kind != "button-down" && command.kind != "button-up" &&
            command.kind != "expect" && command.kind != "expect-now" && command.kind != "snapshot" &&
            command.kind != "wait" && command.kind != "resize" && command.kind != "axis" && command.kind != "focus")
            throw std::runtime_error("Unknown replay command at line " + std::to_string(number));
        if (!(row >> command.name))
            throw std::runtime_error("Missing replay argument");
        std::getline(row >> std::ws, command.value);
        const bool needsValue = command.kind == "expect" || command.kind == "expect-now" || command.kind == "resize" ||
                                command.kind == "axis";
        if (needsValue == command.value.empty())
            throw std::runtime_error("Invalid replay arguments at line " + std::to_string(number));
        commands.push_back(command);
    }
    if (commands.empty())
        throw std::runtime_error("Empty replay");
    return commands;
}

inline void pushReplayEvent(const ReplayCommand& command) {
    if (command.kind == "axis") {
        const auto axis = SDL_GameControllerGetAxisFromString(command.name.c_str());
        int value;
        std::istringstream input(command.value);
        if (axis == SDL_CONTROLLER_AXIS_INVALID || !(input >> value) || input.peek() != std::char_traits<char>::eof() ||
            value < -32768 || value > 32767)
            throw std::runtime_error("Invalid replay axis");
        SDL_Event event{};
        event.type = SDL_CONTROLLERAXISMOTION;
        event.caxis.axis = static_cast<Uint8>(axis);
        event.caxis.value = Sint16(value);
        if (SDL_PushEvent(&event) != 1)
            throw std::runtime_error("Could not queue replay axis");
        return;
    }
    if (command.name.back() == '+')
        throw std::runtime_error("Empty replay chord component");
    std::vector<SDL_Event> downs, ups;
    std::istringstream names(command.name);
    std::string name;
    while (std::getline(names, name, '+')) {
        SDL_Event down{}, up{};
        if (command.kind == "key" || command.kind == "key-down" || command.kind == "key-up") {
            const auto key = SDL_GetKeyFromName(name.c_str());
            if (key == SDLK_UNKNOWN)
                throw std::runtime_error("Unknown replay key: " + name);
            down.type = SDL_KEYDOWN;
            down.key.state = SDL_PRESSED;
            down.key.keysym.sym = key;
            up = down;
            up.type = SDL_KEYUP;
            up.key.state = SDL_RELEASED;
        } else {
            auto button = SDL_GameControllerGetButtonFromString(name.c_str());
            if (button == SDL_CONTROLLER_BUTTON_INVALID)
                throw std::runtime_error("Unknown replay button: " + name);
            down.type = SDL_CONTROLLERBUTTONDOWN;
            down.cbutton.state = SDL_PRESSED;
            down.cbutton.button = static_cast<Uint8>(button);
            up = down;
            up.type = SDL_CONTROLLERBUTTONUP;
            up.cbutton.state = SDL_RELEASED;
        }
        downs.push_back(down);
        ups.push_back(up);
    }
    const bool onlyUp = command.kind == "key-up" || command.kind == "button-up";
    const bool onlyDown = command.kind == "key-down" || command.kind == "button-down";
    if (!onlyUp)
        for (auto& event : downs)
            if (SDL_PushEvent(&event) != 1)
                throw std::runtime_error("Could not queue replay event");
    if (!onlyDown)
        for (auto& event : ups)
            if (SDL_PushEvent(&event) != 1)
                throw std::runtime_error("Could not queue replay event");
}

inline void saveScreenshot(SDL_Renderer* renderer, const std::string& path) {
    int width, height;
    if (SDL_GetRendererOutputSize(renderer, &width, &height) != 0)
        throw std::runtime_error(SDL_GetError());
    // Read the full output, including letterboxing, not just the logical viewport.
    // Flush before temporarily disabling logical coordinates. SDL2-compat otherwise
    // reads just the logical viewport and loses the widescreen letterbox offset.
    if (SDL_RenderFlush(renderer) != 0)
        throw std::runtime_error(SDL_GetError());
    int logicalWidth, logicalHeight;
    SDL_RenderGetLogicalSize(renderer, &logicalWidth, &logicalHeight);
    SDL_RenderSetLogicalSize(renderer, 0, 0);
    SDL_RenderSetViewport(renderer, nullptr);
    SDL_RenderSetScale(renderer, 1, 1);
    auto* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface)
        throw std::runtime_error(SDL_GetError());
    const bool failed =
        SDL_RenderReadPixels(renderer, nullptr, surface->format->format, surface->pixels, surface->pitch) != 0 ||
        SDL_SaveBMP(surface, path.c_str()) != 0;
    SDL_FreeSurface(surface);
    SDL_RenderSetLogicalSize(renderer, logicalWidth, logicalHeight);
    if (failed)
        throw std::runtime_error("Screenshot failed: " + std::string(SDL_GetError()));
}

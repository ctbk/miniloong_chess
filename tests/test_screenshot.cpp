#include "app.hpp"
#include "layout.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    try {
        if (argc != 4) throw std::runtime_error("Usage: test-screenshot CATALOG ASSETS OUTPUT");
        const auto original = fs::current_path();
        const auto output = fs::path(argv[3]) / ("screenshot-" + std::to_string(SDL_GetPerformanceCounter()));
        fs::create_directories(output);
        pocket::AppOptions options;
        options.pack = argv[1]; options.assets = argv[2]; options.progressPath = ":memory:";
        options.software = true; options.handheld = true;
        for (const bool failing : {false, true}) {
            const auto directory = output / (failing ? "failure" : "success");
            fs::create_directories(directory);
            fs::current_path(directory);
            if (failing) { std::ofstream blocked("screenshots"); blocked << "not a directory"; }
            {
                pocket::App app(options);
                int phase = 0;
                std::string fen;
                app.run([&] {
                    // A screenshot must return to the ordinary indefinite wait.
                    if (phase == 0) fen = app.devGame().inputBoard().getFen();
                    else if (app.devGame().inputBoard().getFen() != fen)
                        throw std::runtime_error("Screenshot changed the board");
                    if (!failing && phase > 0) {
                        size_t count = 0;
                        for (const auto& entry : fs::directory_iterator("screenshots")) {
                            auto* image = SDL_LoadBMP(entry.path().string().c_str());
                            if (!image) throw std::runtime_error(SDL_GetError());
                            const bool correctSize = image->w == pocket::logicalScreenWidth && image->h == pocket::logicalScreenHeight;
                            SDL_FreeSurface(image);
                            if (!correctSize) throw std::runtime_error("Screenshot dimensions changed");
                            ++count;
                        }
                        if (count != (phase == 3 ? 2u : 1u))
                            throw std::runtime_error("Wrong capture count (repeat or overwrite)");
                    }
                    SDL_Event event{};
                    if ((failing && phase == 1) || phase == 3) event.type = SDL_QUIT;
                    else {
                        event.type = SDL_KEYDOWN;
                        event.key.keysym.sym = SDLK_F12;
                        event.key.keysym.scancode = SDL_SCANCODE_F12;
                        event.key.repeat = phase == 1;
                    }
                    if (SDL_PushEvent(&event) != 1) throw std::runtime_error(SDL_GetError());
                    ++phase;
                });
            }
            // Remove only this test's isolated output, never user screenshots.
            if (failing) fs::remove("screenshots");
            else {
                for (const auto& entry : fs::directory_iterator("screenshots")) fs::remove(entry.path());
                fs::remove("screenshots");
            }
            fs::current_path(original);
            fs::remove(directory);
        }
        fs::remove(output);
        std::cout << "Interactive screenshot tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

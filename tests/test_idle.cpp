#include "app.hpp"
#include <iostream>

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("Usage: test-idle CATALOG");
        pocket::AppOptions options;
        options.pack = argv[1]; options.progressPath = ":memory:"; options.software = true;
        pocket::App app(options);
        // Observe the actual indefinite-wait decision, then quit through the
        // production event queue. CTest's timeout is only a deadlock watchdog.
        app.run([] {
            SDL_Event event{}; event.type = SDL_QUIT;
            if (SDL_PushEvent(&event) != 1) throw std::runtime_error(SDL_GetError());
        });
        if (app.stats().idleWaits != 1 || app.stats().draws == 0)
            throw std::runtime_error("Production loop did not idle: draws=" + std::to_string(app.stats().draws) +
                ", moving=" + std::to_string(app.stats().movingFrames) + ", idle waits=" + std::to_string(app.stats().idleWaits));
        // SDL_RendererInfo.flags reports capabilities on SDL2, not the active
        // swap interval; pacing is tested via real-loop counters/deadline tests.
        std::cout << "Idle loop tests passed (" << app.stats().draws << " draws, "
                  << app.stats().movingFrames << " moving frames, " << app.stats().idleWaits << " idle waits)\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

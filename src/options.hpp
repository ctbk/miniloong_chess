#pragma once
#include "database.hpp"
#include "layout.hpp"

namespace pocket {
struct AppOptions {
    AppOptions() {
        filter.attempted = AttemptFilter::Unattempted;
        filter.order = PuzzleOrder::Id;
        filter.adaptive = true;
    }
    std::string pack, assets = "assets", progressPath, replayPath, screenshot;
    std::string enginePathOverride; // Dependency injection for integration tests.
    std::string stockVolumePath;
    PuzzleFilter filter;
    int width = logicalScreenWidth, height = logicalScreenHeight;
    bool validateOnly = false, fullscreen = false, smoke = false, software = false;
    bool swapAB = false, handheld = false, profilePicker = false;
    bool menuOpensOptions = false;
};
} // namespace pocket

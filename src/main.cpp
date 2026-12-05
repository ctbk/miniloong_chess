#include "app.hpp"
#include "runtime_directory.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>

#ifndef POCKET_HANDHELD_DEFAULT
#define POCKET_HANDHELD_DEFAULT 0
#endif

namespace {
pocket::AppOptions parseOptions(int argc, char** argv) {
    pocket::AppOptions options;
    auto isMlp1 = [](const char* value) { return value && std::string(value) == "mlp1"; };
    options.handheld = POCKET_HANDHELD_DEFAULT || isMlp1(std::getenv("PLATFORM")) || isMlp1(std::getenv("DEVICE"));
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--fullscreen")
            options.fullscreen = true;
        else if (arg == "--smoke-test")
            options.smoke = true;
        else if (arg == "--software")
            options.software = true;
        else if (arg == "--profile-picker")
            options.profilePicker = true;
        else if (arg == "--handheld")
            options.handheld = true;
        else if (arg == "--desktop")
            options.handheld = false;
        else if (arg == "--swap-ab")
            options.swapAB = true;
        else if (arg == "--standard-ab")
            options.swapAB = false;
        else if (arg == "--menu-opens-options")
            options.menuOpensOptions = true;
        else if (arg == "--rg35xx-stock-volume")
            options.stockVolumePath = "/sys/class/power_supply/axp2202-battery/openbor_volume";
        else if (arg == "--attempted") {
            options.filter.attempted = pocket::AttemptFilter::Attempted;
            options.filter.adaptive = false;
        } else if (arg == "--unattempted")
            options.filter.attempted = pocket::AttemptFilter::Unattempted;
        else if (arg == "--all-puzzles") {
            options.filter.attempted = pocket::AttemptFilter::All;
            options.filter.adaptive = false;
        } else if (arg == "--order" && i + 1 < argc) {
            options.filter.adaptive = false;
            const std::string order = argv[++i];
            if (order != "id" && order != "catalog")
                throw std::runtime_error("Expected --order id or catalog");
            options.filter.order = order == "id" ? pocket::PuzzleOrder::Id : pocket::PuzzleOrder::Catalog;
        } else if (arg == "--seen")
            options.filter.seen = pocket::SeenFilter::Seen;
        else if (arg == "--unseen")
            options.filter.seen = pocket::SeenFilter::Unseen;
        else if (arg == "--validate-db" && i + 1 < argc) {
            options.pack = argv[++i];
            options.validateOnly = true;
        } else if (arg == "--progress" && i + 1 < argc)
            options.progressPath = argv[++i];
        else if (arg == "--theme" && i + 1 < argc) {
            const std::string theme = argv[++i];
            options.filter.themes = theme.empty() ? std::vector<std::string>{} : std::vector<std::string>{theme};
            options.filter.explicitThemes = true;
        } else if ((arg == "--min-rating" || arg == "--max-rating") && i + 1 < argc) {
            std::istringstream value(argv[++i]);
            int rating;
            if (!(value >> rating) || value.peek() != std::char_traits<char>::eof())
                throw std::runtime_error("Invalid rating");
            (arg == "--min-rating" ? options.filter.minimum : options.filter.maximum) = rating;
            options.filter.explicitRatingRange = true;
        } else if (arg == "--window-size" && i + 1 < argc) {
            const std::string size = argv[++i];
            char separator;
            std::istringstream dimensions(size);
            if (!(dimensions >> options.width >> separator >> options.height) || separator != 'x' ||
                dimensions.peek() != std::char_traits<char>::eof() || options.width < 160 || options.height < 120 ||
                options.width > 7680 || options.height > 4320)
                throw std::runtime_error("Invalid window size: " + size);
        } else if (arg == "--replay" && i + 1 < argc)
            options.replayPath = argv[++i];
        else if (arg == "--screenshot" && i + 1 < argc)
            options.screenshot = argv[++i];
        else if (arg == "--pack" && i + 1 < argc)
            options.pack = argv[++i];
        else if (arg == "--assets" && i + 1 < argc)
            options.assets = argv[++i];
        else
            throw std::runtime_error(
                "Usage: pocket-chess [--fullscreen] [--pack FILE] [--assets DIR]\n"
                "  [--handheld | --desktop] [--swap-ab | --standard-ab] [--window-size WIDTHxHEIGHT] [--software]\n"
                "  [--menu-opens-options] [--rg35xx-stock-volume]\n"
                "  [--progress FILE] [--theme THEME] [--min-rating N] [--max-rating N]\n"
                "  [--seen | --unseen] [--attempted | --unattempted | --all-puzzles] [--order id | catalog]\n"
                "  [--validate-db FILE]\n"
                "  [--smoke-test | --replay FILE] [--screenshot FILE.bmp] [--profile-picker]");
    }
    if (options.smoke && !options.replayPath.empty())
        throw std::runtime_error("Choose smoke test or replay, not both");
    if (!options.screenshot.empty() && !options.smoke && options.replayPath.empty())
        throw std::runtime_error("Screenshot requires --smoke-test or --replay");
    if (options.pack.empty()) {
        const std::filesystem::path bundledCatalog = "data/puzzles.sqlite3";
        // Prefer the working directory when the launcher has staged the executable elsewhere.
        if (std::filesystem::exists(bundledCatalog)) {
            options.pack = bundledCatalog.string();
        } else {
            char* base = SDL_GetBasePath();
            if (!base)
                throw std::runtime_error(SDL_GetError());
            options.pack = (std::filesystem::path(base) / bundledCatalog).string();
            SDL_free(base);
        }
    }
    if (options.progressPath.empty())
        options.progressPath = options.validateOnly || options.smoke || !options.replayPath.empty()
                                   ? ":memory:"
                                   : pocket::defaultProgressPath();
    return options;
}
} // namespace

int main(int argc, char** argv) {
    pocket::RuntimeDirectory runtime(argv[0]);
    try {
        const auto options = parseOptions(argc, argv);
        if (options.validateOnly) {
            pocket::ProgressStore progress(options.progressPath);
            pocket::PuzzleStore catalog(progress, options.pack, options.filter);
            std::cout << "Validated " << catalog.validateAll() << " puzzles\n";
            return 0;
        }
        return pocket::App(options).run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
}

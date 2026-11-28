// Host-only asset tool: rasterize the unchanged bundled Staunty pawn to RGBA.
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#include "app_icon.hpp"
#include <iostream>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto pixels = pocket::appIconPixels(argv[1]);
    std::cout.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
    return std::cout ? 0 : 1;
}

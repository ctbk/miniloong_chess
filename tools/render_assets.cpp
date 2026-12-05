// Host-only: use exactly the runtime fallback's rasterizer and dimensions.
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#include "svg_pixels.hpp"
#include "layout.hpp"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 4) return 1;
    try {
        const int size = std::stoi(argv[2]);
        constexpr auto compact = [](int logicalSize) {
            return pocket::pieceRasterSize(logicalSize, pocket::compactDrawableWidth, pocket::compactDrawableHeight);
        };
        if (size != 128 && size != pocket::boardSquareSize && size != pocket::puzzlePreviewPieceSize &&
            size != compact(pocket::boardSquareSize) && size != compact(pocket::puzzlePreviewPieceSize))
            throw std::runtime_error("Unsupported raster size");
        const auto pixels = svgPixels(argv[1], size, std::string(argv[3]) == "gray");
        std::cout.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
        return std::cout ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#pragma once
#include "nanosvg.h"
#include "nanosvgrast.h"
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pocket {
inline constexpr int appIconSize = 256;

// Shared by the desktop icon and Leaf's offline PNG generator: same pawn,
// transparent margins, crop, and scale, without a runtime PNG dependency.
inline std::vector<unsigned char> appIconPixels(const std::string& pawnPath) {
    std::unique_ptr<NSVGimage, decltype(&nsvgDelete)> image(nsvgParseFromFile(pawnPath.c_str(), "px", 96), nsvgDelete);
    std::unique_ptr<NSVGrasterizer, decltype(&nsvgDeleteRasterizer)> rasterizer(nsvgCreateRasterizer(),
                                                                                nsvgDeleteRasterizer);
    if (!image || !rasterizer)
        throw std::runtime_error("Cannot rasterize app icon: " + pawnPath);
    std::vector<unsigned char> pixels(appIconSize * appIconSize * 4);
    nsvgRasterize(rasterizer.get(), image.get(), -22, -40, 6, pixels.data(), appIconSize, appIconSize, appIconSize * 4);
    return pixels;
}
} // namespace pocket

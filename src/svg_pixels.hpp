#pragma once
#include "nanosvg.h"
#include "nanosvgrast.h"
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Shared by the desktop fallback and offline Leaf asset generator.
inline std::vector<unsigned char> svgPixels(const std::string& path, int size, bool grayscale) {
    std::unique_ptr<NSVGimage, decltype(&nsvgDelete)> image(nsvgParseFromFile(path.c_str(), "px", 96), nsvgDelete);
    if (!image)
        throw std::runtime_error("Cannot load " + path);
    if (!std::isfinite(image->width) || !std::isfinite(image->height) || image->width <= 0 || image->height <= 0)
        throw std::runtime_error("Invalid SVG dimensions: " + path);
    std::vector<unsigned char> pixels(size * size * 4);
    std::unique_ptr<NSVGrasterizer, decltype(&nsvgDeleteRasterizer)> raster(nsvgCreateRasterizer(),
                                                                            nsvgDeleteRasterizer);
    if (!raster)
        throw std::runtime_error("Cannot create SVG rasterizer");
    nsvgRasterize(raster.get(), image.get(), 0, 0, size / image->width, pixels.data(), size, size, size * 4);
    if (grayscale) {
        for (size_t i = 0; i < pixels.size(); i += 4) {
            const auto gray =
                static_cast<unsigned char>((77 * pixels[i] + 150 * pixels[i + 1] + 29 * pixels[i + 2]) / 256);
            pixels[i] = pixels[i + 1] = pixels[i + 2] = gray;
        }
    }
    return pixels;
}

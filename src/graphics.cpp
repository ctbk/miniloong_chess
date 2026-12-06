#include "graphics.hpp"
#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#include "app_icon.hpp"
#include "svg_pixels.hpp"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include <algorithm>
#include <array>
#include <map>
#include <cmath>
#include <vector>
#include <stdexcept>
#include <fstream>

void StaticLayer::reset() {
    SDL_DestroyTexture(texture_);
    texture_ = nullptr;
    attempted_ = false;
}

bool StaticLayer::draw(SDL_Renderer* renderer, const SDL_Rect& bounds,
                       const std::function<void(SDL_Renderer*)>& paint) {
    return draw(renderer, bounds, bounds, paint);
}

bool StaticLayer::draw(SDL_Renderer* renderer, const SDL_Rect& bounds, const SDL_Rect& rasterBounds,
                       const std::function<void(SDL_Renderer*)>& paint) {
    if (attempted_ && !SDL_RectEquals(&rasterBounds_, &rasterBounds))
        reset();
    if (!attempted_) {
        attempted_ = true;
        rasterBounds_ = rasterBounds;
        std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> canvas(SDL_CreateRGBSurfaceWithFormat(
            0, rasterBounds.x + rasterBounds.w, rasterBounds.y + rasterBounds.h, 32, SDL_PIXELFORMAT_RGBA32),
            SDL_FreeSurface);
        if (!canvas)
            return false;
        std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> software(SDL_CreateSoftwareRenderer(canvas.get()),
                                                                               SDL_DestroyRenderer);
        if (!software)
            return false;
        SDL_SetRenderDrawColor(software.get(), 23, 30, 40, 255);
        SDL_RenderClear(software.get());
        paint(software.get());
        SDL_RenderPresent(software.get());
        auto* pixels =
            static_cast<unsigned char*>(canvas->pixels) + rasterBounds.y * canvas->pitch + rasterBounds.x * 4;
        std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> crop(SDL_CreateRGBSurfaceWithFormatFrom(
            pixels, rasterBounds.w, rasterBounds.h, 32, canvas->pitch, SDL_PIXELFORMAT_RGBA32), SDL_FreeSurface);
        if (!crop)
            return false;
        texture_ = SDL_CreateTextureFromSurface(renderer, crop.get());
        if (texture_)
            SDL_SetTextureBlendMode(texture_, SDL_BLENDMODE_NONE);
    }
    return texture_ && SDL_RenderCopy(renderer, texture_, nullptr, &bounds) == 0;
}

void setAppIcon(SDL_Window* window, const std::string& pawnPath) {
    if (!std::ifstream(pawnPath))
        return;
    auto pixels = pocket::appIconPixels(pawnPath);
    constexpr int size = pocket::appIconSize;
    auto* surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), size, size, 32, size * 4, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        throw std::runtime_error(SDL_GetError());
    // SDL copies the surface; its Cocoa backend also sets the macOS Dock icon.
    SDL_SetWindowIcon(window, surface);
    SDL_FreeSurface(surface);
}

SDL_Texture* loadPiece(SDL_Renderer* renderer, const std::string& path, int size, bool grayscale) {
    // Headerless, tightly packed RGBA8; size is explicit in the filename.
    const auto rasterPath = path + "." + std::to_string(size) + (grayscale ? ".gray.rgba" : ".rgba");
    std::ifstream raster(rasterPath, std::ios::binary | std::ios::ate);
    std::vector<unsigned char> pixels;
    if (raster) {
        pixels.resize(size * size * 4);
        if (raster.tellg() != static_cast<std::streamoff>(pixels.size()))
            throw std::runtime_error("Invalid raster size: " + rasterPath);
        raster.seekg(0);
        if (!raster.read(reinterpret_cast<char*>(pixels.data()), pixels.size()))
            throw std::runtime_error("Cannot read " + rasterPath);
    } else {
        pixels = svgPixels(path, size, grayscale);
    }
    auto* surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), size, size, 32, size * 4, SDL_PIXELFORMAT_RGBA32);
    if (!surface)
        throw std::runtime_error(SDL_GetError());
    auto* texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture)
        throw std::runtime_error(SDL_GetError());
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    return texture;
}

void drawRatingTrendFill(SDL_Renderer* renderer, int left, int top, int bottom, const std::vector<int>& columnTops) {
    // Every pixel on a row has the same color/alpha. Draw contiguous spans rather
    // than submitting a color change and SDL draw call for every individual pixel.
    for (int y = top; y <= bottom; ++y) {
        const double fade = double(bottom - y) / (bottom - top);
        SDL_SetRenderDrawColor(renderer, 50, Uint8(100 + 100 * fade), 190, Uint8(12 + 90 * fade));
        size_t x = 0;
        while (x < columnTops.size()) {
            while (x < columnTops.size() && columnTops[x] > y)
                ++x;
            const auto start = x;
            while (x < columnTops.size() && columnTops[x] <= y)
                ++x;
            if (start != x) {
                // FillRect includes both ends, including single-pixel spans, on
                // all SDL renderers without depending on line endpoint rules.
                const SDL_Rect span{left + int(start), y, int(x - start), 1};
                SDL_RenderFillRect(renderer, &span);
            }
        }
    }
}

void drawGraphStroke(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::vector<GraphSegment>& segments,
                     SDL_Color color, float radius, float pointRadius) {
    if (segments.empty())
        return;
    std::vector<unsigned char> pixels(size_t(bounds.w) * bounds.h * 4, 0);
    constexpr float antialiasRadius = 0.5f;
    for (const auto& [a, b] : segments) {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float lengthSquared = dx * dx + dy * dy;
        const float reach = (lengthSquared == 0 && pointRadius > 0 ? pointRadius : radius) + antialiasRadius;
        // Walk a narrow band along the major axis, not the whole bounding box
        // of a diagonal. The distance test below still supplies rounded caps.
        const bool steep = std::abs(dy) > std::abs(dx);
        const float majorA = steep ? a.y : a.x, majorB = steep ? b.y : b.x;
        const float minorA = steep ? a.x : a.y;
        const float slope = lengthSquared == 0 ? 0 : (steep ? dx / dy : dy / dx);
        const float minorReach = reach * std::sqrt(1 + slope * slope);
        const int majorOrigin = steep ? bounds.y : bounds.x, majorSize = steep ? bounds.h : bounds.w;
        const int minorOrigin = steep ? bounds.x : bounds.y, minorSize = steep ? bounds.w : bounds.h;
        const int first = std::max(majorOrigin, int(std::floor(std::min(majorA, majorB) - reach)));
        const int last = std::min(majorOrigin + majorSize - 1, int(std::ceil(std::max(majorA, majorB) + reach)));
        for (int major = first; major <= last; ++major) {
            const float minorCenter = minorA + (major - majorA) * slope;
            const int start = std::max(minorOrigin, int(std::floor(minorCenter - minorReach)));
            const int end = std::min(minorOrigin + minorSize - 1, int(std::ceil(minorCenter + minorReach)));
            for (int minor = start; minor <= end; ++minor) {
                const int x = steep ? minor : major, y = steep ? major : minor;
                const float t = lengthSquared == 0 ? 0 :
                    std::clamp(((x - a.x) * dx + (y - a.y) * dy) / lengthSquared, 0.0f, 1.0f);
                const float rx = x - a.x - t * dx, ry = y - a.y - t * dy;
                const float distanceSquared = rx * rx + ry * ry;
                if (distanceSquared >= reach * reach)
                    continue;
                const auto alpha = Uint8(std::lround(color.a * std::min(1.0f, reach - std::sqrt(distanceSquared))));
                auto* pixel = pixels.data() + (size_t(y - bounds.y) * bounds.w + (x - bounds.x)) * 4;
                pixel[0] = color.r;
                pixel[1] = color.g;
                pixel[2] = color.b;
                pixel[3] = std::max(pixel[3], alpha);
            }
        }
    }
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(SDL_CreateRGBSurfaceWithFormatFrom(
        pixels.data(), bounds.w, bounds.h, 32, bounds.w * 4, SDL_PIXELFORMAT_RGBA32), SDL_FreeSurface);
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
        surface ? SDL_CreateTextureFromSurface(renderer, surface.get()) : nullptr, SDL_DestroyTexture);
    if (texture) {
        SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
        if (SDL_RenderCopy(renderer, texture.get(), nullptr, &bounds) == 0)
            return;
    }
    // The chart remains legible if a renderer cannot allocate the stroke texture.
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    for (const auto& [a, b] : segments)
        SDL_RenderDrawLine(renderer, int(std::lround(a.x)), int(std::lround(a.y)),
                          int(std::lround(b.x)), int(std::lround(b.y)));
}

void drawRatingTrendStroke(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::vector<GraphSegment>& segments) {
    constexpr float strokeRadius = 0.9f, isolatedDayRadius = 2.3f;
    drawGraphStroke(renderer, bounds, segments, ratingGraphColor, strokeRadius, isolatedDayRadius);
}

void drawPerformanceFill(SDL_Renderer* renderer, SDL_Point center, int radius, const std::vector<SDL_Point>& polygon) {
    if (polygon.size() < 3 || radius <= 0)
        return;
    const int size = 2 * radius + 1;
    std::vector<unsigned char> pixels(size * size * 4, 0);
    // Scan-convert on the CPU to avoid per-pixel draw calls and triangle seams.
    // Half-open edges prevent counting shared vertices twice.
    std::vector<double> crossings;
    for (int y = center.y - radius; y <= center.y + radius; ++y) {
        crossings.clear();
        for (size_t i = 0; i < polygon.size(); ++i) {
            const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
            if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y))
                crossings.push_back(a.x + double(y - a.y) * (b.x - a.x) / (b.y - a.y));
        }
        std::sort(crossings.begin(), crossings.end());
        for (size_t i = 1; i < crossings.size(); i += 2) {
            for (int x = int(std::ceil(crossings[i - 1])); x <= int(std::floor(crossings[i])); ++x) {
                const double fade =
                    std::clamp(std::hypot(double(x - center.x), double(y - center.y)) / radius, 0.0, 1.0);
                const int localX = x - center.x + radius, localY = y - center.y + radius;
                if (localX < 0 || localX >= size)
                    continue;
                auto* pixel = pixels.data() + (localY * size + localX) * 4;
                pixel[0] = 50;
                pixel[1] = Uint8(100 + 100 * fade);
                pixel[2] = 190;
                pixel[3] = Uint8(12 + 90 * fade);
            }
        }
    }
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(
        SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), size, size, 32, size * 4, SDL_PIXELFORMAT_RGBA32),
        SDL_FreeSurface);
    if (!surface)
        return;
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
        SDL_CreateTextureFromSurface(renderer, surface.get()), SDL_DestroyTexture);
    if (!texture)
        return;
    SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
    const SDL_Rect bounds{center.x - radius, center.y - radius, size, size};
    SDL_RenderCopy(renderer, texture.get(), nullptr, &bounds);
}

namespace {
// Small calendar labels, body/sidebar text, then 33/44 px rows/titles.
constexpr float uiEm(int scale) {
    return scale == 1 ? 20.0f : scale == 2 ? 24.0f : 11.0f * scale;
}
constexpr int uiFirst = 32, uiGlyphs = 95;
int uiCharacter(unsigned char c) {
    return c >= 32 && c <= 126 ? c : '?';
}
} // namespace

struct UiFont::Impl {
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    struct Atlas {
        std::array<stbtt_packedchar, uiGlyphs> glyphs{};
        SDL_Texture* texture = nullptr;
        int pixelEm = 0;
    };
    std::map<int, Atlas> atlases;
    float logicalScale = 0, outputScale = 0;
    ~Impl() {
        for (const auto& entry : atlases)
            SDL_DestroyTexture(entry.second.texture);
    }
};

UiFont::UiFont() = default;
UiFont::~UiFont() = default;
void UiFont::reset() {
    impl.reset();
}

void UiFont::load(const std::string& path) {
    auto loaded = std::make_unique<Impl>();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0)
        throw std::runtime_error("Cannot load UI font: " + path);
    loaded->bytes.resize(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(loaded->bytes.data()), loaded->bytes.size()) ||
        !stbtt_InitFont(&loaded->info, loaded->bytes.data(), 0))
        throw std::runtime_error("Invalid UI font: " + path);
    loaded->logicalScale = stbtt_ScaleForMappingEmToPixels(&loaded->info, 1.0f);
    impl = std::move(loaded);
}

void UiFont::prepare(SDL_Renderer* renderer, int scale) {
    if (!impl)
        throw std::runtime_error("UI font not loaded");
    if (scale < 1 || scale > 4)
        throw std::runtime_error("Unsupported UI font size");
    float sx, sy;
    SDL_RenderGetScale(renderer, &sx, &sy);
    impl->outputScale = std::max(0.01f, std::min(sx, sy));
    const int pixelEm = std::clamp(int(std::lround(uiEm(scale) * impl->outputScale)), 1, 256);
    auto& cached = impl->atlases[scale];
    if (cached.texture && cached.pixelEm == pixelEm)
        return;
    int side = 128;
    while (side < pixelEm * 16)
        side *= 2;
    std::vector<unsigned char> alpha(side * side);
    stbtt_pack_context pack{};
    if (!stbtt_PackBegin(&pack, alpha.data(), side, side, 0, 1, nullptr))
        throw std::runtime_error("Cannot allocate UI font atlas");
    // Negative size selects em units, giving stable metrics at every resolution.
    const int packed =
        stbtt_PackFontRange(&pack, impl->bytes.data(), 0, -float(pixelEm), uiFirst, uiGlyphs, cached.glyphs.data());
    stbtt_PackEnd(&pack);
    if (!packed)
        throw std::runtime_error("UI font atlas is too small");
    std::vector<unsigned char> rgba(side * side * 4, 255);
    for (size_t i = 0; i < alpha.size(); ++i)
        rgba[i * 4 + 3] = alpha[i];
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(
        SDL_CreateRGBSurfaceWithFormatFrom(rgba.data(), side, side, 32, side * 4, SDL_PIXELFORMAT_RGBA32),
        SDL_FreeSurface);
    if (!surface)
        throw std::runtime_error(SDL_GetError());
    auto* atlas = SDL_CreateTextureFromSurface(renderer, surface.get());
    if (!atlas)
        throw std::runtime_error(SDL_GetError());
    SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(atlas, SDL_ScaleModeNearest);
    SDL_DestroyTexture(cached.texture);
    cached.texture = atlas;
    cached.pixelEm = pixelEm;
}

int UiFont::width(const std::string& value, int scale) const {
    if (!impl)
        throw std::runtime_error("UI font not loaded");
    const float logicalScale = impl->logicalScale * uiEm(scale);
    float line = 0, widest = 0;
    int previous = 0;
    for (unsigned char c : value) {
        if (c == '\n') {
            widest = std::max(widest, line);
            line = 0;
            previous = 0;
            continue;
        }
        const int code = uiCharacter(c);
        int advance;
        stbtt_GetCodepointHMetrics(&impl->info, code, &advance, nullptr);
        line += (advance + stbtt_GetCodepointKernAdvance(&impl->info, previous, code)) * logicalScale;
        previous = code;
    }
    return int(std::ceil(std::max(widest, line)));
}

void UiFont::drawCentered(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::string& value, SDL_Color color,
                          int scale) {
    // Center the visible ink vertically, rather than the font's baseline box.
    int bottom = 0, top = 0;
    for (unsigned char c : value) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBox(&impl->info, uiCharacter(c), &x0, &y0, &x1, &y1);
        bottom = std::min(bottom, y0);
        top = std::max(top, y1);
    }
    const float logicalScale = impl->logicalScale * uiEm(scale);
    const float baseline = scale <= 2 ? 14.0f : 15.0f * scale / 2;
    draw(renderer, bounds.x + (bounds.w - width(value, scale)) / 2,
         int(std::lround(bounds.y + bounds.h / 2.0f + (top + bottom) * logicalScale / 2 - baseline)), value, color,
         scale);
}

void UiFont::draw(SDL_Renderer* renderer, int x, int y, const std::string& value, SDL_Color color, int scale,
                  int lineHeight) {
    prepare(renderer, scale);
    const auto& cached = impl->atlases.at(scale);
    const float logicalScale = impl->logicalScale * uiEm(scale);
    const int lineAdvance = lineHeight > 0 ? lineHeight
                            : scale == 1   ? 20
                            : scale == 2   ? normalTextLineHeight
                                           : 12 * scale;
    SDL_SetTextureColorMod(cached.texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(cached.texture, color.a);
    // Leave room for descenders on the lowest line.
    float pen = float(x), baseline = y + (scale <= 2 ? 14.0f : 15.0f * scale / 2);
    int previous = 0;
    const auto snap = [&](float v) { return std::round(v * impl->outputScale) / impl->outputScale; };
    for (unsigned char c : value) {
        if (c == '\n') {
            pen = float(x);
            baseline += lineAdvance;
            previous = 0;
            continue;
        }
        const int code = uiCharacter(c);
        pen += stbtt_GetCodepointKernAdvance(&impl->info, previous, code) * logicalScale;
        const auto& glyph = cached.glyphs[code - uiFirst];
        const SDL_Rect source{glyph.x0, glyph.y0, glyph.x1 - glyph.x0, glyph.y1 - glyph.y0};
        const SDL_FRect destination{snap(pen + glyph.xoff / impl->outputScale),
                                    snap(baseline + glyph.yoff / impl->outputScale), source.w / impl->outputScale,
                                    source.h / impl->outputScale};
        if (source.w && source.h)
            SDL_RenderCopyF(renderer, cached.texture, &source, &destination);
        int advance;
        stbtt_GetCodepointHMetrics(&impl->info, code, &advance, nullptr);
        pen += advance * logicalScale;
        previous = code;
    }
}

void drawStreak(SDL_Renderer* renderer, UiFont& font, SDL_Texture* fire, int x, int y, int64_t streak) {
    const std::string label = "Day streak: ";
    const auto number = std::to_string(streak);
    font.draw(renderer, x, y, label);
    const int numberX = x + font.width(label);
    font.draw(renderer, numberX, y, number, streakNumberColor(streak));
    if (streak > 0) {
        const int iconX = numberX + font.width(number) + 4;
        const SDL_Rect icon{iconX, y - 6, 24, 24};
        SDL_RenderCopy(renderer, fire, nullptr, &icon);
    }
}

void drawPlayerRating(SDL_Renderer* renderer, UiFont& font, int x, int y, const std::string& rating) {
    const auto adjustment = rating.find('(');
    const std::string base = rating == "calibrating" ? "Rating calibration" : "Rating: " + rating.substr(0, adjustment);
    font.draw(renderer, x, y, base);
    if (adjustment == std::string::npos)
        return;
    const auto delta = rating.substr(adjustment);
    auto color = normalTextColor;
    if (delta.compare(0, 2, "(-") == 0)
        color = streakRed;
    else if (delta.compare(0, 2, "(+") == 0 && delta != "(+0)")
        color = ratingGainGreen;
    const int deltaX = x + font.width(base);
    font.draw(renderer, deltaX, y, delta, color);
}

void drawScaledOutline(SDL_Renderer* renderer, const SDL_Rect& bounds, SDL_Color color) {
    float sx, sy;
    SDL_RenderGetScale(renderer, &sx, &sy);
    if (sx <= 0 || sy <= 0 || bounds.w < 2 || bounds.h < 2)
        return;
    const int vertical = int(std::min(std::ceil(1.0f / sx), float(bounds.w / 2)));
    const int horizontal = int(std::min(std::ceil(1.0f / sy), float(bounds.h / 2)));
    const SDL_Rect edges[] = {
        {bounds.x, bounds.y, bounds.w, horizontal},
        {bounds.x, bounds.y + bounds.h - horizontal, bounds.w, horizontal},
        {bounds.x, bounds.y, vertical, bounds.h},
        {bounds.x + bounds.w - vertical, bounds.y, vertical, bounds.h},
    };
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderFillRects(renderer, edges, SDL_arraysize(edges));
}

void drawEmptyBoard(SDL_Renderer* renderer, const SDL_Rect& bounds) {
    constexpr int squaresPerSide = 8;
    for (int row = 0; row < squaresPerSide; ++row)
        for (int column = 0; column < squaresPerSide; ++column) {
            const auto color = (row + column) % 2 == 0 ? boardLightColor : boardDarkColor;
            SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
            const int left = column * bounds.w / squaresPerSide, top = row * bounds.h / squaresPerSide;
            const SDL_Rect square{bounds.x + left, bounds.y + top, (column + 1) * bounds.w / squaresPerSide - left,
                                  (row + 1) * bounds.h / squaresPerSide - top};
            SDL_RenderFillRect(renderer, &square);
        }
}

void drawQrCode(SDL_Renderer* renderer, const qrcodegen::QrCode& code, const SDL_Rect& bounds) {
    constexpr int quietZone = 4;
    const int modules = code.getSize() + 2 * quietZone;
    const int scale = std::min(bounds.w, bounds.h) / modules;
    if (scale < 1)
        return;
    const int size = modules * scale;
    const SDL_Rect paper{bounds.x + (bounds.w - size) / 2, bounds.y + (bounds.h - size) / 2, size, size};
    SDL_SetRenderDrawColor(renderer, boardLightColor.r, boardLightColor.g, boardLightColor.b, boardLightColor.a);
    SDL_RenderFillRect(renderer, &paper);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    for (int y = 0; y < code.getSize(); ++y)
        for (int x = 0; x < code.getSize(); ++x) {
            if (!code.getModule(x, y))
                continue;
            const SDL_Rect module{paper.x + (x + quietZone) * scale, paper.y + (y + quietZone) * scale, scale, scale};
            SDL_RenderFillRect(renderer, &module);
        }
}

void drawCheckmark(SDL_Renderer* renderer, SDL_Texture* badge, const SDL_Rect& square) {
    // Keep the circle and soft shadow inside the square, even on the top rank.
    const SDL_Rect rect{square.x + square.w - 42, square.y + 2, 40, 40};
    SDL_RenderCopy(renderer, badge, nullptr, &rect);
}

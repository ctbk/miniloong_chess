#pragma once
#include "text_layout.hpp"
#include "qrcodegen.hpp"
#include <SDL.h>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include <functional>
#include <memory>
inline constexpr SDL_Color normalTextColor{230, 236, 242, 255};
inline constexpr SDL_Color mutedTextColor{140, 162, 173, 255};
inline constexpr SDL_Color boardLightColor{222, 227, 230, 255};
inline constexpr SDL_Color boardDarkColor{140, 162, 173, 255};
inline constexpr SDL_Color streakRed{239, 83, 80, 255};
inline constexpr SDL_Color streakYellow{253, 224, 71, 255};
inline constexpr SDL_Color streakOrange{251, 146, 60, 255};
inline constexpr SDL_Color ratingGraphColor{94, 234, 212, 255};
inline constexpr SDL_Color ratingGainGreen{74, 222, 128, 255};
inline constexpr SDL_Color selectionGreen{20, 85, 30, 128};
inline constexpr SDL_Color lastMoveGreen{155, 199, 0, 105};
inline constexpr SDL_Color cursorYellow{255, 204, 60, 255};
inline constexpr SDL_Color cursorDarkRed{139, 0, 0, 255};
inline constexpr SDL_Color hintYellow{cursorYellow.r, cursorYellow.g, cursorYellow.b, selectionGreen.a};
inline SDL_Color streakNumberColor(int64_t streak) {
    if (streak >= 14)
        return streakRed;
    if (streak >= 7)
        return streakOrange;
    if (streak >= 3)
        return streakYellow;
    return normalTextColor;
}
SDL_Texture* loadPiece(SDL_Renderer* renderer, const std::string& path, int size = 128, bool grayscale = false);
void setAppIcon(SDL_Window* window, const std::string& pawnPath);
// Cache glyphs at drawable resolution; rebuild on resize.
class UiFont {
  public:
    UiFont();
    ~UiFont();
    UiFont(const UiFont&) = delete;
    UiFont& operator=(const UiFont&) = delete;
    void load(const std::string& path);
    void reset(); // Must precede destruction of the renderer.
    void prepare(SDL_Renderer* renderer, int scale = 2);
    int width(const std::string& value, int scale = 2) const;
    void drawCentered(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::string& value,
                      SDL_Color color = normalTextColor, int scale = 2);
    // lineHeight is baseline-to-baseline, not extra leading; zero uses the size's default.
    void draw(SDL_Renderer* renderer, int x, int y, const std::string& value, SDL_Color color = normalTextColor,
              int scale = 2, int lineHeight = 0);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
void drawStreak(SDL_Renderer* renderer, UiFont& font, SDL_Texture* fire, int x, int y, int64_t streak);
void drawPlayerRating(SDL_Renderer* renderer, UiFont& font, int x, int y, const std::string& rating);
void drawCheckmark(SDL_Renderer* renderer, SDL_Texture* badge, const SDL_Rect& square);
// Integer-sized modules and a four-module white quiet zone, centered in bounds.
void drawEmptyBoard(SDL_Renderer* renderer, const SDL_Rect& bounds);
void drawScaledOutline(SDL_Renderer* renderer, const SDL_Rect& bounds, SDL_Color color);
void drawQrCode(SDL_Renderer* renderer, const qrcodegen::QrCode& code, const SDL_Rect& bounds);
// Column tops are inclusive; bottom+1 marks an empty/gap column.
void drawRatingTrendFill(SDL_Renderer* renderer, int left, int top, int bottom, const std::vector<int>& columnTops);
using GraphSegment = std::pair<SDL_FPoint, SDL_FPoint>;
// Rasterize into a single coverage mask so adjoining segments don't brighten their joints.
void drawGraphStroke(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::vector<GraphSegment>& segments,
                     SDL_Color color, float radius, float pointRadius = 0);
// A segment with identical endpoints marks an isolated day.
void drawRatingTrendStroke(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::vector<GraphSegment>& segments);

// Radial rating-tinted fill clipped to the performance polygon (not closed).
void drawPerformanceFill(SDL_Renderer* renderer, SDL_Point center, int radius, const std::vector<SDL_Point>& polygon);

// Paint once per raster size, then composite the cached texture.
// A software canvas avoids requiring render-target support on handheld drivers.
class StaticLayer {
  public:
    StaticLayer() = default;
    StaticLayer(const StaticLayer&) = delete;
    StaticLayer& operator=(const StaticLayer&) = delete;
    ~StaticLayer() { reset(); }
    void reset();
    bool draw(SDL_Renderer* renderer, const SDL_Rect& bounds, const std::function<void(SDL_Renderer*)>& paint);
    bool draw(SDL_Renderer* renderer, const SDL_Rect& bounds, const SDL_Rect& rasterBounds,
              const std::function<void(SDL_Renderer*)>& paint);

  private:
    SDL_Texture* texture_ = nullptr;
    SDL_Rect rasterBounds_{};
    bool attempted_ = false;
};

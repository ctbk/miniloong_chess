#pragma once
#include "game.hpp"
#include "options.hpp"
#include "rating.hpp"
#include "more.hpp"
#include "streak.hpp"
#include "window.hpp"
#include "graphics.hpp"
#include <SDL.h>
#include <array>
#include <optional>

namespace pocket {
struct StreakResultPresentation {
    StreakResultChoice choice = StreakResultChoice::Dismiss;
    StreakRecord record = StreakRecord::None;
    std::optional<size_t> previousBest;
    StreakRecord bestPeriod = StreakRecord::None;
    std::optional<size_t> standingBest;
};

// App-assembled presentation for one frame; Game remains the board-state source.
struct PuzzlePresentation {
    std::string warning;
    std::string status;
    std::string rating;
    std::string evaluation;
    int64_t streak = 0;
    Difficulty difficulty = Difficulty::Normal;
    SelectionMode mode = SelectionMode::AutoAdjust;
    bool streakSolvedToday = false;
    bool reviewing = false;
    bool attemptPending = true;
    bool puzzleStreak = false;
    size_t puzzleStreakScore = 0;
    std::optional<StreakResultPresentation> streakResult;
    NextPuzzleDialog nextDialog = NextPuzzleDialog::Closed;
};

class View {
  public:
    explicit View(const AppOptions& options);
    ~View();
    void windowEvent(const SDL_WindowEvent& event);
    void invalidateCachedLayers() {
        trendLayer.reset();
        performanceLayer.reset();
    }
    void draw(const Game& game, const PuzzlePresentation& presentation);
    void drawMore(const MoreScreen& more);
    SDL_Window* window() const { return window_; }
    SDL_Renderer* renderer() const { return renderer_; }

  private:
    void text(SDL_Renderer* renderer, int x, int y, const std::string& value, int scale = 3,
              SDL_Color color = normalTextColor) {
        uiFont.draw(renderer, x, y, value, color, scale);
    }
    int textWidth(const std::string& value, int scale = 2) const { return uiFont.width(value, scale); }
    SDL_Renderer* createRenderer(bool software);
    void preparePieceTextures();
    void destroyResources();
    void drawSidebar(const Game& game, const PuzzlePresentation& presentation);
    void drawSolutionConfirmation(SolutionDialog choice, bool attemptPending);
    void drawNextConfirmation(NextPuzzleDialog choice);
    void drawBox(int x, int y, int w, int h, SDL_Color color);
    void drawFilterCounts(const MoreScreen& model, bool ratingFirst);
    void drawActivityTabs(const MoreScreen& model);
    void drawOptions(const MoreScreen& model);
    void drawSounds(const MoreScreen& model);
    void drawDatabase(const MoreScreen& model);
    void drawRatings(const MoreScreen& model);
    void drawThemes(const MoreScreen& model);
    void drawCredits();
    void drawPuzzleDetail(const MoreScreen& model);
    void drawHistory(const MoreScreen& model);
    void drawPerformance(const MoreScreen& model);
    void drawCalendar(const MoreScreen& model);
    void drawRatingTrend(const MoreScreen& model);
    void drawStreakResult(size_t score, const StreakResultPresentation& result);
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    std::array<SDL_Texture*, 12> pieces{};
    std::array<SDL_Texture*, 12> detailPieces{};
    std::string pieceAssets;
    int mainPieceRasterSize = 0;
    SDL_Texture* successBadge = nullptr;
    std::array<SDL_Texture*, 2> outcomeBadges{}; // Success, failure.
    std::array<SDL_Texture*, 2> outcomeBadgesGray{};
    SDL_Texture* checkHalo = nullptr;
    SDL_Texture* mateBadge = nullptr;
    SDL_Texture* promotionBadge = nullptr;
    SDL_Texture* streakFire = nullptr;
    SDL_Texture* streakFireGray = nullptr;
    bool fixedAspect, handheld, menuOpensOptions;
    bool portableAspect = false;
    AspectCorrection aspect;
    std::string cachedPuzzleUrl;
    std::optional<qrcodegen::QrCode> cachedPuzzleQr;
    StaticLayer trendLayer, performanceLayer;
    std::vector<SDL_Point> cachedPerformancePoints;
    int cachedPerformanceRings = 0;
    UiFont uiFont;
    std::vector<RatingTrendDay> cachedTrendPoints;
};
} // namespace pocket

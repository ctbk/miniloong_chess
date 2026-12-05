#include "view.hpp"
#include "graphics.hpp"
#include "window.hpp"
#include "controls.hpp"
#include "sidebar.hpp"
#include "activity_palette.hpp"
#include "layout.hpp"
#include <iostream>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <memory>
#include <utility>

namespace pocket {
namespace {
const std::string names = "PNBRQKpnbrqk";
constexpr SDL_Color moreMuted = mutedTextColor, moreLight{222, 227, 230, 255};
constexpr int moreFooterTop = logicalScreenHeight - 42;
constexpr int themeGridWidth = 864, themeColumnGap = 12, themeTextInset = 20;
constexpr SDL_Color errorRed{220, 50, 47, 150};
SDL_Rect modalButton(const SDL_Rect& panel, int margin, int width, int height, int index, int count) {
    const int span = panel.w - 2 * margin - width;
    return {panel.x + margin + (count > 1 ? index * span / (count - 1) : 0), panel.y + panel.h - margin - height, width,
            height};
}
} // namespace

SDL_Renderer* View::createRenderer(bool software) {
    // Frame pacing belongs to the event loop. Do not add a second vsync wait.
    auto* result = SDL_CreateRenderer(window_, -1, software ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_ACCELERATED);
    if (!result)
        result = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (!result)
        throw std::runtime_error(SDL_GetError());
    return result;
}
View::View(const AppOptions& options)
    : pieceAssets(options.assets + "/staunty/"), fixedAspect(!options.handheld && !options.fullscreen),
      handheld(options.handheld), menuOpensOptions(options.menuOpensOptions) {
    int width = options.width, height = options.height;
    if (fixedAspect) {
        const auto size = proportionalSize(width, height);
        width = size.width;
        height = size.height;
    }
    const Uint32 flags = (options.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE) |
                         (handheld ? 0 : SDL_WINDOW_ALLOW_HIGHDPI);
    window_ = SDL_CreateWindow("Pocket Chess", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
    if (!window_)
        throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> windowGuard(window_, SDL_DestroyWindow);
    if (!handheld)
        setAppIcon(window_, options.assets + "/staunty/wP.svg");
    if (fixedAspect)
        portableAspect = !lockWindowAspect(window_);
    renderer_ = createRenderer(options.software);
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> rendererGuard(renderer_, SDL_DestroyRenderer);
    if (!options.fullscreen && sizeDrawable(window_, renderer_, width, height)) {
        rendererGuard.reset();
        renderer_ = createRenderer(options.software);
        rendererGuard.reset(renderer_);
    }
    SDL_GetWindowSize(window_, &width, &height);
    aspect = AspectCorrection(width, height);
    SDL_RenderSetLogicalSize(renderer_, logicalScreenWidth, logicalScreenHeight);
    try {
        uiFont.load(options.assets + "/fonts/NotoSans-Condensed.ttf");
        preparePieceTextures();
        successBadge = loadPiece(renderer_, options.assets + "/ui/success.svg");
        SDL_SetTextureScaleMode(successBadge, SDL_ScaleModeLinear);
        outcomeBadges[0] = loadPiece(renderer_, options.assets + "/ui/puzzle-success.svg");
        outcomeBadges[1] = loadPiece(renderer_, options.assets + "/ui/puzzle-failure.svg");
        outcomeBadgesGray[0] = loadPiece(renderer_, options.assets + "/ui/puzzle-success.svg", 128, true);
        outcomeBadgesGray[1] = loadPiece(renderer_, options.assets + "/ui/puzzle-failure.svg", 128, true);
        for (auto* badge : outcomeBadges)
            SDL_SetTextureScaleMode(badge, SDL_ScaleModeLinear);
        for (auto* badge : outcomeBadgesGray)
            SDL_SetTextureScaleMode(badge, SDL_ScaleModeLinear);
        checkHalo = loadPiece(renderer_, options.assets + "/ui/check.svg");
        SDL_SetTextureScaleMode(checkHalo, SDL_ScaleModeLinear);
        mateBadge = loadPiece(renderer_, options.assets + "/ui/mate.svg");
        SDL_SetTextureScaleMode(mateBadge, SDL_ScaleModeLinear);
        promotionBadge = loadPiece(renderer_, options.assets + "/ui/promotion.svg");
        SDL_SetTextureScaleMode(promotionBadge, SDL_ScaleModeLinear);
        streakFire = loadPiece(renderer_, options.assets + "/ui/fire.svg");
        SDL_SetTextureScaleMode(streakFire, SDL_ScaleModeLinear);
        streakFireGray = loadPiece(renderer_, options.assets + "/ui/fire.svg", 128, true);
        SDL_SetTextureScaleMode(streakFireGray, SDL_ScaleModeLinear);
    } catch (...) {
        for (auto*& piece : pieces) {
            SDL_DestroyTexture(piece);
            piece = nullptr;
        }
        for (auto*& piece : detailPieces) {
            SDL_DestroyTexture(piece);
            piece = nullptr;
        }
        SDL_DestroyTexture(successBadge);
        successBadge = nullptr;
        for (auto*& badge : outcomeBadges) {
            SDL_DestroyTexture(badge);
            badge = nullptr;
        }
        for (auto*& badge : outcomeBadgesGray) {
            SDL_DestroyTexture(badge);
            badge = nullptr;
        }
        SDL_DestroyTexture(checkHalo);
        checkHalo = nullptr;
        SDL_DestroyTexture(mateBadge);
        mateBadge = nullptr;
        SDL_DestroyTexture(promotionBadge);
        promotionBadge = nullptr;
        SDL_DestroyTexture(streakFire);
        streakFire = nullptr;
        SDL_DestroyTexture(streakFireGray);
        streakFireGray = nullptr;
        throw;
    }
    rendererGuard.release();
    windowGuard.release();
}
void View::preparePieceTextures() {
    int width = 0, height = 0;
    SDL_GetRendererOutputSize(renderer_, &width, &height);
    const int mainSize = pieceRasterSize(boardSquareSize, width, height);
    if (mainSize == mainPieceRasterSize)
        return;

    const int detailSize = pieceRasterSize(puzzlePreviewPieceSize, width, height);
    for (size_t i = 0; i < names.size(); ++i) {
        std::string path = pieceAssets + (i < 6 ? 'w' : 'b');
        path += char(std::toupper(names[i]));
        path += ".svg";
        if (pieces[i])
            SDL_DestroyTexture(std::exchange(pieces[i], nullptr));
        if (detailPieces[i])
            SDL_DestroyTexture(std::exchange(detailPieces[i], nullptr));
        pieces[i] = loadPiece(renderer_, path, mainSize);
        detailPieces[i] = loadPiece(renderer_, path, detailSize);
    }
    mainPieceRasterSize = mainSize;
}

void View::windowEvent(const SDL_WindowEvent& event) {
    if (!portableAspect || event.windowID != SDL_GetWindowID(window_))
        return;
    if (event.event == SDL_WINDOWEVENT_MAXIMIZED || event.event == SDL_WINDOWEVENT_MINIMIZED ||
        event.event == SDL_WINDOWEVENT_RESTORED) {
        int width, height;
        SDL_GetWindowSize(window_, &width, &height);
        aspect = AspectCorrection(width, height);
    } else if (event.event == SDL_WINDOWEVENT_RESIZED || event.event == SDL_WINDOWEVENT_SIZE_CHANGED)
        maintainWindowAspect(window_, aspect, event.event == SDL_WINDOWEVENT_RESIZED);
}

void View::destroyResources() {
    uiFont.reset();
    trendLayer.reset();
    performanceLayer.reset();
    for (auto* piece : pieces)
        SDL_DestroyTexture(piece);
    for (auto* piece : detailPieces)
        SDL_DestroyTexture(piece);
    SDL_DestroyTexture(successBadge);
    for (auto* badge : outcomeBadges)
        SDL_DestroyTexture(badge);
    for (auto* badge : outcomeBadgesGray)
        SDL_DestroyTexture(badge);
    SDL_DestroyTexture(checkHalo);
    SDL_DestroyTexture(mateBadge);
    SDL_DestroyTexture(promotionBadge);
    SDL_DestroyTexture(streakFire);
    SDL_DestroyTexture(streakFireGray);
    SDL_DestroyRenderer(renderer_);
    SDL_DestroyWindow(window_);
}
View::~View() {
    destroyResources();
}

void View::drawSidebar(const Game& model, const PuzzlePresentation& presentation) {
    const auto& game = model.state();
    constexpr int sidebar = sidebarTextLeft;
    const auto measure = [this](const std::string& value) { return uiFont.width(value); };
    drawStreak(renderer_, uiFont, presentation.streakSolvedToday ? streakFire : streakFireGray, sidebar, 24,
               presentation.streak);
    if (presentation.puzzleStreak)
        uiFont.draw(renderer_, sidebar, 60, "Puzzle streak: " + std::to_string(presentation.puzzleStreakScore));
    else
        drawPlayerRating(renderer_, uiFont, sidebar, 60, presentation.rating);
    const bool revealRating = model.puzzleRatingVisible();
    uiFont.draw(renderer_, sidebar, 60 + normalTextLineHeight,
                "Puzzle rating: " + (revealRating ? model.puzzle().rating : "???"));
    const bool complete = model.themesVisible();
    const auto themes = complete ? themeList(model.puzzle().themes, measure) : ThemeList{};
    int feedback = complete ? sidebarCompletedFeedbackTop : 240;
    const auto headline = model.sidebarHeadline();
    uiFont.draw(renderer_, sidebar, 120, headline);
    std::vector<std::string> explanationLines;
    std::istringstream explanation(presentation.evaluation);
    for (std::string line; std::getline(explanation, line);) {
        auto wrapped = wrapThemeLabel(line, measure, 204);
        explanationLines.insert(explanationLines.end(), wrapped.begin(), wrapped.end());
    }
    for (size_t i = 0; i < explanationLines.size(); ++i)
        uiFont.draw(renderer_, sidebar, 144 + static_cast<int>(i) * normalTextLineHeight, explanationLines[i]);
    if (!explanationLines.empty())
        feedback = std::max(feedback, 144 + static_cast<int>(explanationLines.size()) * normalTextLineHeight + 12);
    for (size_t line = 0; line < themes.lines.size(); ++line)
        uiFont.draw(renderer_, sidebar, sidebarThemesTop + static_cast<int>(line) * sidebarThemeLineHeight,
                    themes.lines[line]);
    // Review and random selection have no target difficulty shortcut.
    if (!presentation.puzzleStreak)
        uiFont.draw(renderer_, sidebar, 700,
                    puzzleSelectionHint(handheld, presentation.difficulty, presentation.mode, presentation.reviewing),
                    mutedTextColor);
    const std::string streakControls =
        game.attempted && !model.successfulAttempt()
            ? (handheld ? "D-pad: cursor\nA: select / move\nB: cancel\nL: restart puzzle\nR: new streak"
                        : "Arrows: cursor\nEnter: select/move\nBackspace: cancel\nR: restart puzzle\nN: new streak")
        : game.session.solved
            ? ""
            : (handheld ? "D-pad: cursor\nA: select / move\nB: cancel\nY: Hint/Solution\nL: restart puzzle"
                        : "Arrows: cursor\nEnter: select/move\nBackspace: cancel\nH: Hint/Solution\nR: restart puzzle");
    uiFont.draw(
        renderer_, sidebar, sidebarControlsTop,
        presentation.puzzleStreak ? streakControls
        : game.playOn
            ? (game.choosing
                   ? promotionControls(handheld) + (handheld ? "\nB: cancel\nL: restart puzzle\nR: next puzzle"
                                                             : "\nBackspace: cancel\nR: restart puzzle\nN: next puzzle")
               : handheld ? "D-pad: cursor\nA: select / move\nB: cancel\nL: restart puzzle\nR: next puzzle"
                          : "Arrows: cursor\nEnter: select/move\nBackspace: cancel\nR: restart puzzle\nN: next puzzle")
            : sidebarControls(handheld, game.solutionVisible, game.session.solved),
        mutedTextColor, 2, compactSidebarLineHeight);
    uiFont.draw(renderer_, sidebar, 666, std::string(optionsControlLabel(handheld, menuOpensOptions)) + ": options",
                mutedTextColor);
    bool auxiliaryVisible = false;
    if (!game.animations.active()) {
        const auto auxiliary = game.choosing ? "Select the promotion" : presentation.status;
        auxiliaryVisible = !auxiliary.empty();
        if (auxiliaryVisible)
            uiFont.draw(renderer_, sidebar, feedback, auxiliary);
        if (game.session.solved && !game.solutionVisible && !presentation.puzzleStreak)
            uiFont.draw(renderer_, sidebar, feedback + 24, completionControl(handheld), mutedTextColor);
    }
    if (game.solutionVisible)
        uiFont.draw(renderer_, sidebar, feedback + 24, "Attempt: failed");
    const int warningTop = complete ? feedback + 54 : std::max(294, feedback + (auxiliaryVisible ? 24 : 0));
    uiFont.draw(renderer_, sidebar, warningTop, presentation.warning);
}

void View::drawMore(const MoreScreen& model) {
    const auto& more = model.state();
    SDL_SetRenderDrawColor(renderer_, 23, 30, 40, 255);
    SDL_RenderClear(renderer_);
    if (!model.inActivity())
        text(renderer_, 48, 36,
             more.screen == Screen::More       ? "Options"
             : more.screen == Screen::Credits  ? "Credits"
             : more.screen == Screen::Database ? "Puzzles"
             : more.screen == Screen::Themes   ? "Puzzle themes"
             : more.screen == Screen::Ratings  ? "Puzzle ratings"
             : more.screen == Screen::Sounds   ? "Sounds"
                                               : "Activity",
             4);
    if (model.inActivity())
        drawActivityTabs(model);
    constexpr int footerLeft = 48, footerTextScale = 2;
    const std::string navigationHints = model.inActivity()
                                            ? model.activityNavigationHints(handheld, menuOpensOptions)
                                            : std::string(handheld ? "B: back   " : "Backspace: back   ") +
                                                  optionsControlLabel(handheld, menuOpensOptions) + ": puzzle";
    text(renderer_, footerLeft, moreFooterTop, navigationHints, footerTextScale, moreMuted);
    switch (more.screen) {
    case Screen::More:
        drawOptions(model);
        break;
    case Screen::Sounds:
        drawSounds(model);
        break;
    case Screen::Database:
        drawDatabase(model);
        break;
    case Screen::Ratings:
        drawRatings(model);
        break;
    case Screen::Themes:
        drawThemes(model);
        break;
    case Screen::Credits:
        drawCredits();
        break;
    case Screen::PuzzleDetail:
        drawPuzzleDetail(model);
        break;
    case Screen::History:
        drawHistory(model);
        break;
    case Screen::Performance:
        drawPerformance(model);
        break;
    case Screen::Rating:
        drawRatingTrend(model);
        break;
    case Screen::Calendar:
        drawCalendar(model);
        break;
    case Screen::Puzzle:
        break;
    }
}

void View::drawBox(int x, int y, int w, int h, SDL_Color color) {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_Rect rect{x, y, w, h};
    SDL_RenderFillRect(renderer_, &rect);
}

void View::drawFilterCounts(const MoreScreen& model, bool ratingFirst) {
    const auto& counts = model.databaseStatistics();
    const std::string summary =
        "Selected puzzles: " + std::to_string(ratingFirst ? counts.ratingSelected : counts.themeSelected) +
        (ratingFirst ? "; Filtered by theme: " : "; Filtered by rating: ") + std::to_string(counts.total) +
        "; Filtered & unattempted: " + std::to_string(counts.total - counts.attempted);
    const auto lines = wrapThemeLabel(summary, [this](const std::string& line) { return textWidth(line, 2); }, 864);
    const int top = 624 - std::max(0, static_cast<int>(lines.size()) - 1) * normalTextLineHeight;
    for (size_t line = 0; line < lines.size(); ++line)
        text(renderer_, 48, top + int(line) * normalTextLineHeight, lines[line], 2, moreLight);
}

void View::drawActivityTabs(const MoreScreen& model) {
    constexpr int tabTop = 29, tabBottom = 68, tabWidth = 196, tabGap = 16;
    constexpr int selectedTabRaise = 6, tabBorderWidth = 2, tabTextScale = 2;
    constexpr int tabTextTopPadding = 12, selectedTabTextTopPadding = 14;
    constexpr int tabsWidth = static_cast<int>(MoreScreen::activityTabs.size()) * (tabWidth + tabGap) - tabGap;
    constexpr int tabsLeft = (logicalScreenWidth - tabsWidth) / 2;
    const SDL_Color activeBorder = moreMuted, inactiveBorder{65, 79, 94, 255};
    constexpr SDL_Color pageBackground{23, 30, 40, 255}, inactiveTabBackground{29, 39, 51, 255};
    // A shared paper edge extends beyond the centered tabs on both sides.
    // The active tab opens into the page.
    drawBox(0, tabBottom, logicalScreenWidth, tabBorderWidth, activeBorder);
    for (size_t i = 0; i < MoreScreen::activityTabs.size(); ++i) {
        const int x = tabsLeft + static_cast<int>(i) * (tabWidth + tabGap);
        const bool active = model.activityTab() == MoreScreen::activityTabs[i].screen;
        const int top = tabTop - (active ? selectedTabRaise : 0);
        const int height = tabBottom - top + tabBorderWidth;
        const auto border = active ? activeBorder : inactiveBorder;
        drawBox(x, top, tabWidth, height, active ? pageBackground : inactiveTabBackground);
        drawBox(x, top, tabWidth, tabBorderWidth, border);
        drawBox(x, top, tabBorderWidth, height, border);
        drawBox(x + tabWidth - tabBorderWidth, top, tabBorderWidth, height, border);
        if (!active)
            drawBox(x, tabBottom, tabWidth, tabBorderWidth, activeBorder);
        const std::string label = MoreScreen::activityTabs[i].label;
        const int textTop = top + (active ? selectedTabTextTopPadding : tabTextTopPadding);
        text(renderer_, x + (tabWidth - textWidth(label, tabTextScale)) / 2, textTop, label, tabTextScale,
             active ? moreLight : moreMuted);
    }
}

void View::drawOptions(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& items = model.rows();
    constexpr int rowTop = 132, rowHeight = 50, rowSpacing = 62, rowAreaBottom = 562;
    const int bottomCount = static_cast<int>(
        std::count_if(items.begin(), items.end(), [](const MoreRow& row) { return row.bottomAnchored; }));
    int topIndex = 0, bottomIndex = 0;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const int y = items[i].bottomAnchored
                          ? rowAreaBottom - rowHeight - (bottomCount - 1 - bottomIndex++) * rowSpacing
                          : rowTop + topIndex++ * rowSpacing;
        if (i == more.selection) {
            drawBox(48, y, 864, rowHeight, {36, 48, 61, 255});
            drawBox(48, y, 4, rowHeight, moreLight);
        }
        text(renderer_, 76, y + 18, items[i].label, 3, i == more.selection && items[i].enabled ? moreLight : moreMuted);
    }
    const auto help =
        wrapThemeLabel(model.selectedRow().help, [this](const std::string& line) { return textWidth(line, 2); }, 840);
    const int helpTop = 666 - static_cast<int>(help.size()) * normalTextLineHeight;
    for (size_t line = 0; line < help.size(); ++line)
        text(renderer_, 48, helpTop + static_cast<int>(line) * normalTextLineHeight, help[line], 2, moreMuted);
    if (more.confirmEndStreak) {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 160);
        SDL_Rect shade{0, 0, logicalScreenWidth, logicalScreenHeight};
        SDL_RenderFillRect(renderer_, &shade);
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
        drawBox(150, 220, 660, 260, {23, 30, 40, 255});
        SDL_SetRenderDrawColor(renderer_, moreMuted.r, moreMuted.g, moreMuted.b, 255);
        SDL_Rect panel{150, 220, 660, 260};
        SDL_RenderDrawRect(renderer_, &panel);
        text(renderer_, 180, 250, "End this Puzzle Streak?", 3, moreLight);
        text(renderer_, 180, 298, "Changing practice mode records the current score and ends the run.", 2, moreMuted);
        const char* labels[]{"Keep playing", "End streak"};
        for (int i = 0; i < 2; ++i) {
            const bool selected = more.endStreakChoice == i;
            const auto button = modalButton(panel, 30, 260, 54, i, 2);
            drawBox(button.x, button.y, button.w, button.h,
                    selected ? SDL_Color{54, 73, 88, 255} : SDL_Color{29, 39, 51, 255});
            uiFont.drawCentered(renderer_, button, labels[i], selected ? moreLight : moreMuted);
        }
    }
}

void View::drawSounds(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& rows = model.soundRows();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const int y = 176 + i * 108;
        const bool selected = i == more.soundSelection;
        if (selected) {
            drawBox(48, y, 864, 66, {36, 48, 61, 255});
            drawBox(48, y, 4, 66, moreLight);
        }
        text(renderer_, 76, y + 20, rows[i].label, 3, selected ? moreLight : moreMuted);
    }
}

void View::drawDatabase(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& stats = model.databaseStatistics();
    const auto& selection = model.databaseSelection();
    std::ostringstream percentage;
    percentage << std::fixed << std::setprecision(1) << stats.attemptedPercent();
    text(renderer_, 48, 112, "Current filter", 2, moreMuted);
    if (!more.databaseRow) {
        drawBox(48, 152, 864, 64, {36, 48, 61, 255});
        drawBox(48, 152, 4, 64, moreLight);
    }
    text(renderer_, 76, 172,
         "Themes: " + (selection.themes.empty() ? std::string("All themes")
                                                : std::to_string(selection.themes.size()) +
                                                      (selection.themes.size() == 1 ? " theme" : " themes")),
         3, moreLight);
    std::string combined;
    for (const auto& token : selection.themes) {
        const auto labels = themeLabels(token);
        if (!labels.empty())
            combined += (combined.empty() ? "" : ", ") + labels.front();
    }
    const auto lines = wrapThemeLabel(combined, [this](const std::string& line) { return textWidth(line, 2); }, 840);
    for (size_t i = 0; i < std::min(size_t(4), lines.size()); ++i)
        text(renderer_, 76, 228 + int(i) * normalTextLineHeight, lines[i] + (i == 3 && lines.size() > 4 ? " ..." : ""),
             2, moreMuted);
    if (more.databaseRow) {
        drawBox(48, 352, 864, 64, {36, 48, 61, 255});
        drawBox(48, 352, 4, 64, moreLight);
    }
    text(renderer_, 76, 372,
         "Rating range: " + (selection.minimum == 0 && selection.maximum == 4000
                                 ? std::string("All ratings")
                                 : std::to_string(selection.minimum) + " - " + std::to_string(selection.maximum)),
         3, moreLight);
    text(renderer_, 48, 480, "Attempted: " + percentage.str() + "%", 2, moreLight);
    text(renderer_, 48, 504,
         std::to_string(stats.attempted) + " of " + std::to_string(stats.total) + " puzzles in the current filter", 2,
         moreMuted);
    text(renderer_, 48, 552, "Available near your rating: " + std::to_string(stats.availableNearby), 2, moreLight);
    text(renderer_, 48, 576, "Unattempted puzzles within +/- 50 rating points", 2, moreMuted);
    text(renderer_, 48, 624, handheld ? "D-pad: select   A: change filter" : "Up/Down: select   Enter: change filter",
         2, moreMuted);
    if (selection.themeFiltered())
        text(renderer_, 48, 648, "Theme-filtered puzzles do not adjust your rating.", 2, moreMuted);
}

void View::drawRatings(const MoreScreen& model) {
    const auto& more = model.state();
    text(renderer_, 48, 100, "Choose a rating range from 450 to 2800.", 2, moreMuted);
    const auto& rows = MoreScreen::ratingRows;
    for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
        const int y = 176 + row * 108;
        if (row == more.ratingSelection) {
            drawBox(48, y, 864, 66, {36, 48, 61, 255});
            drawBox(48, y, 4, 66, moreLight);
        }
        text(renderer_, 76, y + 20, model.ratingRowLabel(rows[row]), 3,
             row == more.ratingSelection ? moreLight : moreMuted);
    }
    text(renderer_, 48, 530,
         handheld ? "D-pad Up/Down: select a row\nD-pad Left/Right: adjust by 50 points"
                  : "Up/Down: select a row\nLeft/Right: adjust by 50 points",
         2, moreMuted);
    text(renderer_, 48, 590, handheld ? "A on All ratings: reset range" : "Enter on All ratings: reset range", 2,
         moreMuted);
    drawFilterCounts(model, true);
}

void View::drawThemes(const MoreScreen& model) {
    const auto& more = model.state();
    text(renderer_, 48, 100, "Include puzzles matching any selected theme.", 2, moreMuted);
    const auto& themes = model.themes();
    const auto& selected = model.databaseSelection().themes;
    auto drawTheme = [&](int index, int x, int y, int width) {
        const bool checked = index == 0
                                 ? selected.empty()
                                 : std::find(selected.begin(), selected.end(), themes[index - 1]) != selected.end();
        if (index == more.themeSelection) {
            drawBox(x, y, width, 40, {36, 48, 61, 255});
            drawBox(x, y, 4, 40, moreLight);
        }
        const auto labels = index ? themeLabels(themes[index - 1]) : std::vector<std::string>{"All themes"};
        const std::string prefix = checked ? "[x] " : "[ ] ";
        const int labelX = x + themeTextInset + textWidth(prefix, 2);
        const int labelWidth = width - (labelX - x) - 12;
        auto lines = wrapThemeLabel(
            labels.empty() ? "?" : labels.front(), [this](const std::string& line) { return textWidth(line, 2); },
            labelWidth);
        // Two normal-size lines fit each cell. Unusually long custom metadata
        // is abbreviated within the cell rather than overlapping its neighbor.
        if (lines.size() > 2) {
            lines.resize(2);
            while (!lines.back().empty() && textWidth(lines.back() + "...", 2) > labelWidth)
                lines.back().pop_back();
            lines.back() += "...";
        }
        const int top = y + (lines.size() > 1 ? 2 : 10);
        const auto color = index == more.themeSelection ? moreLight : moreMuted;
        text(renderer_, x + themeTextInset, top, prefix, 2, color);
        for (size_t line = 0; line < lines.size(); ++line)
            text(renderer_, labelX, top + int(line) * 20, lines[line], 2, color);
    };
    drawTheme(0, 48, 152, 864);
    const int first = model.firstThemeRow();
    const int columns = model.themeColumns();
    const int width = (themeGridWidth - (columns - 1) * themeColumnGap) / columns;
    for (int row = 0; row < MoreScreen::themeVisibleRows; ++row)
        for (int column = 0; column < columns; ++column) {
            const int index = (first + row) * columns + column + 1;
            if (index <= static_cast<int>(themes.size()))
                drawTheme(index, 48 + column * (width + themeColumnGap), 200 + row * 44, width);
        }
    drawFilterCounts(model, false);
    text(renderer_, 48, 648, handheld ? "D-pad: navigate   A: toggle" : "Arrows: navigate   Enter: toggle", 2,
         moreMuted);
}

void View::drawCredits() {
    constexpr int left = 48, sourceTop = 132, attributionsTop = 204;
    text(renderer_, left, sourceTop, "Source: https://github.com/ctbk/miniloong_chess", 2, moreLight);
    text(renderer_, left, attributionsTop,
         "Puzzle data: Lichess / CC0\n"
         "Piece set: Staunty by sadsnake1, via Lichess\n"
         "  CC BY-NC-SA 4.0\n"
         "Sounds: EdinburghCollective, Lichess lisp set\n"
         "  CC BY-NC-SA 4.0; converted to mono PCM WAV\n"
         "\n"
         "Engine: Stockfish 11 by Stockfish contributors\n"
         "  GPL-3.0-or-later; license and source in engines/\n"
         "Built with SDL2, SQLite and chess-library.\n"
         "QR codes: Project Nayuki / MIT\n"
         "Font: Noto Sans Condensed / SIL OFL 1.1\n"
         "  Copyright 2018 The Noto Project Authors\n"
         "  License: assets/fonts/OFL.txt\n",
         2, moreMuted);
}

void View::drawPuzzleDetail(const MoreScreen& model) {
    const auto* attempt = model.selectedAttempt();
    if (!attempt)
        return;
    constexpr int left = 48, contentTop = 154, fieldSpacing = 46;
    constexpr int valueX = 220, themesTop = 460, themesWidth = 480;
    constexpr int previewSize = puzzlePreviewBoardSize, previewLeft = 594, previewTop = 94;
    constexpr int previewGap = 24, urlTextScale = 1, urlLineHeight = 20;
    constexpr SDL_Rect boardBounds{previewLeft, previewTop, previewSize, previewSize};
    constexpr SDL_Rect qrBounds{previewLeft, boardBounds.y + boardBounds.h + previewGap, previewSize, previewSize};
    constexpr int urlTop = contentTop + 5 * fieldSpacing;
    static_assert(qrBounds.y + qrBounds.h <= moreFooterTop);
    drawEmptyBoard(renderer_, boardBounds);
    if (attempt->startingBoard) {
        preparePieceTextures();
        const auto& board = *attempt->startingBoard;
        const bool white = board.sideToMove() == chess::Color::WHITE;
        constexpr int last = boardSquaresPerSide - 1;
        const int setupFrom = attempt->setupMove.empty() ? -1 : chess::Square(attempt->setupMove.substr(0, 2)).index();
        const int setupTo = attempt->setupMove.empty() ? -1 : chess::Square(attempt->setupMove.substr(2, 2)).index();
        const int checkedKing = board.inCheck() ? board.kingSq(board.sideToMove()).index() : -1;
        for (int square = 0; square < boardSquaresPerSide * boardSquaresPerSide; ++square) {
            const int file = square % boardSquaresPerSide, rank = square / boardSquaresPerSide;
            const int column = white ? file : last - file, row = white ? last - rank : rank;
            const int x = column * previewSize / boardSquaresPerSide, y = row * previewSize / boardSquaresPerSide;
            const int width = (column + 1) * previewSize / boardSquaresPerSide - x;
            const int height = (row + 1) * previewSize / boardSquaresPerSide - y;
            if (square == setupFrom || square == setupTo) {
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer_, lastMoveGreen.r, lastMoveGreen.g, lastMoveGreen.b, lastMoveGreen.a);
                const SDL_Rect highlight{boardBounds.x + x, boardBounds.y + y, width, height};
                SDL_RenderFillRect(renderer_, &highlight);
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
            }
            if (square == checkedKing) {
                const SDL_Rect halo{boardBounds.x + x, boardBounds.y + y, width, height};
                SDL_RenderCopy(renderer_, checkHalo, nullptr, &halo);
            }
            const auto piece = board.at(chess::Square(square));
            if (piece == chess::Piece::NONE)
                continue;
            const auto index = names.find(static_cast<std::string>(piece));
            if (index == std::string::npos)
                continue;
            const SDL_Rect destination{boardBounds.x + x + (width - puzzlePreviewPieceSize) / 2,
                                       boardBounds.y + y + (height - puzzlePreviewPieceSize) / 2,
                                       puzzlePreviewPieceSize, puzzlePreviewPieceSize};
            SDL_RenderCopy(renderer_, detailPieces[index], nullptr, &destination);
        }
    }
    text(renderer_, left, 88, "Puzzle detail", 3, moreLight);
    text(renderer_, left, contentTop, "Attempted on", 2, moreMuted);
    text(renderer_, valueX, contentTop, attempt->date, 2, moreLight);
    text(renderer_, left, contentTop + fieldSpacing, "Outcome", 2, moreMuted);
    text(renderer_, valueX, contentTop + fieldSpacing, attempt->solved ? "Solved" : "Failed", 2, moreLight);
    text(renderer_, left, contentTop + 2 * fieldSpacing, "Rated?", 2, moreMuted);
    text(renderer_, valueX, contentTop + 2 * fieldSpacing,
         !attempt->rated   ? "Unknown"
         : *attempt->rated ? "Yes"
                           : "No",
         2, moreLight);
    text(renderer_, left, contentTop + 3 * fieldSpacing, "Puzzle rating", 2, moreMuted);
    text(renderer_, valueX, contentTop + 3 * fieldSpacing,
         attempt->puzzleRating ? std::to_string(*attempt->puzzleRating) : "--", 2, moreLight);
    text(renderer_, left, contentTop + 4 * fieldSpacing, "ID", 2, moreMuted);
    const auto idLines = wrapThemeLabel(
        attempt->puzzleId, [this](const std::string& line) { return textWidth(line, 2); },
        themesWidth - (valueX - left));
    if (!idLines.empty())
        text(renderer_, valueX, contentTop + 4 * fieldSpacing, idLines.front() + (idLines.size() > 1 ? "..." : ""), 2,
             moreLight);
    const auto url = attempt->lichessUrl();
    text(renderer_, left, urlTop, "Link", 2, moreMuted);
    const auto urlLines = wrapThemeLabel(
        url, [this](const std::string& line) { return textWidth(line, urlTextScale); }, themesWidth - (valueX - left));
    constexpr int urlLineLimit = (themesTop - normalTextLineHeight - urlTop) / urlLineHeight;
    for (int i = 0; i < std::min(urlLineLimit, static_cast<int>(urlLines.size())); ++i)
        text(renderer_, valueX, urlTop + i * urlLineHeight,
             urlLines[i] + (i == urlLineLimit - 1 && static_cast<int>(urlLines.size()) > urlLineLimit ? "..." : ""),
             urlTextScale, moreLight);
    text(renderer_, left, themesTop - normalTextLineHeight, "Themes", 2, moreMuted);
    std::string themes;
    for (const auto& label : themeLabels(attempt->themes))
        themes += (themes.empty() ? "" : ", ") + label;
    auto lines = wrapThemeLabel(
        themes.empty() ? "Unavailable" : themes, [this](const std::string& line) { return textWidth(line, 2); },
        themesWidth);
    constexpr int themeLines = (moreFooterTop - themesTop) / normalTextLineHeight;
    for (int i = 0; i < std::min(themeLines, static_cast<int>(lines.size())); ++i)
        text(renderer_, left, themesTop + i * normalTextLineHeight,
             lines[i] + (i == themeLines - 1 && static_cast<int>(lines.size()) > themeLines ? "..." : ""), 2,
             moreLight);
    if (url != cachedPuzzleUrl) {
        cachedPuzzleUrl = url;
        cachedPuzzleQr.reset();
        try {
            // Keep QR modules large enough to scan.
            constexpr int maximumQrVersion = 6;
            cachedPuzzleQr = qrcodegen::QrCode::encodeSegments(qrcodegen::QrSegment::makeSegments(url.c_str()),
                                                               qrcodegen::QrCode::Ecc::MEDIUM, 1, maximumQrVersion);
        } catch (const qrcodegen::data_too_long&) { /* Keep the URL visible without a misleading QR. */
        }
    }
    if (cachedPuzzleQr)
        drawQrCode(renderer_, *cachedPuzzleQr, qrBounds);
    else
        text(renderer_, qrBounds.x, qrBounds.y, "QR unavailable", 2, moreMuted);
}

void View::drawHistory(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& attempts = model.history();
    if (attempts.empty()) {
        text(renderer_, 48, 180, "No puzzle attempts yet.", 3, moreMuted);
        return;
    }
    constexpr int listLeft = 48, listWidth = logicalScreenWidth - 2 * listLeft;
    constexpr int rowsTop = 160, rowHeight = 38, textInset = 9, sigilSize = 24;
    constexpr int headerTop = rowsTop - rowHeight;
    constexpr int dateColumn = 0, outcomeColumn = 1, ratedColumn = 2, ratingColumn = 3, idColumn = 4;
    constexpr int dateWidth = 204, statusWidth = 144, ratingWidth = 208;
    constexpr std::array<int, 5> columnWidths{
        {dateWidth, statusWidth, statusWidth, ratingWidth, listWidth - dateWidth - 2 * statusWidth - ratingWidth}};
    constexpr std::array<const char*, 5> headers{{"Date", "Outcome", "Rated?", "Puzzle rating", "ID"}};
    const auto cell = [&](int column, int top) {
        int x = listLeft;
        for (int i = 0; i < column; ++i)
            x += columnWidths[i];
        return SDL_Rect{x, top, columnWidths[column], rowHeight};
    };
    const auto drawCell = [&](int column, int top, const std::string& value, SDL_Color color) {
        uiFont.drawCentered(renderer_, cell(column, top), value, color, 2);
    };
    text(renderer_, listLeft, 88, "Latest " + std::to_string(attempts.size()) + " attempts (newest first)", 2,
         moreMuted);
    for (int column = 0; column < static_cast<int>(headers.size()); ++column)
        drawCell(column, headerTop, headers[column], moreMuted);
    for (int row = 0; row < MoreScreen::historyVisibleRows; ++row) {
        const int index = more.historyFirstRow + row;
        if (index >= static_cast<int>(attempts.size()))
            break;
        const auto& attempt = attempts[index];
        const int y = rowsTop + row * rowHeight;
        if (index == more.historySelection) {
            drawBox(listLeft, y, listWidth, rowHeight, {36, 48, 61, 255});
            drawBox(listLeft, y, 4, rowHeight, moreLight);
        }
        drawCell(dateColumn, y, attempt.date, moreLight);
        const auto outcomeCell = cell(outcomeColumn, y);
        const SDL_Rect sigil{outcomeCell.x + (outcomeCell.w - sigilSize) / 2, y + (rowHeight - sigilSize) / 2,
                             sigilSize, sigilSize};
        const auto& badges = attempt.rated == false ? outcomeBadgesGray : outcomeBadges;
        SDL_RenderCopy(renderer_, badges[attempt.solved ? 0 : 1], nullptr, &sigil);
        drawCell(ratedColumn, y, !attempt.rated ? "Unknown" : *attempt.rated ? "Yes" : "No", moreLight);
        drawCell(ratingColumn, y, attempt.puzzleRating ? std::to_string(*attempt.puzzleRating) : "--", moreLight);
        drawCell(idColumn, y, attempt.puzzleId, moreLight);
    }
    text(renderer_, listLeft, rowsTop + MoreScreen::historyVisibleRows * rowHeight + textInset,
         std::to_string(more.historySelection + 1) + " / " + std::to_string(attempts.size()), 2, moreMuted);
}

void View::drawPerformance(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& periods = model.performance().periods;
    if (periods.empty()) {
        text(renderer_, 48, 180, "No rated attempts in the last 90 days.", 3, moreMuted);
        return;
    }
    const auto& period = periods[more.performancePeriod];
    text(renderer_, 760, 86, "< " + std::to_string(period.days) + (period.days == 1 ? " day >" : " days >"), 3,
         moreLight);
    text(renderer_, 760, 210, "Performance", 2, moreMuted);
    text(renderer_, 760, 242, std::to_string(period.overall.performance()), 4, ratingGraphColor);
    text(renderer_, 760, 314, "Rated attempts", 1, moreMuted);
    text(renderer_, 760, 344, std::to_string(period.count), 3, moreLight);
    text(renderer_, 760, 410, "Solved", 2, moreMuted);
    text(renderer_, 760, 442, std::to_string(std::lround(100.0 * period.overall.solved / period.count)) + "%", 3,
         moreLight);
    const auto& themes = period.themes;
    const auto [low, high] = period.axisBounds();
    if (themes.size() >= 3) {
        constexpr double pi = 3.14159265358979323846;
        constexpr int graphRadius = 225, labelGap = 8;
        constexpr int labelRadius = graphRadius + labelGap;
        constexpr SDL_Point graphCenter{boardSize / 2, 366};
        constexpr SDL_Rect graphBounds{graphCenter.x - labelRadius, graphCenter.y - labelRadius, labelRadius * 2 + 1,
                                       labelRadius * 2 + 1};
        auto point = [&](size_t i, double fraction) {
            const double angle = -pi / 2 + 2 * pi * i / themes.size();
            return SDL_Point{graphCenter.x + int(std::lround(graphRadius * fraction * std::cos(angle))),
                             graphCenter.y + int(std::lround(graphRadius * fraction * std::sin(angle)))};
        };
        std::vector<SDL_Point> scores;
        for (size_t i = 0; i < themes.size(); ++i) {
            // An exactly flat, hundred-aligned range has no radial span.
            scores.push_back(point(i, high == low ? 0.0 : double(themes[i].performance() - low) / (high - low)));
        }
        const int rings = (high - low) / PerformancePeriod::ratingStep;
        if (rings != cachedPerformanceRings || scores.size() != cachedPerformancePoints.size() ||
            !std::equal(scores.begin(), scores.end(), cachedPerformancePoints.begin(),
                        [](SDL_Point a, SDL_Point b) { return a.x == b.x && a.y == b.y; })) {
            performanceLayer.reset();
            cachedPerformancePoints = scores;
            cachedPerformanceRings = rings;
        }
        auto drawGraph = [&](SDL_Renderer* renderer, const SDL_Rect& bounds, float scale, bool smooth) {
            constexpr SDL_Color gridColor{65, 79, 94, 255};
            constexpr float gridStrokeRadius = 0.5f, profileStrokeRadius = 0.9f;
            constexpr int scoreMarkerSize = 6;
            auto segment = [scale](SDL_Point a, SDL_Point b) -> GraphSegment {
                return {{a.x * scale, a.y * scale}, {b.x * scale, b.y * scale}};
            };
            auto rasterPoint = [scale](SDL_Point logical) {
                return SDL_Point{int(std::lround(logical.x * scale)), int(std::lround(logical.y * scale))};
            };
            SDL_SetRenderDrawColor(renderer, 23, 30, 40, 255);
            SDL_RenderFillRect(renderer, &bounds);
            if (smooth) {
                std::vector<SDL_Point> rasterScores;
                rasterScores.reserve(scores.size());
                for (const auto& score : scores)
                    rasterScores.push_back(rasterPoint(score));
                drawPerformanceFill(renderer, rasterPoint(graphCenter), int(std::ceil(graphRadius * scale)),
                                    rasterScores);
            }

            std::vector<GraphSegment> grid, profile;
            for (int ring = 1; ring <= rings; ++ring) {
                const double fraction = double(ring) / rings;
                auto previous = point(themes.size() - 1, fraction);
                for (size_t i = 0; i < themes.size(); ++i) {
                    const auto next = point(i, fraction);
                    grid.push_back(segment(previous, next));
                    previous = next;
                }
            }
            for (size_t i = 0; i < themes.size(); ++i) {
                grid.push_back(segment(graphCenter, point(i, 1)));
                profile.push_back(segment(scores[i], scores[(i + 1) % scores.size()]));
            }
            auto drawStroke = [&](const std::vector<GraphSegment>& segments, SDL_Color color, float radius) {
                if (smooth) {
                    drawGraphStroke(renderer, bounds, segments, color, std::max(gridStrokeRadius, radius * scale));
                } else {
                    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
                    for (const auto& [a, b] : segments)
                        SDL_RenderDrawLine(renderer, int(a.x), int(a.y), int(b.x), int(b.y));
                }
            };
            drawStroke(grid, gridColor, gridStrokeRadius);
            drawStroke(profile, ratingGraphColor, profileStrokeRadius);
            SDL_SetRenderDrawColor(renderer, ratingGraphColor.r, ratingGraphColor.g, ratingGraphColor.b, 255);
            const int markerSize = std::max(1, int(std::lround(scoreMarkerSize * scale)));
            for (const auto& score : scores) {
                const auto p = rasterPoint(score);
                const SDL_Rect marker{p.x - markerSize / 2, p.y - markerSize / 2, markerSize, markerSize};
                SDL_RenderFillRect(renderer, &marker);
            }
        };
        float sx, sy;
        SDL_RenderGetScale(renderer_, &sx, &sy);
        const float rasterScale = std::min({sx, sy, 1.0f});
        const auto scaleToPixel = [rasterScale](int logical) { return int(std::lround(logical * rasterScale)); };
        const SDL_Rect rasterBounds{scaleToPixel(graphBounds.x), scaleToPixel(graphBounds.y),
                                    scaleToPixel(graphBounds.w), scaleToPixel(graphBounds.h)};
        if (!performanceLayer.draw(renderer_, graphBounds, rasterBounds, [&](SDL_Renderer* target) {
                drawGraph(target, rasterBounds, rasterScale, true);
            }))
            drawGraph(renderer_, graphBounds, 1.0f, false);
        for (size_t i = 0; i < themes.size(); ++i) {
            const auto end = point(i, double(labelRadius) / graphRadius);
            const auto label = themeLabels(themes[i].theme).front();
            const auto score = "(" + std::to_string(themes[i].performance()) + ")";
            constexpr int centeredLabelTolerance = 10;
            const bool left = end.x < graphCenter.x - centeredLabelTolerance;
            const bool right = end.x > graphCenter.x + centeredLabelTolerance;
            const int available = left ? end.x - 32 : right ? boardSize - end.x : 260;
            const auto lines =
                wrapThemeLabel(label, [this](const std::string& line) { return textWidth(line, 1); }, available);
            int labelWidth = textWidth(score, 1);
            for (const auto& line : lines)
                labelWidth = std::max(labelWidth, textWidth(line, 1));
            const int centerX = left    ? end.x - labelGap - labelWidth / 2
                                : right ? end.x + labelGap + labelWidth / 2
                                        : end.x;
            const int height = int(lines.size() + 1) * compactSidebarLineHeight;
            const int y = std::clamp(end.y < 190   ? end.y - height - 8
                                     : end.y > 580 ? end.y + 8
                                                   : end.y - height / 2,
                                     84, 640 - height);
            for (size_t row = 0; row < lines.size(); ++row) {
                text(renderer_, centerX - textWidth(lines[row], 1) / 2, y + int(row) * compactSidebarLineHeight,
                     lines[row], 1, moreLight);
            }
            text(renderer_, centerX - textWidth(score, 1) / 2, y + int(lines.size()) * compactSidebarLineHeight, score,
                 1, moreMuted);
        }
        text(renderer_, 760, 528, "Axis range", 1, moreMuted);
        text(renderer_, 760, 554, std::to_string(low) + " - " + std::to_string(high), 1, moreMuted);
    } else
        text(renderer_, 48, 360, "Try at least three themes to draw the graph.", 2, moreMuted);
}

void View::drawCalendar(const MoreScreen& model) {
    const auto& more = model.state();
    const auto& activity = model.activity();
    if (activity.days.empty()) {
        text(renderer_, 160, 320, "Your first day is the beginning.", 3);
        return;
    }
    text(renderer_, 48, 108, activity.days.front().date + " - " + activity.days.back().date, 2, moreMuted);
    const int weeks = static_cast<int>((activity.days.size() + 6) / 7);
    for (int band = 0; band < (weeks + 12) / 13; ++band) {
        const int x = 100 + (band % 2) * 440, y = 156 + (band / 2) * 244, size = 23, dx = 27, dy = 27;
        drawBox(x - 24, y - 20, 386, 232, {29, 39, 51, 255});
        text(renderer_, x - 30, y + 24, "M", 1, moreMuted);
        text(renderer_, x - 30, y + 24 + 6 * dy, "S", 1, moreMuted);
        for (int week = 0; week < 13 && band * 13 + week < weeks; ++week) {
            const int base = (band * 13 + week) * 7;
            text(renderer_, x + week * dx, y, activity.days[base].month, 1, moreMuted);
            for (int day = 0; day < 7; ++day) {
                const int index = base + day;
                if (index >= static_cast<int>(activity.days.size()))
                    continue;
                const auto& calendarDay = activity.days[index];
                const int events = more.solvedOnly ? calendarDay.solved : calendarDay.count;
                const bool selected = index == more.selectedDay;
                const bool record = calendarDay.streakRecord != StreakRecord::None;
                if (events > 0 || (selected && record)) {
                    const auto color = selected && record ? activityRecordColor : activityColor(events);
                    drawBox(x + week * dx, y + 24 + day * dy, size, size, {color.r, color.g, color.b, 255});
                }
                if (selected || record) {
                    const SDL_Color color =
                        selected ? moreLight
                                 : SDL_Color{activityRecordColor.r, activityRecordColor.g, activityRecordColor.b, 255};
                    const SDL_Rect outline{x + week * dx - 2, y + 24 + day * dy - 2, size + 4, size + 4};
                    drawScaledOutline(renderer_, outline, color);
                }
            }
        }
    }
    if (more.selectedDay >= 0 && more.selectedDay < static_cast<int>(activity.days.size())) {
        const auto& day = activity.days[more.selectedDay];
        constexpr int selectedDayLeft = 48, selectedDayTop = logicalScreenHeight - 92;
        text(renderer_, selectedDayLeft, selectedDayTop, day.date + "  " + day.statisticsLabel(), 2, moreLight);
    }
}

void View::drawRatingTrend(const MoreScreen& model) {
    const auto& points = model.activity().ratingTrend;
    const SDL_Color muted{140, 162, 173, 255}, cyan = ratingGraphColor;
    if (points.empty()) {
        text(renderer_, 144, 320, "Your rating story starts here.", 3);
        text(renderer_, 144, 366, "Complete a puzzle to add your first day.", 2, muted);
        return;
    }
    constexpr int left = 124, right = 900, top = 156, bottom = 510;
    double low = points.front().rating, high = low;
    for (const auto& point : points) {
        low = std::min(low, point.rating);
        high = std::max(high, point.rating);
    }
    // Rounded bounds, with breathing room even for one point or a flat series.
    const double padding = std::max(25.0, (high - low) * 0.15);
    low = std::floor((low - padding) / 50) * 50;
    high = std::ceil((high + padding) / 50) * 50;
    const double tick = std::ceil((high - low) / 100) * 25;
    high = low + 4 * tick;
    const auto first = points.front().day, last = points.back().day;
    auto xAt = [&](const RatingTrendDay& p) {
        return first == last ? (left + right) / 2.0 : left + double(p.day - first) / (last - first) * (right - left);
    };
    auto yAt = [&](double rating) { return bottom - (rating - low) / (high - low) * (bottom - top); };
    auto connected = [](const RatingTrendDay& a, const RatingTrendDay& b) {
        constexpr int maxConnectedGapDays = 7;
        return b.day - a.day <= maxConnectedGapDays;
    };
    if (cachedTrendPoints.size() != points.size() ||
        !std::equal(points.begin(), points.end(), cachedTrendPoints.begin(),
                    [](const RatingTrendDay& a, const RatingTrendDay& b) {
                        return a.date == b.date && a.day == b.day && a.rating == b.rating;
                    })) {
        trendLayer.reset();
        cachedTrendPoints = points;
    }
    auto drawStatic = [&](SDL_Renderer* renderer) {
        SDL_SetRenderDrawColor(renderer, 24, 34, 46, 255);
        SDL_Rect panel{104, 132, 816, 404};
        SDL_RenderFillRect(renderer, &panel);
        for (int row = 0; row <= 4; ++row) {
            const int y = top + (bottom - top) * row / 4;
            SDL_SetRenderDrawColor(renderer, 47, 61, 76, 255);
            SDL_RenderDrawLine(renderer, left, y, right, y);
        }
        // Scan-converted fill avoids geometry APIs newer than our SDL minimum.
        // Fade turquoise into deep blue beneath the line.
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        if (points.size() > 1) {
            std::vector<int> columnTops(right - left + 1, bottom + 1);
            size_t segment = 0;
            for (int x = left; x <= right; ++x) {
                while (segment + 2 < points.size() && x > xAt(points[segment + 1]))
                    ++segment;
                const auto& a = points[segment];
                const auto& b = points[segment + 1];
                if (!connected(a, b))
                    continue;
                const double t = std::clamp((x - xAt(a)) / (xAt(b) - xAt(a)), 0.0, 1.0);
                const double y = yAt(a.rating + (b.rating - a.rating) * t);
                columnTops[x - left] = int(std::ceil(y));
            }
            drawRatingTrendFill(renderer, left, top, bottom, columnTops);
        }
        auto position = [&](const RatingTrendDay& point) {
            return SDL_FPoint{float(xAt(point)), float(yAt(point.rating))};
        };
        std::vector<GraphSegment> segments;
        segments.reserve(points.size());
        for (size_t i = 0; i < points.size(); ++i) {
            const bool joinsNext = i + 1 < points.size() && connected(points[i], points[i + 1]);
            if (joinsNext)
                segments.emplace_back(position(points[i]), position(points[i + 1]));
            else if (i == 0 || !connected(points[i - 1], points[i]))
                segments.emplace_back(position(points[i]), position(points[i]));
        }
        drawRatingTrendStroke(renderer, panel, segments);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    };
    // Reuse the static layer when the selection changes. After an allocation
    // failure, draw directly without retrying on each input.
    if (!trendLayer.draw(renderer_, {48, 132, 872, 436}, drawStatic))
        drawStatic(renderer_);
    // Keep text out of the fixed logical-resolution chart cache: rasterize labels
    // on the real renderer so they stay native-resolution after window resizing.
    for (int row = 0; row <= 4; ++row) {
        const int y = top + (bottom - top) * row / 4;
        text(renderer_, 48, y - 7, std::to_string(std::lround(high - (high - low) * row / 4)), 2, muted);
    }
    text(renderer_, left, 548, points.front().date, 2, muted);
    const auto& end = points.back().date;
    if (points.size() > 1)
        text(renderer_, right - textWidth(end, 2), 548, end, 2, muted);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    const auto& selected = points.at(model.state().selectedTrendDay);
    const int sx = int(std::lround(xAt(selected))), sy = int(std::lround(yAt(selected.rating)));
    SDL_SetRenderDrawColor(renderer_, cyan.r, cyan.g, cyan.b, 100);
    for (int y = top; y < bottom; y += 8)
        SDL_RenderDrawLine(renderer_, sx, y, sx, std::min(y + 3, bottom));
    for (int radius : {11, 6, 3}) {
        const auto c = radius == 11 ? SDL_Color{94, 234, 212, 45} : radius == 6 ? cyan : normalTextColor;
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
        for (int y = -radius; y <= radius; ++y) {
            const int span = int(std::sqrt(radius * radius - y * y));
            SDL_RenderDrawLine(renderer_, sx - span, sy + y, sx + span, sy + y);
        }
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    const int ratingX = 124 + textWidth(selected.date, 3) + 24;
    text(renderer_, 124, 590, selected.date, 3);
    text(renderer_, ratingX, 590, std::to_string(std::lround(selected.rating)) + "  rating", 3, cyan);
    const auto& days = model.activity().days;
    const bool currentDay = !days.empty() && selected.date == days.back().date;
    text(renderer_, ratingX, 630, currentDay ? "Latest rating" : "End-of-day rating", 2, muted);
}

void View::drawNextConfirmation(NextPuzzleDialog choice) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 150);
    const SDL_Rect board{0, 0, boardSize, boardSize};
    SDL_RenderFillRect(renderer_, &board);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    const SDL_Color light{222, 227, 230, 255}, muted{140, 162, 173, 255};
    const SDL_Rect panel{72, 210, 576, 300};
    SDL_SetRenderDrawColor(renderer_, 23, 30, 40, 255);
    SDL_RenderFillRect(renderer_, &panel);
    SDL_SetRenderDrawColor(renderer_, muted.r, muted.g, muted.b, 255);
    SDL_RenderDrawRect(renderer_, &panel);
    text(renderer_, 96, 234, "Next puzzle?", 3, light);
    text(renderer_, 96, 278, "Leaving now counts this attempt as failed.", 2, light);
    text(renderer_, 96, 330,
         handheld ? "Left/Right: choose   A: confirm   B: back" : "Left/Right: choose   Enter: confirm", 2, muted);
    text(renderer_, 96, 356, handheld ? "R: next puzzle" : "N: next puzzle   Backspace: back", 2, muted);
    for (int i = 0; i < 2; ++i) {
        const bool selected = choice == (i ? NextPuzzleDialog::NextPuzzle : NextPuzzleDialog::KeepSolving);
        const auto button = modalButton(panel, 24, 252, 50, i, 2);
        SDL_SetRenderDrawColor(renderer_, selected ? 54 : 29, selected ? 73 : 39, selected ? 88 : 51, 255);
        SDL_RenderFillRect(renderer_, &button);
        const auto color = selected ? light : muted;
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, 255);
        SDL_RenderDrawRect(renderer_, &button);
        uiFont.drawCentered(renderer_, button, i ? "Next puzzle" : "Keep solving", color);
    }
}

void View::drawSolutionConfirmation(SolutionDialog choice, bool attemptPending) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 150);
    const SDL_Rect board{0, 0, boardSize, boardSize};
    SDL_RenderFillRect(renderer_, &board);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    const SDL_Color light{222, 227, 230, 255}, muted{140, 162, 173, 255};
    const SDL_Rect panel{72, 210, 576, 300};
    SDL_SetRenderDrawColor(renderer_, 23, 30, 40, 255);
    SDL_RenderFillRect(renderer_, &panel);
    SDL_SetRenderDrawColor(renderer_, muted.r, muted.g, muted.b, 255);
    SDL_RenderDrawRect(renderer_, &panel);
    text(renderer_, 96, 234, "Hint or solution?", 3, light);
    text(renderer_, 96, 278, "Hint: highlight the piece to move.\nSolution: demonstrate the remaining moves.", 2,
         light);
    if (attemptPending)
        text(renderer_, 96, 334, "Either counts as a failed attempt.", 2, light);
    const int gap = 24, count = static_cast<int>(Game::solutionOptions.size());
    const int width = (528 - (count - 1) * gap) / count;
    for (int i = 0; i < count; ++i) {
        const auto& option = Game::solutionOptions[i];
        const bool selected = choice == option.choice;
        const auto button = modalButton(panel, 24, width, 50, i, count);
        SDL_SetRenderDrawColor(renderer_, selected ? 54 : 29, selected ? 73 : 39, selected ? 88 : 51, 255);
        SDL_RenderFillRect(renderer_, &button);
        const auto color = selected ? light : muted;
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, 255);
        SDL_RenderDrawRect(renderer_, &button);
        uiFont.drawCentered(renderer_, button, option.label, color);
    }
}

void View::drawStreakResult(size_t score, const StreakResultPresentation& result) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 150);
    const SDL_Rect board{0, 0, boardSize, boardSize};
    SDL_RenderFillRect(renderer_, &board);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    const SDL_Color light{222, 227, 230, 255}, muted{140, 162, 173, 255}, green{74, 222, 128, 255};
    const SDL_Rect panel{80, 205, 560, 310};
    SDL_SetRenderDrawColor(renderer_, 23, 30, 40, 255);
    SDL_RenderFillRect(renderer_, &panel);
    SDL_SetRenderDrawColor(renderer_, muted.r, muted.g, muted.b, 255);
    SDL_RenderDrawRect(renderer_, &panel);
    text(renderer_, 110, 230, "Puzzle streak ended!", 3, light);
    const std::string congratulations = result.record == StreakRecord::AllTime ? " (New all-time best!)"
                                        : result.record == StreakRecord::Year  ? " (New 365-day best!)"
                                        : result.record == StreakRecord::Month ? " (New 30-day best!)"
                                        : result.record == StreakRecord::Week  ? " (New 7-day best!)"
                                        : result.record == StreakRecord::Day   ? " (New daily best!)"
                                                                               : "";
    const auto scoreText = "Score: " + std::to_string(score);
    const int scoreScale = textWidth(scoreText + congratulations, 3) <= panel.w - 60 ? 3 : 2;
    text(renderer_, 110, 276, scoreText, scoreScale, light);
    if (!congratulations.empty())
        text(renderer_, 110 + textWidth(scoreText, scoreScale), 276, congratulations, scoreScale, green);
    const auto recordLine =
        streakResultRecords(result.record, result.previousBest, result.bestPeriod, result.standingBest);
    if (!recordLine.empty()) {
        const int scale = textWidth(recordLine, 2) <= panel.w - 60 ? 2 : 1;
        text(renderer_, 110, 318, recordLine, scale, result.record == StreakRecord::None ? light : muted);
    }
    text(renderer_, 110, 366, "Start a new streak?", 2, light);
    const std::array<std::pair<StreakResultChoice, const char*>, 2> choices{
        {{StreakResultChoice::Dismiss, "Stay here"}, {StreakResultChoice::NewStreak, "New streak"}}};
    const int margin = 30, buttonWidth = 190, buttonHeight = 52;
    for (int i = 0; i < 2; ++i) {
        const bool selected = result.choice == choices[i].first;
        const auto button = modalButton(panel, margin, buttonWidth, buttonHeight, i, 2);
        SDL_SetRenderDrawColor(renderer_, selected ? 54 : 29, selected ? 73 : 39, selected ? 88 : 51, 255);
        SDL_RenderFillRect(renderer_, &button);
        const auto color = selected ? light : muted;
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, 255);
        SDL_RenderDrawRect(renderer_, &button);
        uiFont.drawCentered(renderer_, button, choices[i].second, color);
    }
}

void View::draw(const Game& model, const PuzzlePresentation& presentation) {
    preparePieceTextures();
    const auto& game = model.state();
    SDL_SetRenderDrawColor(renderer_, 23, 30, 40, 255);
    SDL_RenderClear(renderer_);
    auto rectFor = [&](int square) {
        const int file = square % boardSquaresPerSide, rank = square / boardSquaresPerSide;
        const int last = boardSquaresPerSide - 1;
        return SDL_Rect{(game.white ? file : last - file) * boardSquareSize,
                        (game.white ? last - rank : rank) * boardSquareSize, boardSquareSize, boardSquareSize};
    };
    auto drawPiece = [&](chess::Piece piece, const SDL_Rect& rect) {
        if (piece != chess::Piece::NONE) {
            const auto pos = names.find(static_cast<std::string>(piece));
            if (pos != std::string::npos)
                SDL_RenderCopy(renderer_, pieces[pos], nullptr, &rect);
        }
    };
    const auto* animation = game.playOn ? game.playOn->animations.current() : game.animations.current();
    const bool heldRejection = game.rejected.waiting() && game.rejected.after.has_value();
    const auto& displayed = model.displayedBoard();
    const auto checkedKing = model.checkHaloSquare();
    const auto& lastMove = game.playOn ? game.playOn->animations.lastMove() : game.animations.lastMove();
    const int lastFrom = chess::Square(lastMove.substr(0, 2)).index();
    const int lastTo = chess::Square(lastMove.substr(2, 2)).index();
    for (int row = 0; row < boardSquaresPerSide; ++row)
        for (int col = 0; col < boardSquaresPerSide; ++col) {
            const bool light = (row + col) % 2 == 0;
            const auto squareColor = light ? boardLightColor : boardDarkColor;
            SDL_SetRenderDrawColor(renderer_, squareColor.r, squareColor.g, squareColor.b, squareColor.a);
            SDL_Rect rect{col * boardSquareSize, row * boardSquareSize, boardSquareSize, boardSquareSize};
            SDL_RenderFillRect(renderer_, &rect);
            const int last = boardSquaresPerSide - 1;
            const int square =
                game.white ? (last - row) * boardSquaresPerSide + col : row * boardSquaresPerSide + last - col;
            if (game.rejected.highlights(square) || square == lastFrom || square == lastTo) {
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
                if (game.playOn || game.rejected.highlights(square))
                    SDL_SetRenderDrawColor(renderer_, errorRed.r, errorRed.g, errorRed.b, errorRed.a);
                else
                    SDL_SetRenderDrawColor(renderer_, lastMoveGreen.r, lastMoveGreen.g, lastMoveGreen.b,
                                           lastMoveGreen.a);
                SDL_RenderFillRect(renderer_, &rect);
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
            }
            const bool hinted = square == game.hintSquare && !model.busy() && !game.choosing;
            if (square == game.selected || hinted) {
                const auto color = game.playOn ? errorRed : square == game.selected ? selectionGreen : hintYellow;
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
                SDL_RenderFillRect(renderer_, &rect);
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
            }
            if (checkedKing == square)
                SDL_RenderCopy(renderer_, checkHalo, nullptr, &rect);
            const bool promotionPreview = game.choosing && (square == game.selected || square == model.atCursor());
            if (!promotionPreview && (!animation || !animation->hides(square)) &&
                (heldRejection || !game.rejected.hides(square)))
                drawPiece(displayed.at(chess::Square(square)), rect);
        }
    auto drawMotion = [&](const std::vector<MovingPiece>& motion, double progress) {
        for (const auto& moving : motion) {
            const auto from = rectFor(moving.from), to = rectFor(moving.to);
            const SDL_Rect rect{int(from.x + (to.x - from.x) * progress), int(from.y + (to.y - from.y) * progress),
                                boardSquareSize, boardSquareSize};
            drawPiece(moving.piece, rect);
        }
    };
    if (animation && animation->moving())
        drawMotion(animation->pieces, animation->progress());
    if (game.rejected.active() && !heldRejection)
        drawMotion(game.rejected.pieces, game.rejected.progress());
    if (game.choosing) {
        const auto rect = rectFor(model.atCursor());
        char piece = Game::promotions[game.promotion];
        if (model.inputBoard().sideToMove() == chess::Color::WHITE)
            piece = char(std::toupper(piece));
        drawPiece(chess::Piece(std::string(1, piece)), rect);
        drawCheckmark(renderer_, promotionBadge, rect);
    }
    if (game.cursorVisible && !model.busy()) {
        auto cursor = rectFor(model.atCursor());
        const auto color = game.playOn ? cursorDarkRed : cursorYellow;
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
        for (int i = 0; i < 4; ++i) {
            SDL_RenderDrawRect(renderer_, &cursor);
            ++cursor.x;
            ++cursor.y;
            cursor.w -= 2;
            cursor.h -= 2;
        }
    }
    if (const auto square = model.successBadgeSquare())
        drawCheckmark(renderer_, successBadge, rectFor(*square));
    if (const auto square = model.mateBadgeSquare())
        drawCheckmark(renderer_, mateBadge, rectFor(*square));
    drawSidebar(model, presentation);
    if (game.solutionDialog != SolutionDialog::Closed)
        drawSolutionConfirmation(game.solutionDialog, presentation.attemptPending);
    if (presentation.nextDialog != NextPuzzleDialog::Closed)
        drawNextConfirmation(presentation.nextDialog);
    if (presentation.streakResult)
        drawStreakResult(presentation.puzzleStreakScore, *presentation.streakResult);
}
} // namespace pocket

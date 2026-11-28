#include "replay.hpp"
#include <algorithm>
#include <cmath>

void assertReplay(const ReplayCommand& command, const ReplayContext& context) {
    const auto& puzzle = context.puzzle;
    const auto& model = puzzle.game();
    const auto& more = context.more;
    const auto& game = model.state();
    const auto& session = game.session;
    std::string actual;
    auto boolean = [](bool value) { return value ? "true" : "false"; };
    if (command.name == "cursor")
        actual = std::string(chess::Square(model.atCursor()));
    else if (command.name == "selected")
        actual = game.selected < 0 ? "none" : std::string(chess::Square(game.selected));
    else if (command.name == "solved")
        actual = boolean(session.solved);
    else if (command.name == "ply")
        actual = std::to_string(session.ply);
    else if (command.name == "puzzle")
        actual = model.puzzle().id;
    else if (command.name == "promotion")
        actual = game.choosing ? std::string(1, pocket::Game::promotions[game.promotion]) : "none";
    else if (command.name == "fen")
        actual = session.board.getFen();
    else if (command.name == "status")
        actual = puzzle.status();
    else if (command.name == "catalog-warning")
        actual = puzzle.catalogWarning().empty() ? "none" : puzzle.catalogWarning();
    else if (command.name == "lastmove")
        actual = game.animations.lastMove();
    else if (command.name == "profile")
        actual = context.handheld ? "handheld" : "desktop";
    else if (command.name == "query-sort") {
        bool querySort = false;
        for (const auto& detail : puzzle.queryPlan())
            querySort = querySort || detail.find("TEMP B-TREE") != std::string::npos;
        actual = boolean(querySort);
    } else if (command.name == "animation")
        actual = game.animations.active() ? "active" : "idle";
    else if (command.name == "opening")
        actual = boolean(game.opening);
    else if (command.name == "display-fen")
        actual = game.animations.board(session.board).getFen();
    else if (command.name == "cursor-visible")
        actual = boolean(game.cursorVisible);
    else if (command.name == "rejected")
        actual = game.rejected.active() ? game.rejected.uci : "none";
    else if (command.name == "rejected-phase")
        actual = !game.rejected.active()     ? "none"
                 : game.rejected.waiting()   ? "waiting"
                 : game.rejected.returning() ? "returning"
                                             : "outbound";
    else if (command.name == "wrong-move-mode")
        actual = pocket::wrongMoveLabel(game.wrongMoveMode);
    else if (command.name == "explanation-presented")
        actual = boolean(game.rejected.explanationPresented);
    else if (command.name == "play-on")
        actual = boolean(game.playOn.has_value());
    else if (command.name == "play-on-fen")
        actual = game.playOn ? game.playOn->board.getFen() : "none";
    else if (command.name == "checkmark") {
        const auto square = model.successBadgeSquare();
        actual = square ? std::string(chess::Square(*square)) : "none";
    } else if (command.name == "solution")
        actual = boolean(game.solutionVisible);
    else if (command.name == "assisted")
        actual = boolean(game.assisted);
    else if (command.name == "attempted")
        actual = boolean(game.attempted);
    else if (command.name == "hint")
        actual = game.hintSquare < 0 ? "none" : std::string(chess::Square(game.hintSquare));
    else if (command.name == "themes-visible")
        actual = boolean(model.themesVisible());
    else if (command.name == "headline")
        actual = model.sidebarHeadline();
    else if (command.name == "solution-confirmation")
        actual = game.solutionDialog == pocket::SolutionDialog::Closed   ? "none"
                 : game.solutionDialog == pocket::SolutionDialog::Cancel ? "cancel"
                 : game.solutionDialog == pocket::SolutionDialog::Hint   ? "hint"
                                                                         : "solution";
    else if (command.name == "successful")
        actual = boolean(model.successfulAttempt());
    else if (command.name == "player-rating")
        actual = puzzle.playerRatingLabel();
    else if (command.name == "streak")
        actual = std::to_string(puzzle.hotStreak());
    else if (command.name == "difficulty")
        actual = pocket::difficultyLabel(puzzle.difficulty());
    else if (command.name == "solution-remaining") {
        for (const auto& move : model.remainingSolution()) {
            if (!actual.empty())
                actual += ' ';
            actual += move;
        }
    } else if (command.name == "drawable" || command.name == "window") {
        int width, height;
        if (command.name == "drawable")
            SDL_GetRendererOutputSize(context.renderer, &width, &height);
        else
            SDL_GetWindowSize(context.window, &width, &height);
        actual = std::to_string(width) + "x" + std::to_string(height);
    } else if (command.name == "next-confirmation") {
        const auto choice = puzzle.nextPuzzleDialog();
        actual = choice == pocket::NextPuzzleDialog::Closed        ? "none"
                 : choice == pocket::NextPuzzleDialog::KeepSolving ? "keep-solving"
                                                                   : "next-puzzle";
    } else if (command.name == "sound-moves")
        actual = puzzle.soundSettings().moves ? "On" : "Off";
    else if (command.name == "sound-solution")
        actual = pocket::solutionSoundLabel(puzzle.soundSettings().solution);
    else if (command.name == "sound-counts")
        actual = std::to_string(context.moveSounds) + " " + std::to_string(context.solutionSounds);
    else if (command.name == "sound-streak-failures")
        actual = std::to_string(context.streakFailureSounds);
    else if (command.name == "engine-eval") {
        const auto& label = context.evaluationLabel;
        const bool explanation = context.explanationVisible && label == context.explanationLabel;
        if (command.value == "explanation" ? !explanation
                                           : (command.value == "none" ? !label.empty() : command.value != label))
            throw std::runtime_error("Engine evaluation replay assertion failed: " + label);
        return;
    } else if (command.name == "selection-mode")
        actual = pocket::selectionModeLabel(puzzle.selectionMode());
    else if (command.name == "rating-trend" || command.name == "trend-day" || command.name == "trend-rating") {
        const int selected = more.state().selectedTrendDay;
        const auto* day = selected < 0 ? nullptr : &more.activity().ratingTrend.at(selected);
        actual = command.name == "rating-trend" ? boolean(more.state().screen == pocket::Screen::Rating)
                 : command.name == "trend-day"  ? (day ? day->date : "none")
                 : day                          ? std::to_string(std::lround(day->rating))
                                                : "none";
    } else if (command.name == "options-puzzles") {
        const auto found = std::find_if(more.rows().begin(), more.rows().end(), [](const pocket::MoreRow& row) {
            return row.item == pocket::MoreItem::Database;
        });
        if (found == more.rows().end())
            throw std::runtime_error("Options puzzle selection row missing");
        actual = found->label;
    } else if (command.name == "screen" || command.name == "calendar-day" || command.name == "calendar-stats" ||
               command.name == "calendar-view" || command.name == "calendar-active") {
        const auto* day = more.selectedDay();
        actual = command.name == "calendar-view"     ? (more.state().solvedOnly ? "solved" : "all")
                 : command.name == "calendar-active" ? boolean(day && day->active(more.state().solvedOnly))
                 : command.name == "calendar-day"    ? (day ? day->date : "none")
                 : command.name == "calendar-stats"
                     ? (day ? std::to_string(day->count) + " " + std::to_string(day->solved) : "none")
                 : more.state().screen == pocket::Screen::Puzzle       ? "puzzle"
                 : more.state().screen == pocket::Screen::More         ? "more"
                 : more.state().screen == pocket::Screen::Calendar     ? "calendar"
                 : more.state().screen == pocket::Screen::Rating       ? "rating"
                 : more.state().screen == pocket::Screen::Database     ? "database"
                 : more.state().screen == pocket::Screen::Themes       ? "themes"
                 : more.state().screen == pocket::Screen::Ratings      ? "ratings"
                 : more.state().screen == pocket::Screen::Sounds       ? "sounds"
                 : more.state().screen == pocket::Screen::Performance  ? "performance"
                 : more.state().screen == pocket::Screen::History      ? "history"
                 : more.state().screen == pocket::Screen::PuzzleDetail ? "puzzle-detail"
                                                                       : "credits";
    } else if (command.name == "history-position") {
        actual = std::to_string(more.state().historySelection) + " " + std::to_string(more.state().historyFirstRow);
    } else if (command.name == "history-id" || command.name == "history-url" || command.name == "history-themes") {
        const auto* attempt = more.selectedAttempt();
        actual = !attempt                        ? "none"
                 : command.name == "history-id"  ? attempt->puzzleId
                 : command.name == "history-url" ? attempt->lichessUrl()
                                                 : attempt->themes;
    } else if (command.name == "performance") {
        const auto& periods = more.performance().periods;
        if (periods.empty())
            actual = "none";
        else {
            const auto& period = periods.at(more.state().performancePeriod);
            actual = std::to_string(period.days) + " " + std::to_string(period.count) + " " +
                     std::to_string(period.themes.size());
        }
    } else if (command.name == "database-counts") {
        const auto& counts = more.databaseStatistics();
        actual = std::to_string(counts.total) + " " + std::to_string(counts.attempted) + " " +
                 std::to_string(counts.availableNearby);
    } else if (command.name == "database-selection-count" || command.name == "rating-selection-count") {
        const auto& counts = more.databaseStatistics();
        actual =
            std::to_string(command.name == "rating-selection-count" ? counts.ratingSelected : counts.themeSelected) +
            " " + std::to_string(counts.total) + " " + std::to_string(counts.total - counts.attempted);
    } else if (command.name == "database-ratings")
        actual =
            std::to_string(more.databaseSelection().minimum) + " " + std::to_string(more.databaseSelection().maximum);
    else if (command.name == "theme-columns")
        actual = std::to_string(more.themeColumns());
    else if (command.name == "database-themes") {
        for (const auto& theme : more.databaseSelection().themes)
            actual += (actual.empty() ? "" : " ") + theme;
        if (actual.empty())
            actual = "all";
    } else
        throw std::runtime_error("Unknown replay assertion: " + command.name);
    if (actual != command.value)
        throw std::runtime_error("Replay line " + std::to_string(command.line) + ": " + command.name + " expected [" +
                                 command.value + "], got [" + actual + "]");
}

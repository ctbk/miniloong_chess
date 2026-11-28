#include "controller.hpp"
#include "options.hpp"
#include "streak_bands.hpp"
#include "more.hpp"
#include <iostream>
#include <type_traits>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <cstdlib>

using namespace pocket;
static_assert(std::is_same_v<decltype(std::declval<Game&>().state()), const GameState&>);
static_assert(std::is_same_v<decltype(std::declval<PuzzleController&>().game()), const Game&>);
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int64_t localTimestamp(int year, int month, int day, int hour = 12, int minute = 0, int second = 0) {
    std::tm date{};
    date.tm_year = year - 1900;
    date.tm_mon = month - 1;
    date.tm_mday = day;
    date.tm_hour = hour;
    date.tm_min = minute;
    date.tm_sec = second;
    date.tm_isdst = -1;
    const auto timestamp = std::mktime(&date);
    check(timestamp != -1, "Build local test timestamp");
    return timestamp;
}
void sql(ProgressStore& history, const char* query) {
    // Fixture mutation is deliberately separate from the runtime's read-only
    // handle. TEMP snapshots and attached-catalog controls belong to the reader.
    std::unique_ptr<Database> writer;
    if (sqlite3_db_readonly(history.handle(), "main") == 1 &&
        std::string(query).rfind("CREATE TEMP", 0) != 0 && std::string(query).rfind("DETACH", 0) != 0)
        writer = std::make_unique<Database>(sqlite3_db_filename(history.handle(), "main"), SQLITE_OPEN_READWRITE);
    char* error = nullptr;
    const int result = sqlite3_exec(writer ? writer->handle() : history.handle(), query, nullptr, nullptr, &error);
    const std::string message = error ? error : "";
    sqlite3_free(error);
    if (result != SQLITE_OK) throw std::runtime_error(message);
}
int count(ProgressStore& history, const char* column) {
    sqlite3_stmt* query = nullptr;
    const std::string text = "SELECT coalesce(sum(" + std::string(column) + "),0) FROM progress";
    check(sqlite3_prepare_v2(history.handle(), text.c_str(), -1, &query, nullptr) == SQLITE_OK, "Prepare counts");
    const int result = sqlite3_step(query);
    const int value = sqlite3_column_int(query, 0);
    sqlite3_finalize(query);
    check(result == SQLITE_ROW, "Read counts");
    return value;
}
int scalar(ProgressStore& history, const char* queryText) {
    sqlite3_stmt* query = nullptr;
    check(sqlite3_prepare_v2(history.handle(), queryText, -1, &query, nullptr) == SQLITE_OK, "Prepare scalar query");
    check(sqlite3_step(query) == SQLITE_ROW, "Read scalar query");
    const int value = sqlite3_column_int(query, 0);
    sqlite3_finalize(query);
    return value;
}
void settle(PuzzleController& controller) {
    for (int i = 0; controller.game().busy() && !controller.streakResultVisible(); ++i) {
        check(i < 200, "Animation did not settle");
        controller.update(Action::None, 16);
    }
}
UpdateResult nextPuzzle(PuzzleController& controller) {
    if (!controller.streaking() && controller.attemptPending())
        settle(controller);
    auto result = controller.update(Action::Next, 0);
    if (controller.nextPuzzleDialog() != NextPuzzleDialog::Closed)
        result = controller.update(Action::Next, 0);
    return result;
}
void reveal(PuzzleController& controller) {
    controller.update(Action::ShowSolution, 0);
    check(controller.game().state().solutionDialog == SolutionDialog::Cancel, "Reveal must ask first");
    controller.update(Action::Right, 0); controller.update(Action::Right, 0); controller.update(Action::Confirm, 0);
}
void requestHint(PuzzleController& controller) {
    controller.update(Action::ShowSolution, 0); controller.update(Action::Right, 0); controller.update(Action::Confirm, 0);
}
void go(PuzzleController& controller, const std::string& square) {
    const auto& state = controller.game().state();
    if (!state.cursorVisible) controller.update(Action::Left, 0);
    const int file = square[0]-'a', rank = square[1]-'1';
    const int x = state.white ? file : 7-file, y = state.white ? 7-rank : rank;
    while (state.x != x) controller.update(state.x < x ? Action::Right : Action::Left, 0);
    while (state.y != y) controller.update(state.y < y ? Action::Down : Action::Up, 0);
}
void move(PuzzleController& controller, const std::string& uci) {
    go(controller, uci.substr(0, 2)); controller.update(Action::Confirm, 0);
    go(controller, uci.substr(2, 2)); controller.update(Action::Confirm, 0);
    settle(controller);
}
void solve(PuzzleController& controller) { move(controller, "a2e6"); move(controller, "f7f8"); }
unsigned solveSoundEvents(PuzzleController& controller) {
    unsigned sounds = 0;
    settle(controller);
    while (!controller.game().state().session.solved) {
        const auto expected = controller.game().puzzle().moves.at(controller.game().state().session.ply);
        go(controller, expected.substr(0,2)); controller.update(Action::Confirm,0);
        go(controller, expected.substr(2,2)); sounds += controller.update(Action::Confirm,0).cleanSolveLanded;
        if (controller.game().state().choosing) sounds += controller.update(Action::Confirm,0).cleanSolveLanded;
        for (int i=0; controller.game().busy(); ++i) {
            check(i<200,"Sound fixture animation settles");
            sounds += controller.update(Action::None,16).cleanSolveLanded;
        }
    }
    return sounds;
}
void solveCurrent(PuzzleController& controller) {
    settle(controller);
    while (!controller.game().state().session.solved) {
        const auto expected = controller.game().puzzle().moves.at(controller.game().state().session.ply);
        move(controller, expected);
        if (controller.game().state().choosing) { controller.update(Action::Confirm, 0); settle(controller); }
    }
}
void failCurrent(PuzzleController& controller) {
    settle(controller);
    const auto expected = controller.game().puzzle().moves.at(controller.game().state().session.ply);
    chess::Movelist legal;
    chess::movegen::legalmoves(legal, controller.game().state().session.board);
    for (const auto& candidate : legal) {
        const auto uci = chess::uci::moveToUci(candidate);
        if (uci != expected) { move(controller, uci); return; }
    }
    throw std::runtime_error("Streak fixture has no legal wrong move");
}
void demonstrate(PuzzleController& controller) {
    settle(controller);
    while (!controller.game().state().session.solved) {
        controller.update(Action::Confirm, 0); settle(controller);
    }
}
struct Fixture {
    std::filesystem::path folder, catalog, history;
    explicit Fixture(const std::string& source) {
        folder = std::filesystem::path(source).parent_path() /
            ("controller-fixture-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        check(std::filesystem::create_directory(folder), "Create unique fixture directory");
        catalog = folder / "catalog.sqlite3"; history = folder / "history.sqlite3";
        // Stream bytes instead of copy_file: some Linux/virtiofs shared mounts
        // reject its optimized copy/metadata operations even for writable files.
        std::ifstream input(source, std::ios::binary);
        std::ofstream output(catalog, std::ios::binary);
        check(bool(input) && bool(output), "Open fixture catalog copy");
        output << input.rdbuf();
        output.close();
        check(!input.bad() && bool(output), "Copy fixture catalog bytes");
    }
    ~Fixture() {
        std::error_code ignored;
        for (const auto& path : {catalog, history, std::filesystem::path(history.string() + "-journal")})
            std::filesystem::remove(path, ignored);
        std::filesystem::remove(folder, ignored);
    }
};

struct EnvironmentValue {
    std::string name;
    std::optional<std::string> previous;
    EnvironmentValue(const char* key, const std::string& value) : name(key) {
        if (const auto* old = std::getenv(key)) previous = old;
        check(setenv(key, value.c_str(), 1) == 0, "Set isolated history environment");
    }
    ~EnvironmentValue() {
        if (previous) setenv(name.c_str(), previous->c_str(), 1);
        else unsetenv(name.c_str());
    }
};

void testRatingPersistence(const std::string& source) {
    Fixture fixture(source);
    const int64_t day = calendarDay(2026, 10, 27), start = 1700000000, gap = 365 * 86400;
    PlayerRating expected;
    {
        ProgressStore history(fixture.history.string());
        history.recordRated("before-reopen", false, 1500, day, true, start);
        history.markSeen("rating-resume", "rating-selection");
        expected = history.playerRating();
        sql(history, "UPDATE player_state SET last_rated_at=NULL");
    }
    {
        ProgressStore history(fixture.history.string());
        const auto reopened = history.playerRating();
        check(reopened.rating == expected.rating && reopened.rd == expected.rd && reopened.volatility == expected.volatility &&
              reopened.calibrating == expected.calibrating && scalar(history, "PRAGMA user_version") == 15 &&
              scalar(history, "SELECT last_rated_at IS NULL FROM player_state") == 1 &&
              scalar(history, "SELECT count(*) FROM activity") == 1 &&
              scalar(history, "SELECT count(*) FROM player_state WHERE puzzle_id='rating-resume' AND selection='rating-selection'") == 1,
              "Reopening preserves rating, events, resume state and an unknown rating timestamp");
        history.recordRated("legacy-first", true, 1600, day, true, start + gap);
        expected = expected.updated(1600, true);
        check(history.playerRating().rating == expected.rating && history.playerRating().rd == expected.rd &&
              scalar(history, "SELECT last_rated_at FROM player_state") == start + gap,
              "First rated update with an unknown timestamp invents no historical aging and establishes a durable baseline");
    }
    {
        ProgressStore history(fixture.history.string());
        history.recordRated("after-restart", false, 1400, day, true, start + 2 * gap);
        expected = expected.updated(1400, false, gap);
        const auto actual = history.playerRating();
        check(actual.rating == expected.rating && actual.rd == expected.rd && actual.volatility == expected.volatility &&
              actual.calibrating == expected.calibrating &&
              scalar(history, "SELECT last_rated_at FROM player_state") == start + 2 * gap,
              "Restart preserves the baseline and applies elapsed aging to the next rated result");
        // A failure after the rating UPDATE must roll back the disk writer too.
        sql(history, "CREATE TRIGGER fail_timed_activity BEFORE INSERT ON activity BEGIN SELECT RAISE(ABORT,'save failed'); END");
        bool failed = false;
        try { history.recordRated("disk-failure", true, 1500, day, true, start + 3 * gap); }
        catch (const std::runtime_error&) { failed = true; }
        check(failed && history.playerRating().rating == expected.rating && history.playerRating().rd == expected.rd &&
              scalar(history, "SELECT last_rated_at FROM player_state") == start + 2 * gap &&
              scalar(history, "SELECT count(*) FROM activity") == 3,
              "Disk transaction failure preserves the previous rating and timestamp");
    }
    for (const char* invalid : {"'not-a-timestamp'", "1.5"}) {
        Database edit(fixture.history.string(), SQLITE_OPEN_READWRITE);
        edit.exec("UPDATE player_state SET last_rated_at=" + std::string(invalid));
        bool rejected = false;
        try { ProgressStore history(fixture.history.string()); } catch (const SchemaError&) { rejected = true; }
        check(rejected, "Malformed stored rating timestamps are fatal rather than silently coerced");
    }
}

void testRatingFinalizationClock(const std::string& source) {
    for (int event = 0; event < 5; ++event) {
        ProgressStore history(":memory:");
        sql(history, "UPDATE player_state SET rd=100,calibrating=0,"
            "last_rated_at=CAST(strftime('%s','now') AS INTEGER)-94608000");
        const auto before = history.playerRating();
        PuzzleStore catalog(history, source);
        PuzzleController controller(history, catalog);
        settle(controller);
        if (event == 0) solve(controller);
        else if (event == 1) move(controller, "a2b3");
        else if (event == 2) requestHint(controller);
        else if (event == 3) reveal(controller);
        else nextPuzzle(controller);
        check(count(history, "attempts") == 1 &&
              scalar(history, "SELECT last_rated_at>=CAST(strftime('%s','now') AS INTEGER)-5 FROM player_state") == 1 &&
              controller.playerRating().rd > before.rd && !controller.playerRating().calibrating &&
              controller.playerRatingLabel().find("calibrating") == std::string::npos,
              "Solve, wrong move, hint, solution and confirmed skip finalize one aged rated result without restarting calibration");
        const auto timestamp = scalar(history, "SELECT last_rated_at FROM player_state");
        controller.finish();
        check(scalar(history, "SELECT last_rated_at FROM player_state") == timestamp,
              "Repeated finalization never consumes inactivity again");
    }
}

int main(int argc, char** argv) {
    try {
        check(argc == 2, "Usage: test-controller CATALOG");
        testRatingPersistence(argv[1]);
        testRatingFinalizationClock(argv[1]);
        for (auto cancel : {Action::Confirm, Action::Cancel, Action::FocusLost, Action::Quit}) {
            ProgressStore history(":memory:"); PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            controller.presented();
            const auto changes = sqlite3_total_changes(history.handle());
            check(controller.game().busy() && !controller.update(Action::Next, 0).redraw &&
                  controller.nextPuzzleDialog() == NextPuzzleDialog::Closed,
                  "Next cannot open a skip confirmation during the opening animation");
            settle(controller);
            check(controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && controller.attemptPending() &&
                  sqlite3_total_changes(history.handle()) == changes,
                  "Ignored Next is not queued and does not fail the visit");
            const auto fen = controller.game().state().session.board.getFen();
            check(controller.update(Action::Next, 0).redraw && controller.nextPuzzleDialog() == NextPuzzleDialog::KeepSolving,
                  "A fresh Next press warns on a settled board, with Keep solving preselected");
            check(!controller.nextVisualDelay(0, 0) && !controller.update(Action::None, 1000).redraw,
                  "Next confirmation stays idle without repaint deadlines");
            for (auto ignored : {Action::More, Action::ShowSolution, Action::Retry, Action::CycleDifficulty,
                                 Action::CyclePracticeMode, Action::PreviousPracticeMode, Action::CycleSelectionMode,
                                 Action::PreviousSelectionMode, Action::CycleReviewHorizon, Action::PreviousReviewHorizon,
                                 Action::CycleWrongMove, Action::PreviousWrongMove, Action::Up, Action::Down, Action::UpRight})
                check(!controller.update(ignored, 0).redraw, "Unrelated actions cannot escape the Next confirmation or write preferences");
            controller.update(cancel, 0); controller.finish();
            check(controller.nextPuzzleDialog() == NextPuzzleDialog::Closed &&
                  controller.game().state().session.board.getFen() == fen && !controller.game().state().attempted &&
                  count(history, "attempts") == 0 && sqlite3_total_changes(history.handle()) == changes,
                  "Keeping, cancelling, losing focus or quitting preserves the clean unfinished visit without writes");
        }
        {
            ProgressStore history(":memory:"); PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller); controller.presented();
            controller.update(Action::ShowSolution, 0);
            controller.update(Action::Next, 1000);
            check(controller.game().state().solutionDialog == SolutionDialog::Cancel &&
                  controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && !controller.streakResultVisible(),
                  "The solution chooser owns Next input instead of opening a controller dialog");
            controller.update(Action::Cancel, 0);
            controller.update(Action::Next, 0);
            check(controller.nextPuzzleDialog() == NextPuzzleDialog::KeepSolving &&
                  controller.game().state().solutionDialog == SolutionDialog::Closed && !controller.streakResultVisible(),
                  "Closing the solution chooser restores the Next confirmation route");
            controller.update(Action::Cancel, 0);
            requestHint(controller);
            check(controller.game().state().solutionDialog == SolutionDialog::Closed &&
                  controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && count(history, "attempts") == 1,
                  "Hint confirmation returns to normal routing through the shared attempt-save path");
            check(controller.update(Action::Retry, 0).navigation == Action::Retry && controller.game().busy(),
                  "Restart stays responsive and starts the opening animation");
            check(controller.update(Action::Next, 0).navigation == Action::Next &&
                  controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && count(history, "attempts") == 1,
                  "An already-failed visit navigates directly even during animation without recording twice");
        }
        for (bool shortcut : {false, true}) {
            ProgressStore history(":memory:"); PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller); controller.presented();
            const auto first = controller.game().puzzle().id;
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            controller.update(Action::Next, 0);
            check(controller.game().state().selected == int(chess::Square("a2").index()) && count(history, "attempts") == 0,
                  "Opening the warning preserves piece selection and does not fail the attempt");
            if (!shortcut) {
                check(!controller.update(Action::Left, 0).redraw && controller.update(Action::Right, 0).redraw &&
                      !controller.update(Action::Right, 0).redraw, "Next choices clamp without wrapping");
            }
            const auto result = controller.update(shortcut ? Action::Next : Action::Confirm, 0);
            check(result.navigation == Action::Next && controller.nextPuzzleDialog() == NextPuzzleDialog::Closed &&
                  controller.game().puzzle().id != first && count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Selected confirmation or a second Next fails exactly once and advances");
        }
        {
            ProgressStore history(":memory:"); PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller);
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "e6"); controller.update(Action::Confirm, 0);
            check(controller.game().busy() && !controller.update(Action::Next, 0).redraw &&
                  controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && !controller.game().state().attempted,
                  "Next cannot interrupt a clean partial solution animation");
            check(solveSoundEvents(controller) == 1, "Ignored Next preserves clean-solve sound eligibility");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET fen='7k/P7/8/8/8/8/8/6K1 b - - 0 1', "
                          "moves='h8h7 a7a8q' WHERE id='00sHx'");
            }
            ProgressStore history(":memory:"); PuzzleStore catalog(history, fixture.catalog.string());
            PuzzleController controller(history, catalog);
            settle(controller); controller.presented();
            go(controller, "a7"); controller.update(Action::Confirm, 0);
            go(controller, "a8"); controller.update(Action::Confirm, 0);
            const auto changes = sqlite3_total_changes(history.handle());
            controller.update(Action::Next, 0); controller.update(Action::None, 1000); controller.update(Action::Cancel, 0);
            check(controller.game().state().choosing && controller.game().state().promotion == 0 &&
                  controller.game().state().selected == int(chess::Square("a7").index()) &&
                  controller.game().atCursor() == int(chess::Square("a8").index()) &&
                  !controller.game().state().attempted && sqlite3_total_changes(history.handle()) == changes,
                  "Cancelling Next preserves promotion preview, selection and clean eligibility without writes");
        }
        for (auto mode : {WrongMoveMode::TakeBack, WrongMoveMode::Explain, WrongMoveMode::PlayOn}) {
            for (bool moves : {false, true}) for (auto solution : {SolutionSound::Off, SolutionSound::StreakOnly, SolutionSound::AnyPuzzle}) {
                ProgressStore history(":memory:");
                history.setWrongMoveMode(mode);
                history.setSoundSettings({moves, solution});
                history.setPracticeMode(PracticeMode::Streak);
                history.startStreak({"00sHx"});
                PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
                settle(controller);
                go(controller, "a2"); controller.update(Action::Confirm, 0);
                go(controller, "b3");
                auto result = controller.update(Action::Confirm, 0);
                check(!controller.streakActive() && !result.streakMistakeLanded,
                      "A wrong move ends the run but does not sound before landing");
                check(!controller.update(Action::None, 219).streakMistakeLanded,
                      "Streak failure waits for the full outward animation");
                result = controller.update(Action::None, 1);
                check(result.streakMistakeLanded && result.movesLanded == 1,
                      "All wrong-move modes emit one streak-failure event at the destination");
                const auto effect = soundEffect(controller.soundSettings(), result.movesLanded, result.cleanSolveLanded,
                                               controller.streaking(), result.streakMistakeLanded);
                check(effect == (solution != SolutionSound::Off ? SoundEffect::StreakFailure :
                                 moves ? SoundEffect::Move : SoundEffect::None),
                      "Streak failure follows the existing solution setting and replaces the move sound");
                for (int i = 0; i < 10; ++i)
                    check(!controller.update(Action::None, 1000).streakMistakeLanded,
                          "Engine waiting, return travel and idle never repeat the failure event");
                if (const auto request = controller.game().explanationPositions()) {
                    EngineFeedback feedback;
                    feedback.decisionFen = request->decisionFen;
                    feedback.solutionMove = request->solutionMove;
                    feedback.wrongMove = request->wrongMove;
                    check(!controller.receiveEngineFeedback(feedback).streakMistakeLanded,
                          "An engine result cannot replay failure audio");
                    controller.presented();
                }
                for (int i = 0; !controller.streakResultVisible() && i < 200; ++i)
                    check(!controller.update(Action::None, 16).streakMistakeLanded,
                          "Feedback reading and the result dialog cannot replay failure audio");
                check(controller.streakResultVisible(), "Failure feedback finishes before restarting the test board");
                controller.update(Action::Cancel, 0);
                controller.update(Action::Retry, 0); settle(controller);
                go(controller, "a2"); controller.update(Action::Confirm, 0);
                go(controller, "b3");
                check(!controller.update(Action::Confirm, 0).streakMistakeLanded &&
                      !controller.update(Action::None, 220).streakMistakeLanded,
                      "Restarting an ended streak cannot sound its failure again");
            }
        }
        for (auto cancel : {Action::Retry, Action::Next, Action::Quit, Action::CyclePracticeMode}) {
            ProgressStore history(":memory:");
            history.setPracticeMode(PracticeMode::Streak); history.startStreak({"00sHx"});
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller);
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "b3"); controller.update(Action::Confirm, 0);
            check(!controller.update(cancel, 0).streakMistakeLanded, "Navigation cancels pending failure audio");
            for (int i = 0; i < 40; ++i)
                check(!controller.update(Action::None, 16).streakMistakeLanded,
                      "A cancelled failure sound cannot leak into the next board or mode");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET fen='7k/P7/8/8/8/8/8/6K1 b - - 0 1', "
                          "moves='h8h7 a7a8q' WHERE id='00sHx'");
            }
            for (auto mode : {WrongMoveMode::TakeBack, WrongMoveMode::Explain, WrongMoveMode::PlayOn}) {
                ProgressStore history(":memory:");
                history.setWrongMoveMode(mode);
                history.setPracticeMode(PracticeMode::Streak); history.startStreak({"00sHx"});
                PuzzleStore catalog(history, fixture.catalog.string()); PuzzleController controller(history, catalog);
                settle(controller);
                go(controller, "a7"); controller.update(Action::Confirm, 0);
                go(controller, "a8");
                check(!controller.update(Action::Confirm, 0).streakMistakeLanded && controller.game().state().choosing,
                      "Promotion preview is silent and does not fail a streak");
                controller.update(Action::Left, 0); // Knight rather than the expected queen.
                const auto result = controller.update(Action::Confirm, 0);
                check(result.streakMistakeLanded && result.movesLanded == 1 && !controller.streakActive(),
                      "Wrong promotion sounds immediately at its already-displayed destination in every feedback mode");
                check(!controller.update(Action::None, 220).streakMistakeLanded,
                      "Promotion rejection never repeats its streak-failure event");
            }
        }
        for (auto mode : {WrongMoveMode::TakeBack, WrongMoveMode::Explain, WrongMoveMode::PlayOn}) {
            ProgressStore history(":memory:"); history.setWrongMoveMode(mode);
            PuzzleFilter filter; filter.adaptive = false; filter.order = PuzzleOrder::Catalog;
            PuzzleStore catalog(history, argv[1], filter); PuzzleController controller(history, catalog);
            settle(controller);
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "b3");
            check(!controller.update(Action::Confirm, 0).streakMistakeLanded &&
                  !controller.update(Action::None, 220).streakMistakeLanded,
                  "Normal puzzle failures never emit the dedicated streak-failure event");
        }
        for (int assistance : {0, 1, 2}) {
            ProgressStore history(":memory:");
            history.setPracticeMode(PracticeMode::Streak); history.startStreak({"00sHx"});
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller);
            if (assistance) {
                controller.update(Action::ShowSolution, 0); controller.update(Action::Right, 0);
                if (assistance == 2) controller.update(Action::Right, 0);
                check(!controller.update(Action::Confirm, 0).streakMistakeLanded,
                      "Assistance ends a streak without mistake audio");
                check(controller.streakResultVisible() && !controller.streakActive() && !history.activeStreak() &&
                      controller.game().state().solutionDialog == SolutionDialog::Closed &&
                      controller.nextPuzzleDialog() == NextPuzzleDialog::Closed && count(history, "attempts") == 1,
                      "Hint/Solution closes Game's chooser and opens exclusive streak results through the shared save path");
                const auto fen = controller.game().displayedBoard().getFen();
                const auto changes = sqlite3_total_changes(history.handle());
                for (auto ignored : {Action::Next, Action::Retry, Action::ShowSolution, Action::More,
                                     Action::CycleDifficulty, Action::CycleSelectionMode, Action::PreviousSelectionMode,
                                     Action::CyclePracticeMode, Action::PreviousPracticeMode, Action::CycleReviewHorizon,
                                     Action::PreviousReviewHorizon, Action::CycleWrongMove, Action::PreviousWrongMove,
                                     Action::Up, Action::Down, Action::UpRight, Action::FocusLost, Action::None})
                    check(!controller.update(ignored, 1000).redraw && controller.streakResultVisible(),
                          "Streak results consume unrelated board, preference and focus actions without redrawing");
                check(controller.game().displayedBoard().getFen() == fen && !controller.nextVisualDelay(0, 0) &&
                      sqlite3_total_changes(history.handle()) == changes,
                      "Streak results pause the board and preserve history/preferences without idle deadlines");
            } else {
                go(controller, "a2"); controller.update(Action::Confirm, 0);
                go(controller, "a3");
                check(!controller.update(Action::Confirm, 0).streakMistakeLanded && controller.streakActive(),
                      "Illegal destinations neither end a streak nor play failure audio");
            }
            for (int i = 0; i < 40; ++i)
                check(!controller.update(Action::None, 16).streakMistakeLanded,
                      "Assistance and illegal inputs never schedule a failure sound");
        }
        for (bool assistance : {false,true}) {
            ProgressStore history(":memory:"); PuzzleStore catalog(history,argv[1]); PuzzleController controller(history,catalog);
            settle(controller);
            if (assistance) requestHint(controller); else move(controller,"a2b3");
            controller.update(Action::Retry,0);
            check(solveSoundEvents(controller) == 0,"Restart cannot enable a solution sound for the same failed/assisted visit");
            controller.update(Action::Next,0);
            check(solveSoundEvents(controller) == 1,"A new clean puzzle visit enables its solution sound");
        }
        {
            ProgressStore history(":memory:");
            history.setPracticeMode(PracticeMode::Streak);
            PuzzleStore catalog(history,argv[1]); PuzzleController controller(history,catalog);
            while (controller.streakActive()) {
                check(solveSoundEvents(controller) == 1,"Each live Puzzle Streak success emits exactly one solution event");
                if (controller.streakActive()) controller.update(Action::None,1000);
            }
            check(controller.streakResultVisible(),"Completed sound fixture has a streak result");
            controller.update(Action::Cancel,0); controller.update(Action::Retry,0);
            check(solveSoundEvents(controller) == 0,"Restarting a completed run's final board cannot celebrate again");
        }
        {
            Fixture fixture(argv[1]);
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string());
                PuzzleController controller(history,catalog);
                controller.presented();
                check(controller.soundSettings() == SoundSettings{}, "Sounds default to moves off, streak solutions only");
                const auto changes = scalar(history, "PRAGMA data_version");
                const SoundSettings sounds{true,SolutionSound::AnyPuzzle};
                controller.setSoundSettings(sounds);
                check(scalar(history, "PRAGMA data_version") == changes+1 && history.soundSettings() == sounds &&
                      count(history,"attempts") == 0, "Sound changes write one preference row, never an attempt");
                controller.setSoundSettings(sounds);
                for (int i=0; i<20; ++i) controller.update(Action::None,16);
                check(scalar(history, "PRAGMA data_version") == changes+1, "Unchanged sounds and clock updates never write preferences");
                controller.update(Action::Retry,0);
                check(controller.soundSettings() == sounds, "Restart retains sound settings");
            }
            PuzzleController reopened(fixture.catalog.string(),fixture.history.string());
            check(reopened.soundSettings() == SoundSettings{true,SolutionSound::AnyPuzzle}, "Sound settings survive relaunch");
        }
        for (const char* invalid : {"difficulty=-1", "difficulty=5", "selection_mode=2", "wrong_move_mode=3",
                                    "minimum_rating=-1", "maximum_rating=4001", "minimum_rating=3000,maximum_rating=2000",
                                    "practice_mode=3", "review_horizon=6", "move_sounds=2", "solution_sound=3",
                                    "move_sounds=0.5"}) {
            ProgressStore history(":memory:");
            const auto update = std::string("UPDATE preferences SET ") + invalid;
            check(sqlite3_exec(history.handle(), update.c_str(), nullptr, nullptr, nullptr) == SQLITE_CONSTRAINT,
                  "SQLite rejects invalid preference ranges without constructor validation");
            check(history.difficulty() == Difficulty::Normal && history.soundSettings() == SoundSettings{},
                  "Rejected preference writes leave the cache unchanged");
        }
        for (const char* damage : {"UPDATE preferences SET solution_sound=1.5",
                                   "UPDATE preferences SET minimum_rating=0.5",
                                   "UPDATE preferences SET maximum_rating=3999.5",
                                   "UPDATE preferences SET review_horizon=0.5", "DELETE FROM preferences"}) {
            Fixture fixture(argv[1]);
            {
                ProgressStore history(fixture.history.string());
                sql(history, damage);
            }
            bool rejected = false;
            try { ProgressStore history(fixture.history.string()); } catch (const SchemaError&) { rejected = true; }
            check(rejected, "Missing preferences and fractional INTEGER values remain fatal on load");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history,argv[1]);
            PuzzleController controller(history,catalog);
            controller.presented();
            sql(history,"CREATE TRIGGER fail_sound BEFORE UPDATE ON preferences BEGIN SELECT RAISE(ABORT,'sound write failed'); END");
            controller.setSoundSettings({true,SolutionSound::Off});
            check(!controller.historyWarning().empty() && controller.soundSettings() == SoundSettings{true,SolutionSound::Off},
                  "Preference failure warns but still applies the session sound setting");
            controller.setSoundSettings({false,SolutionSound::AnyPuzzle});
            check(controller.soundSettings().solution == SolutionSound::AnyPuzzle,"Sound preference changes remain usable after history failure");
        }
        for (bool playOn : {false, true}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            controller.presented(); settle(controller);
            const auto changes = sqlite3_total_changes(history.handle());
            controller.update(Action::CycleWrongMove, 0);
            if (playOn) controller.update(Action::CycleWrongMove, 0);
            check(sqlite3_total_changes(history.handle()) == changes + (playOn ? 2 : 1) && count(history, "attempts") == 0,
                  "Wrong-move setting writes one preference change without recording an attempt");
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "b3"); controller.update(Action::Confirm, 0);
            const auto rating = history.playerRating();
            check(count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Explained wrong move records its ordinary single failed attempt before analysis");
            int writes = 0;
            sqlite3_set_authorizer(history.handle(), [](void* value, int action, const char*, const char*, const char*, const char*) {
                if (action == SQLITE_INSERT || action == SQLITE_UPDATE || action == SQLITE_DELETE || action == SQLITE_TRANSACTION) {
                    ++*static_cast<int*>(value); return SQLITE_DENY;
                }
                return SQLITE_OK;
            }, &writes);
            controller.update(Action::None, 220);
            controller.receiveEngineFeedback(buildEngineFeedback(controller.game().state().session.board.getFen(), "a2e6", "a2b3",
                {EngineEvaluation{true, 1, true}, {"d7d8", "f7f8"}},
                {EngineEvaluation{false, 0, false}, {"d7d8"}}));
            if (playOn) check(controller.game().opponentPosition().has_value(),
                              "Stockfish can reply immediately after assessment, without a reading pause");
            else { controller.presented(); controller.update(Action::None, 1500); }
            if (playOn) {
                check(controller.game().state().playOn.has_value(), "Controller enters isolated play-on mode");
                for (int turn = 0; turn < 3; ++turn) {
                    const auto fen = controller.game().opponentPosition();
                    chess::Movelist replies; chess::movegen::legalmoves(replies, controller.game().inputBoard());
                    controller.receiveOpponentMove(*fen, chess::uci::moveToUci(replies.front()));
                    settle(controller);
                    if (turn == 2) break;
                    chess::Movelist moves; chess::movegen::legalmoves(moves, controller.game().inputBoard());
                    const auto move = chess::uci::moveToUci(moves.front());
                    go(controller, move.substr(0, 2)); controller.update(Action::Confirm, 0);
                    go(controller, move.substr(2, 2)); controller.update(Action::Confirm, 0);
                    controller.update(Action::None, 220);
                }
            } else {
                settle(controller);
            }
            controller.finish();
            check(writes == 0 && controller.historyWarning().empty() && !controller.game().busy() &&
                  controller.game().state().mistaken && !controller.game().state().assisted,
                    "Explanation and Stockfish play-on perform no extra writes or assistance changes");
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            check(history.playerRating().rating == rating.rating && history.playerRating().rd == rating.rd &&
                  count(history, "attempts") == 1, "Explanation cannot rate or finalize the failed visit twice");
        }
        for (const auto mode : {WrongMoveMode::Explain, WrongMoveMode::PlayOn}) {
            ProgressStore history(":memory:");
            history.setPracticeMode(PracticeMode::Streak);
            history.setWrongMoveMode(mode);
            history.startStreak({"00sHx"});
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller);
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "b3"); controller.update(Action::Confirm, 0);
            check(controller.deferStreakEvaluation(), "Streak evaluation is deferred at submission");
            controller.update(Action::None, 220);
            check(controller.streakResultVisible() && !controller.game().state().engineFeedback &&
                  !controller.nextVisualDelay(0, 0), "Failure modal opens before evaluation and waits without polling");
            controller.update(Action::None, 10000);
            check(controller.game().explanationPositions().has_value(), "Modal preserves deferred comparison");
            controller.update(Action::Cancel, 0);
            check(!controller.deferStreakEvaluation() && controller.game().explanationPositions(),
                  "Stay here allows the pending comparison in both evaluation modes");
        }
        for (bool feedbackFirst : {false, true}) {
            for (const auto exit : {Action::Cancel, Action::Confirm, Action::Next}) {
                ProgressStore history(":memory:");
                PuzzleStore catalog(history, argv[1]);
                history.startStreak({"00sHx"});
                history.setPracticeMode(PracticeMode::Streak);
                history.setWrongMoveMode(WrongMoveMode::PlayOn);
                PuzzleController controller(history, catalog);
                settle(controller);
                const auto original = controller.game().state().session.board.getFen();
                const auto ply = controller.game().state().session.ply;
                go(controller, "a2"); controller.update(Action::Confirm, 0);
                go(controller, "b3"); controller.update(Action::Confirm, 0);
                check(!controller.streakResultVisible() && !controller.streakActive(),
                       "Streak ends immediately but results wait for the wrong move to land");
                const auto feedback = buildEngineFeedback(original, "a2e6", "a2b3",
                    {EngineEvaluation{false, 100, false}, {"d7d8"}},
                    {EngineEvaluation{false, 0, false}, {"d7d8"}});
                if (feedbackFirst) controller.receiveEngineFeedback(feedback);
                check(controller.deferStreakEvaluation() && !controller.streakResultVisible() &&
                      !controller.game().opponentPosition(),
                       "Evaluation is deferred throughout outward travel");
                controller.update(Action::None, 220);
                check(controller.streakResultVisible() && controller.game().state().playOn->suspended &&
                       !controller.game().opponentPosition() &&
                       controller.game().state().playOn->assessing == !feedbackFirst &&
                      !controller.game().state().playOn->animations.active() &&
                      !controller.nextVisualDelay(0, 0),
                       "Results suspend the landed play-on board without requiring evaluation");
                const auto wrong = controller.game().inputBoard().getFen();
                const auto events = scalar(history, "SELECT count(*) FROM activity");
                controller.update(Action::None, 5000);
                check(!controller.receiveOpponentMove(wrong, "d7d8").redraw &&
                      controller.game().inputBoard().getFen() == wrong &&
                      controller.game().state().session.board.getFen() == original &&
                      controller.game().state().session.ply == ply,
                      "Modal time and an unsolicited engine reply cannot advance either board");
                if (exit == Action::Next) {
                    controller.update(Action::Right, 0);
                    controller.update(Action::Confirm, 0);
                    check(controller.streakActive() && !controller.game().state().playOn &&
                          !controller.streakResultVisible(),
                          "New streak discards the suspended play-on board");
                } else {
                    controller.update(exit, 0);
                    check(!controller.deferStreakEvaluation(), "Dismissal releases deferred evaluation");
                    if (!feedbackFirst) controller.receiveEngineFeedback(feedback);
                    check(!controller.streakResultVisible() && !controller.game().state().playOn->suspended &&
                           controller.game().opponentPosition() == std::optional<std::string>(wrong) &&
                           controller.game().state().engineFeedback->text == feedback.text,
                          "Stay here and Cancel resume the opponent turn with the original evaluation");
                    check(controller.receiveOpponentMove(wrong, "d7d8").redraw,
                          "The resumed opponent turn accepts its engine reply");
                    settle(controller);
                    check(!controller.game().busy() && !controller.game().opponentPosition() &&
                          controller.game().inputBoard().getFen() != wrong,
                          "The opponent reply lands and gives control back to the player");
                }
                check(scalar(history, "SELECT count(*) FROM activity") == events &&
                      count(history, "attempts") == 1,
                      "Suspending, resuming or discarding play-on never records another attempt");
            }
        }
        for (bool fullSolution : {false, true}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            controller.presented(); settle(controller);
            const auto fen = controller.game().state().session.board.getFen();
            controller.update(Action::ShowSolution, 0); controller.update(Action::Right, 0);
            check(!controller.game().state().attempted && count(history, "attempts") == 0,
                  "Selecting Hint is still harmless until confirmation");
            controller.update(Action::Confirm, 0);
            const auto rating = history.playerRating();
            check(controller.game().state().hintSquare == chess::Square("a2").index() &&
                  controller.game().state().session.board.getFen() == fen && count(history, "attempts") == 1 &&
                  count(history, "successes") == 0 && rating.rating < 1500 && history.hotStreak().length == 0,
                  "Hint records one rated failure without moving the piece or extending streak");
            int writes = 0;
            sqlite3_set_authorizer(history.handle(), [](void* value, int action, const char*, const char*, const char*, const char*) {
                if (action == SQLITE_INSERT || action == SQLITE_UPDATE || action == SQLITE_DELETE || action == SQLITE_TRANSACTION) {
                    ++*static_cast<int*>(value); return SQLITE_DENY;
                }
                return SQLITE_OK;
            }, &writes);
            requestHint(controller);
            if (fullSolution) { reveal(controller); demonstrate(controller); }
            else { move(controller, "a2e6"); requestHint(controller); move(controller, "f7f8"); }
            controller.finish();
            check(writes == 0 && controller.historyWarning().empty() && controller.game().state().session.solved &&
                  !controller.game().successfulAttempt() && controller.game().state().hintSquare == -1,
                  "Repeated hints, later hints, full reveal or manual completion never finalize a second attempt");
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            check(history.playerRating().rating == rating.rating && history.playerRating().rd == rating.rd &&
                  count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Hinted visits retain their single original failed rating snapshot");
            controller.update(Action::Retry, 0); settle(controller);
            check(controller.game().state().hintSquare == -1 && !controller.game().state().assisted, "Retry clears hint presentation");
        }
        for (auto cancel : {Action::Cancel, Action::Confirm, Action::FocusLost}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            controller.presented(); settle(controller); move(controller, "a2e6");
            const auto fen = controller.game().state().session.board.getFen();
            const auto rating = history.playerRating();
            const auto changes = sqlite3_total_changes(history.handle());
            int sqlCalls = 0;
            sqlite3_set_authorizer(history.handle(), [](void* value, int action, const char*, const char*, const char*, const char*) {
                if (action == SQLITE_SELECT || action == SQLITE_INSERT || action == SQLITE_UPDATE ||
                    action == SQLITE_DELETE || action == SQLITE_TRANSACTION) {
                    ++*static_cast<int*>(value); return SQLITE_DENY;
                }
                return SQLITE_OK;
            }, &sqlCalls);
            controller.update(Action::ShowSolution, 0);
            for (auto ignored : {Action::ShowSolution, Action::UpRight, Action::Next, Action::Retry,
                                 Action::More, Action::CycleDifficulty, Action::CycleSelectionMode, Action::PreviousSelectionMode,
                                 Action::CyclePracticeMode, Action::PreviousPracticeMode, Action::CycleReviewHorizon,
                                 Action::PreviousReviewHorizon, Action::CycleWrongMove, Action::PreviousWrongMove})
                controller.update(ignored, 0);
            controller.update(Action::Right, 0); controller.update(Action::Left, 0);
            if (cancel != Action::Confirm) { controller.update(Action::Right, 0); controller.update(Action::Right, 0); }
            controller.update(cancel, 0); controller.finish();
            check(sqlCalls == 0 && sqlite3_total_changes(history.handle()) == changes &&
                  controller.historyWarning().empty() && controller.difficulty() == Difficulty::Normal &&
                  controller.selectionMode() == SelectionMode::AutoAdjust &&
                  controller.game().state().wrongMoveMode == WrongMoveMode::TakeBack &&
                  controller.game().state().solutionDialog == SolutionDialog::Closed &&
                  controller.game().state().session.board.getFen() == fen,
                  "Opening/browsing/canceling confirmation cannot query/write history, change preferences or navigate");
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            check(count(history, "attempts") == 0 && history.playerRating().rating == rating.rating &&
                  history.playerRating().rd == rating.rd, "Canceled confirmation leaves rating and eligibility intact");
            if (cancel == Action::Cancel) {
                move(controller, "f7f8");
                check(controller.game().successfulAttempt() && count(history, "successes") == 1,
                      "Canceling reveal still allows a clean rated success");
            } else {
                reveal(controller); settle(controller); controller.finish();
                check(controller.game().state().assisted && count(history, "attempts") == 1 && count(history, "successes") == 0 &&
                      history.playerRating().rating < rating.rating,
                      "Confirmed reveal records exactly one failed rated attempt, even on last missing move");
            }
        }
        {
            Fixture fixture(argv[1]);
            for (const auto expected : {WrongMoveMode::TakeBack, WrongMoveMode::Explain, WrongMoveMode::PlayOn}) {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
                check(controller.game().state().wrongMoveMode == expected,
                      "Every wrong-move mode survives relaunch");
                controller.update(Action::CycleWrongMove, 0);
                check(controller.historyWarning().empty(), "Wrong-move preference saves immediately");
            }
            ProgressStore history(fixture.history.string());
            check(history.wrongMoveMode() == WrongMoveMode::TakeBack && count(history, "attempts") == 0,
                  "Wrong-move mode wraps durably without recording attempts");
            const auto changes = sqlite3_total_changes(history.handle());
            history.setWrongMoveMode(WrongMoveMode::TakeBack);
            check(sqlite3_total_changes(history.handle()) == changes,
                  "Unchanged wrong-move preference is not written again");
        }
        {
            Fixture fixture(argv[1]);
            std::string active;
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
                controller.presented();
                active = controller.game().puzzle().id;
                check(controller.selectionMode() == SelectionMode::AutoAdjust, "Auto Adjust is the default");
                controller.update(Action::PreviousSelectionMode, 0);
                check(controller.selectionMode() == SelectionMode::Random, "Left wraps normal to Random");
                for (const auto difficulty : {Difficulty::Easiest, Difficulty::Easy, Difficulty::VeryHard,
                                              Difficulty::Hard, Difficulty::Normal}) {
                    controller.update(Action::PreviousSelectionMode, 0);
                    check(controller.selectionMode() == SelectionMode::AutoAdjust && controller.difficulty() == difficulty,
                          "Left traverses every selection choice in reverse");
                }
                for (int i = 0; i < 3; ++i) {
                    const auto before = controller.game().state().wrongMoveMode;
                    controller.update(Action::PreviousWrongMove, 0);
                    check(controller.game().state().wrongMoveMode != before, "Left changes wrong-move preference");
                    controller.update(Action::CycleWrongMove, 0);
                    check(controller.game().state().wrongMoveMode == before, "Right reverses Left for wrong-move preference");
                    controller.update(Action::CycleWrongMove, 0);
                }
                const auto result = controller.update(Action::CycleSelectionMode, 0);
                check(result.redraw && controller.difficulty() == Difficulty::Hard &&
                      controller.selectionMode() == SelectionMode::AutoAdjust,
                      "First choice changes to Adjust (hard)");
                for (const auto difficulty : {Difficulty::VeryHard, Difficulty::Easy, Difficulty::Easiest}) {
                    controller.update(Action::CycleSelectionMode, 0);
                    check(controller.difficulty() == difficulty && controller.selectionMode() == SelectionMode::AutoAdjust,
                          "Adjust choices follow hard, harder, easy, easier");
                }
                controller.update(Action::CycleSelectionMode, 0);
                check(result.redraw && controller.selectionMode() == SelectionMode::Random &&
                      controller.game().puzzle().id == active && !controller.game().state().attempted,
                      "Changing mode preserves current puzzle and clean visit, including during opening");
                controller.update(Action::CycleDifficulty, 0);
                check(controller.difficulty() == Difficulty::Easiest, "Random disables difficulty shortcut");
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
                check(controller.selectionMode() == SelectionMode::Random && controller.game().puzzle().id == active,
                      "Random mode and active clean puzzle survive relaunch");
                nextPuzzle(controller);
                check(controller.game().puzzle().id != active && controller.selectionMode() == SelectionMode::Random,
                      "Next uses Random without changing mode");
                controller.update(Action::CycleSelectionMode, 0);
                check(controller.difficulty() == Difficulty::Normal && controller.selectionMode() == SelectionMode::AutoAdjust,
                      "Random wraps to Adjust (normal)");
                controller.update(Action::CycleDifficulty, 0);
                check(controller.difficulty() == Difficulty::Hard, "Auto Adjust re-enables saved difficulty");
            }
            ProgressStore history(fixture.history.string());
            const auto changes = sqlite3_total_changes(history.handle());
            history.setSelectionMode(SelectionMode::AutoAdjust);
            check(sqlite3_total_changes(history.handle()) == changes && history.difficulty() == Difficulty::Hard,
                  "Unchanged mode is not written and difficulty persists independently");
        }
        {
            ProgressStore history(":memory:");
            PuzzleFilter filter; filter.adaptive = true;
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            check(controller.game().puzzleRatingVisible(), "Adjust draw immediately shows puzzle rating");
            for (int i=0;i<5;++i) controller.update(Action::CycleSelectionMode,0);
            check(controller.selectionMode() == SelectionMode::Random && controller.game().puzzleRatingVisible(),
                  "Switching to Random does not hide an existing Adjust puzzle rating");
            settle(controller);
            nextPuzzle(controller);
            check(controller.game().state().pickedRandom && !controller.game().puzzleRatingVisible(),
                  "Next random draw captures hidden-rating policy");
            controller.update(Action::CycleSelectionMode,0);
            check(controller.selectionMode() == SelectionMode::AutoAdjust && !controller.game().puzzleRatingVisible(),
                  "Switching back to Adjust does not reveal an existing random puzzle");
            controller.update(Action::Retry,0);
            check(controller.game().state().pickedRandom && !controller.game().puzzleRatingVisible(),
                  "Restart retains draw-time policy despite selection preference changes");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            const auto fen = controller.game().state().session.board.getFen();
            const auto changes = sqlite3_total_changes(history.handle());
            // Cycling needs one preference write, but no reads or attempt writes.
            sqlite3_set_authorizer(history.handle(), [](void*, int action, const char* table, const char*, const char*, const char*) {
                return action == SQLITE_SELECT || action == SQLITE_INSERT ||
                    (action == SQLITE_UPDATE && (!table || std::string(table) != "preferences")) ? SQLITE_DENY : SQLITE_OK;
            }, nullptr);
            check(controller.difficulty() == Difficulty::Normal, "Default difficulty is Normal");
            for (const auto expected : {Difficulty::Hard, Difficulty::VeryHard, Difficulty::Easiest, Difficulty::Easy, Difficulty::Normal}) {
                const auto result = controller.update(Action::CycleDifficulty, 0);
                check(result.redraw && result.navigation == Action::None && controller.difficulty() == expected,
                      "Difficulty cycles in order and redraws even during the opening animation");
                check(controller.game().state().session.board.getFen() == fen &&
                      !controller.game().state().attempted && controller.game().busy() && controller.historyWarning().empty(),
                      "Cycling must not replace, attempt, or otherwise alter current puzzle");
            }
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            check(sqlite3_total_changes(history.handle()) == changes + 5 && count(history, "attempts") == 0,
                  "Difficulty cycling writes only one preference row per change, not attempts");
            settle(controller); reveal(controller);
            controller.update(Action::CycleDifficulty, 0);
            check(controller.difficulty() == Difficulty::Hard && controller.game().state().assisted,
                  "Difficulty also cycles during demonstrations");
            controller.update(Action::Retry, 0);
            check(controller.difficulty() == Difficulty::Hard, "Restart preserves chosen session difficulty");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            sql(history, "PRAGMA query_only=ON");
            controller.update(Action::CycleWrongMove, 0);
            check(controller.game().state().wrongMoveMode == WrongMoveMode::Explain &&
                  history.wrongMoveMode() == WrongMoveMode::TakeBack && controller.historyWarning() == "History not saved",
                  "Wrong-move preference failure warns but keeps the selected gameplay behavior");
            sql(history, "PRAGMA query_only=OFF");
            controller.update(Action::CycleWrongMove, 0);
            check(controller.game().state().wrongMoveMode == WrongMoveMode::PlayOn &&
                  history.wrongMoveMode() == WrongMoveMode::TakeBack,
                  "Failed wrong-move preference write disables further writes for the session");
        }
        {
            Fixture fixture(argv[1]);
            std::string active;
            auto expected = Difficulty::Normal;
            for (int mode = 0; mode < 5; ++mode) {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
                check(controller.difficulty() == expected, "Every mode must survive relaunch");
                if (active.empty()) active = controller.game().puzzle().id;
                check(controller.game().puzzle().id == active, "Loading difficulty must not reroll shown unattempted puzzle");
                controller.presented();
                controller.update(Action::CycleDifficulty, 0);
                expected = nextDifficulty(expected);
                check(controller.historyWarning().empty(), "Difficulty preference must save successfully");
                // No finish(): preference must be durable at the action, not exit.
            }
            ProgressStore history(fixture.history.string());
            check(history.difficulty() == expected && count(history, "attempts") == 0,
                  "Saving difficulty must not record an attempt");
            const auto changes = sqlite3_total_changes(history.handle());
            history.setDifficulty(expected);
            check(sqlite3_total_changes(history.handle()) == changes, "Unchanged preference must not write again");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            sql(history, "PRAGMA query_only=ON");
            controller.update(Action::CycleDifficulty, 0);
            check(controller.difficulty() == Difficulty::Hard && history.difficulty() == Difficulty::Normal &&
                  controller.historyWarning() == "History not saved", "Preference failure warns but keeps gameplay selection usable");
            sql(history, "PRAGMA query_only=OFF");
            controller.update(Action::CycleDifficulty, 0);
            check(controller.difficulty() == Difficulty::VeryHard && history.difficulty() == Difficulty::Normal,
                  "Failed preference write disables further writes for the session");
        }
        {
            Fixture fixture(argv[1]);
            double rating;
            {
                ProgressStore history(fixture.history.string());
                history.recordRated("preference-seed", true, 1500);
                rating = history.playerRating().rating;
            }
            {
                ProgressStore history(fixture.history.string());
                check(history.difficulty() == Difficulty::Normal && history.playerRating().rating == rating &&
                      history.hotStreak().length == 1 && count(history, "attempts") == 1,
                      "Reopen preserves default preference, rating, streak, and history");
                sql(history, "UPDATE preferences SET difficulty=1.5");
            }
            bool fatal = false;
            try { ProgressStore malformed(fixture.history.string()); }
            catch (const SchemaError&) { fatal = true; }
            check(fatal, "Malformed preference must not silently reset history");
        }
        {
            Fixture fixture(argv[1]);
            {
                ProgressStore history(fixture.history.string());
                sql(history, "UPDATE preferences SET wrong_move_mode=1.5");
            }
            bool fatal = false;
            try { ProgressStore malformed(fixture.history.string()); }
            catch (const SchemaError&) { fatal = true; }
            check(fatal, "Malformed wrong-move preference must not silently reset history");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                for (int index = 0; index < 60; ++index) {
                    const int rating = 900 + index * 20;
                    edit.exec("INSERT INTO puzzles(id,fen,moves,rating,themes,random_order,streak_band) SELECT 'mode-" + std::to_string(index) +
                        "',fen,moves," + std::to_string(rating) + ",themes,random_order," + std::to_string(streakBand(rating)) +
                        " FROM puzzles WHERE puzzle_key=1");
                }
            }
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, fixture.catalog.string(), AppOptions().filter);
            history.setDifficulty(Difficulty::VeryHard);
            PuzzleController controller(history, catalog);
            check(controller.difficulty() == Difficulty::VeryHard, "Saved difficulty must load before first adaptive draw");
            for (int mode = 0; mode < 5; ++mode) {
                const double target = controller.playerRating().targetRating(controller.difficulty());
                const double selectedDistance = std::abs(std::stod(controller.game().puzzle().rating) - target);
                sqlite3_stmt* rows = nullptr;
                check(sqlite3_prepare_v2(history.handle(), "SELECT p.rating FROM catalog.puzzles p WHERE NOT EXISTS "
                    "(SELECT 1 FROM progress s WHERE s.puzzle_id=p.id AND s.attempts>0)", -1, &rows, nullptr) == SQLITE_OK,
                    "Read small regression fixture's eligible ratings");
                int closer = 0;
                while (sqlite3_step(rows) == SQLITE_ROW)
                    if (std::abs(sqlite3_column_double(rows, 0) - target) < selectedDistance - 0.000001) ++closer;
                sqlite3_finalize(rows);
                check(closer < 15, "Production controller must use selected difficulty for the nearest-15 pool");
                controller.update(Action::CycleDifficulty, 0);
                const auto expected = controller.difficulty();
                nextPuzzle(controller);
                check(controller.difficulty() == expected, "Next preserves chosen difficulty");
            }
        }
        for (bool previouslySolved : {false, true}) for (bool activeStreak : {false, true}) {
            const auto today = calendarDay(2026, 10, 26);
            ProgressStore history(":memory:", [] { return localTimestamp(2026, 10, 26); });
            PuzzleStore catalog(history, argv[1]);
            const auto puzzle = catalog.next()->puzzle;
            history.recordRated(puzzle.id, previouslySolved, std::stod(puzzle.rating), today-3);
            if (activeStreak) history.recordRated("streak-seed", true, 1500, today-1);
            const auto rating = history.playerRating().rating;
            const auto lastSolvedDay = history.hotStreak().lastSolvedDay;
            PuzzleController controller(history, catalog);
            sql(history, "CREATE TRIGGER no_retry_streak_write BEFORE UPDATE OF last_solved_day,length ON player_state "
                         "BEGIN SELECT RAISE(ABORT,'retry must not update streak'); END");
            settle(controller); solve(controller);
            check(controller.hotStreak() == (activeStreak ? 1 : 0) && !controller.streakSolvedToday() &&
                  history.hotStreak().lastSolvedDay == lastSolvedDay && history.playerRating().rating == rating &&
                  controller.historyWarning().empty(),
                  "Clean retries of previously failed or solved puzzles cannot start/extend/color streaks or update rating");
        }
        // Change the clock immediately before the outcome action: no timer,
        // intervening frame, or navigation may be needed to notice midnight.
        for (int gap : {1, 2}) for (const std::string outcome : {"success", "wrong", "assisted", "skip"}) {
            auto timestamp = localTimestamp(2026, 12, 31, 23, 59, 59);
            const auto previousDay = calendarDay(2026, 12, 31);
            ProgressStore history(":memory:", [&] { return timestamp; });
            history.recordRated("streak-seed", true, 1500);
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            settle(controller);
            check(controller.hotStreak() == 1, "Existing streak must be visible before midnight");
            if (outcome == "success") move(controller, "a2e6");
            if (outcome == "success" || outcome == "wrong") {
                go(controller, outcome == "success" ? "f7" : "a2");
                controller.update(Action::Confirm, 0);
                go(controller, outcome == "success" ? "f8" : "b3");
            }
            timestamp = localTimestamp(2027, 1, gap, 0);
            const auto today = calendarDay(2027, 1, gap);
            const auto action = outcome == "assisted" ? Action::ShowSolution :
                outcome == "skip" ? Action::Next : Action::Confirm;
            const auto result = action == Action::Next ? nextPuzzle(controller) : controller.update(action, 0);
            if (action == Action::ShowSolution) {
                controller.update(Action::Right, 0); controller.update(Action::Right, 0); controller.update(Action::Confirm, 0);
            }
            const auto expected = outcome == "success" ? (gap == 1 ? 2 : 1) : (gap == 1 ? 1 : 0);
            check(result.redraw && controller.hotStreak() == expected,
                  "Outcome must use its own local date, preserving grace or expiring a missed day");
            check(history.hotStreak().lastSolvedDay == (outcome == "success" ? today : previousDay),
                  "Only a clean success may advance the stored streak date");
            check(controller.historyWarning().empty(), "Outcome date refresh must not disable history");
            check(scalar(history, ("SELECT count(*) FROM activity a JOIN progress p USING(puzzle_id) "
                    "JOIN player_state s ON s.id=1 WHERE a.puzzle_id<>'streak-seed' AND a.local_day=" +
                    std::to_string(today) + " AND a.attempted_at=" + std::to_string(timestamp) +
                    " AND a.attempted_at=p.last_attempt AND a.attempted_at=s.last_rated_at").c_str()) == 1,
                  "Activity date, attempt summary and rating use the same post-midnight instant");
        }
        {
            int dayOfMonth = 26;
            ProgressStore history(":memory:", [&] { return localTimestamp(2026, 10, dayOfMonth); });
            history.recordRated("streak-seed", true, 1500);
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            settle(controller);
            check(controller.streakSolvedToday(), "A clean solve today enables the full-color flame");
            const auto changes = sqlite3_total_changes(history.handle());
            ++dayOfMonth;
            sqlite3_set_authorizer(history.handle(), [](void*, int action, const char*, const char*, const char*, const char*) {
                return action == SQLITE_READ || action == SQLITE_SELECT || action == SQLITE_UPDATE ? SQLITE_DENY : SQLITE_OK;
            }, nullptr);
            check(controller.update(Action::None, 0).redraw && controller.hotStreak() == 1 && !controller.streakSolvedToday(),
                  "Midnight redraws the flame in grayscale even when the streak count stays the same, without SQL");
            check(!controller.update(Action::None, 0).redraw, "Unchanged grayscale flame must not cause idle redraws");
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            ++dayOfMonth;
            check(controller.update(Action::None, 0).redraw && controller.hotStreak() == 0,
                  "First normal update after missed day must redraw expired streak");
            check(!controller.update(Action::None, 0).redraw &&
                  sqlite3_total_changes(history.handle()) == changes,
                  "Repeated static updates must neither redraw nor write expiry");
        }
        {
            Fixture fixture(argv[1]);
            int dayOfMonth = 26;
            const auto clock = [&] { return localTimestamp(2026, 10, dayOfMonth); };
            {
                ProgressStore history(fixture.history.string(), clock);
                PuzzleStore catalog(history, fixture.catalog.string());
                PuzzleController controller(history, catalog);
                check(controller.hotStreak() == 0 && !controller.streakSolvedToday(), "New player has no streak or flame");
                settle(controller); solve(controller);
                check(controller.hotStreak() == 1 && controller.streakSolvedToday(), "Clean solve starts colored streak");
                ++dayOfMonth;
                controller.update(Action::Retry, 0); settle(controller);
                check(controller.hotStreak() == 1 && !controller.streakSolvedToday(), "Unsolved current day preserves yesterday's streak in grayscale");
                solve(controller);
                check(controller.hotStreak() == 1 && !controller.streakSolvedToday(), "Previously solved puzzle cannot extend or color yesterday's streak");
                dayOfMonth += 2;
                controller.update(Action::Retry, 0); settle(controller);
                move(controller, "a2b3");
                check(controller.hotStreak() == 0 && history.hotStreak().length == 1,
                      "Failure after missed day expires display without changing stored streak");
                solve(controller);
                check(controller.hotStreak() == 0 && !controller.streakSolvedToday(), "Completion after mistake does not count or color the flame");
                controller.update(Action::Retry, 0); settle(controller);
                reveal(controller); demonstrate(controller);
                check(controller.hotStreak() == 0 && !controller.streakSolvedToday(), "Assisted completion does not count or color the flame");
                controller.update(Action::Retry, 0); settle(controller); solve(controller);
                check(controller.hotStreak() == 0 && !controller.streakSolvedToday(), "Clean retry cannot restart an expired streak");
                controller.update(Action::Next, 0); settle(controller);
                while (!controller.game().state().session.solved)
                    move(controller, controller.game().puzzle().moves.at(controller.game().state().session.ply));
                check(controller.hotStreak() == 1 && controller.streakSolvedToday(), "First-ever clean success on a fresh puzzle restarts streak");
            }
            {
                ProgressStore history(fixture.history.string(), clock);
                PuzzleStore catalog(history, fixture.catalog.string());
                PuzzleController controller(history, catalog);
                check(controller.hotStreak() == 1 && controller.streakSolvedToday(), "Streak and colored flame persist across launches");
                // Refresh on an unsuccessful attempt crossing a missed day, even
                // without any preceding tick or draw; no streak SQL is allowed.
                dayOfMonth += 2;
                sql(history, "CREATE TRIGGER no_streak_write BEFORE UPDATE OF last_solved_day,length ON player_state "
                    "BEGIN SELECT RAISE(ABORT,'unexpected streak write'); END");
                nextPuzzle(controller);
                check(controller.hotStreak() == 0 && controller.historyWarning().empty(),
                      "Unsuccessful attempt must recheck date without a streak write");
                bool streakRead = false;
                sqlite3_set_authorizer(history.handle(), [](void* state, int action, const char* table,
                        const char*, const char*, const char*) {
                    if (action == SQLITE_READ && table && std::string(table) == "player_state") {
                        *static_cast<bool*>(state) = true;
                        return SQLITE_DENY;
                    }
                    return SQLITE_OK;
                }, &streakRead);
                dayOfMonth += 2;
                check(controller.update(Action::None, 0).navigation == Action::None && !streakRead,
                      "Routine updates must not query streak storage");
                sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
            }
            {
                Database edit(fixture.history.string(), SQLITE_OPEN_READWRITE);
                edit.exec("DROP TRIGGER no_streak_write; PRAGMA ignore_check_constraints=ON; UPDATE player_state SET length=-1");
            }
            bool fatal = false;
            try { ProgressStore malformed(fixture.history.string()); }
            catch (const SchemaError&) { fatal = true; }
            check(fatal, "Malformed streak history must not silently reset");
        }
        for (bool success : {false, true}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            check(controller.playerRatingLabel() == "calibrating", "Initial calibration hides numeric rating");
            settle(controller);
            if (success) solve(controller); else move(controller, "a2b3");
            check(controller.playerRating().rating != 1500 && controller.playerRatingLabel() == "calibrating",
                  "Calibration continues rating internally without displaying rating or adjustment");
            controller.update(Action::Retry, 0);
            check(controller.playerRatingLabel() == "calibrating", "Retry must not reveal a calibration rating");
        }
        {
            ProgressStore history(":memory:");
            sql(history, "UPDATE player_state SET rd=150.1,calibrating=1");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            check(controller.playerRatingLabel() == "calibrating", "Calibration label before threshold crossing");
            settle(controller); solve(controller);
            check(!controller.playerRating().calibrating && controller.playerRatingLabel().find("(+") != std::string::npos &&
                  controller.playerRatingLabel().find("calibrating") == std::string::npos,
                  "Rating and adjustment appear when calibration ends");
        }
        for (bool success : {false, true}) {
            ProgressStore history(":memory:");
            sql(history, "UPDATE player_state SET rating=1759.6,rd=100,calibrating=0");
            const auto before = history.playerRating();
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            check(controller.playerRatingLabel() == "1760", "No delta before rating update");
            settle(controller);
            if (success) solve(controller); else move(controller, "a2b3");
            const auto after = history.playerRating();
            const auto delta = std::lround(after.rating) - std::lround(before.rating);
            const auto expected = after.label() + " (" + (delta >= 0 ? "+" : "") + std::to_string(delta) + ")";
            check(controller.playerRatingLabel() == expected && (success ? delta > 0 : delta < 0),
                  "Signed delta must match difference between displayed ratings");
            controller.finish();
            check(controller.playerRatingLabel() == expected, "Repeated saves must preserve delta");
            controller.update(Action::Retry, 0); settle(controller);
            check(controller.playerRatingLabel() == after.label(), "Retry clears old delta");
            solve(controller);
            check(controller.playerRatingLabel() == after.label(), "Unrated repeat must not show delta");
            controller.update(Action::Next, 0);
            check(controller.playerRatingLabel() == after.label(), "Next clears old delta");
        }
        for (const auto action : {Action::Retry, Action::Quit}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            {
                PuzzleController controller(history, catalog);
                controller.presented(); settle(controller); move(controller, "a2e6");
                check(!controller.game().state().attempted, "Correct partial solution is not an attempt");
                controller.update(action, 0); controller.finish();
                check(count(history, "attempts") == 0 && count(history, "successes") == 0 &&
                       controller.playerRating().label() == "1500",
                      "Retry/Quit must not count or rate a clean unfinished solution");
            }
            {
                PuzzleController controller(history, catalog);
                settle(controller); solve(controller);
                check(controller.game().state().attempted && count(history, "attempts") == 1 &&
                      count(history, "successes") == 1 && controller.playerRating().rating > 1500,
                      "Later first clean completion must still rate and count once");
            }
        }
        for (bool partial : {false, true}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            if (partial) { settle(controller); move(controller, "a2e6"); }
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "00sJ9" && count(history, "attempts") == 1 &&
                  count(history, "successes") == 0 && controller.playerRating().rating < 1500,
                  "Next must fail unsolved puzzles even during opening or after correct partial moves");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                // Same legal multi-step line for all synthetic candidates, so
                // persistence tests do not depend on the randomized first draw.
                edit.exec("UPDATE puzzles SET fen=(SELECT fen FROM puzzles WHERE puzzle_key=1), "
                          "moves=(SELECT moves FROM puzzles WHERE puzzle_key=1)");
            }
            const auto defaults = AppOptions().filter;
            std::string active;
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                const auto first = controller.game().puzzle().id;
                controller.presented();
                nextPuzzle(controller);
                const auto afterSkipRating = controller.playerRating().rating;
                active = controller.game().puzzle().id;
                check(active != first, "Next must show another puzzle");
                controller.presented(); settle(controller);
                move(controller, controller.game().puzzle().moves.at(1));
                controller.update(Action::Quit, 0); controller.finish();
                check(controller.playerRating().rating == afterSkipRating, "Closing must not fail clean partial solution");
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                check(controller.game().puzzle().id == active && controller.game().state().session.ply == 1,
                      "Reopen must restore shown puzzle from beginning, not rerun closest selection");
                controller.presented(); settle(controller);
                reveal(controller);
                check(controller.playerRating().rating < 1500, "Assistance must still rate failure immediately");
                // No finish(): model a forced close after durable presentation/failure.
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                const auto previous = active;
                active = controller.game().puzzle().id;
                check(active != previous, "Resolved puzzle must not be restored on relaunch");
                controller.presented();
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                check(controller.game().puzzle().id == active, "Next's newly presented puzzle must survive forced close");
            }
        }
        {
            Fixture fixture(argv[1]);
            {
                ProgressStore history(fixture.history.string());
                sql(history, "INSERT INTO progress VALUES('old',1,1,0,1)"); // Legacy summary without activity.
            }
            double savedRating;
            {
                ProgressStore history(fixture.history.string());
                check(history.playerRating().label() == "1500" && count(history, "attempts") == 1,
                      "Reopen preserves unrated history and initial rating");
                history.recordRated("old", true, 1500);
                check(history.playerRating().rating == 1500, "Previously recorded attempts must not rate");
                history.recordRated("fresh", true, 1500);
                savedRating = history.playerRating().rating;
            }
            {
                ProgressStore history(fixture.history.string());
                check(history.playerRating().rating == savedRating, "Rating must persist across launches");
                history.recordRated("fresh", false, 1500);
                check(history.playerRating().rating == savedRating, "Repeat rating after relaunch");
                sql(history, "DELETE FROM player_state");
            }
            bool fatal = false;
            try { PuzzleController controller(fixture.catalog.string(), fixture.history.string()); }
            catch (const SchemaError&) { fatal = true; }
            check(fatal, "Malformed rating schema must not reset history");
        }
        for (int version : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 999}) {
            Fixture fixture(argv[1]);
            {
                Database old(fixture.history.string(), SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
                old.exec("PRAGMA application_id=0x50435052; PRAGMA user_version=" + std::to_string(version) +
                         "; CREATE TABLE preserved(value INTEGER); INSERT INTO preserved VALUES(42)");
            }
            const auto snapshot = [&] {
                std::ifstream file(fixture.history, std::ios::binary);
                check(bool(file), "Open rejected history snapshot");
                return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            };
            const auto before = snapshot();
            bool rejected = false;
            try { ProgressStore history(fixture.history.string()); }
            catch (const SchemaError& error) {
                rejected = true;
                check(std::string(error.what()).find("--progress FILE") != std::string::npos,
                      "Unsupported history error explains how to start fresh without deleting data");
            }
            Database unchanged(fixture.history.string(), SQLITE_OPEN_READONLY);
            check(rejected && snapshot() == before && unchanged.integer("PRAGMA user_version") == version &&
                  unchanged.integer("SELECT value FROM preserved") == 42 &&
                  unchanged.integer("SELECT count(*) FROM sqlite_master WHERE type='table'") == 1,
                  "Noncurrent schemas are rejected byte-for-byte unchanged, without migration or reset");
        }
        for (bool missing : {false, true}) {
            Fixture fixture(argv[1]);
            auto defaults = AppOptions().filter;
            defaults.explicitThemes = true; // Deliberately reset the stored theme choice in this resume regression.
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string(), defaults);
                history.markSeen("0000D", catalog.selectionKey());
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                controller.presented();
            }
            {
                auto filtered = defaults;
                filtered.themes = {"rookEndgame"};
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), filtered);
                check(controller.game().puzzle().id == "0008Q", "Changed filters must ignore saved selection");
            }
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec(missing ? "DELETE FROM puzzle_themes WHERE puzzle_key=5; DELETE FROM puzzles WHERE id='0000D'" :
                                   "UPDATE puzzles SET fen='invalid' WHERE id='0000D'");
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                check(controller.game().puzzle().id != "0000D", "Missing or invalid saved puzzle must fall back safely");
                if (!missing) check(controller.catalogWarning() == "Skipped bad puzzle", "Invalid saved content warning");
            }
        }
        {
            Fixture fixture(argv[1]);
            auto defaults = AppOptions().filter;
            defaults.minimum = defaults.maximum = 1760;
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                controller.presented(); controller.finish();
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults);
                check(controller.game().puzzle().id == "00sHx", "Seen-only visit incorrectly excluded after restart");
                controller.presented(); settle(controller); move(controller, "a2b3");
                controller.update(Action::Quit, 0); controller.finish(); controller.finish();
            }
            ProgressStore history(fixture.history.string());
            check(count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Unfinished wrong attempt was not durably recorded once on exit");
            PuzzleStore catalog(history, fixture.catalog.string(), defaults);
            check(!catalog.next(), "Persisted failed puzzle remained eligible");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("DELETE FROM puzzle_themes WHERE puzzle_key>3; DELETE FROM puzzles WHERE puzzle_key>3; "
                          "UPDATE puzzles SET id=CASE puzzle_key WHEN 1 THEN 'b-solved' WHEN 2 THEN 'a-seen' ELSE 'c-failed' END");
            }
            auto defaults = AppOptions().filter;
            defaults.adaptive = false; // Explicit ID browsing remains available.
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string(), defaults);
                PuzzleController controller(history, catalog);
                check(controller.game().puzzle().id == "a-seen", "Start must follow ID, not catalog key");
                controller.presented();
                nextPuzzle(controller);
                check(controller.game().puzzle().id == "b-solved", "Seen-only Next ordering");
                controller.presented(); settle(controller); solve(controller);
                controller.update(Action::Next, 0);
                check(controller.game().puzzle().id == "c-failed", "Solved puzzle not advanced");
                controller.presented(); settle(controller);
                reveal(controller); controller.finish();
                check(count(history, "1") == 3 && count(history, "attempts") == 3 && count(history, "successes") == 1,
                      "Seen, solved, and failed visits were not recorded distinctly");
            }
            bool exhausted = false;
            try { PuzzleController controller(fixture.catalog.string(), fixture.history.string(), defaults); }
            catch (const std::runtime_error& error) {
                exhausted = std::string(error.what()).find("No puzzles match") != std::string::npos;
            }
            check(exhausted, "Exhausted persistent history must report no matching puzzles on startup");
        }
        // Filter every other row out using the real catalog's rating.
        for (const bool solved : {false, true}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            controller.presented(); settle(controller);
            check(controller.attemptPending(), "Fresh encounter warns before forfeiting its attempt");
            if (solved) solve(controller);
            else move(controller, "a2b3");
            const auto rating = history.playerRating();
            check(!controller.attemptPending(), "Finalized solve or failure no longer needs a failure warning");
            for (int retry = 0; retry < 2; ++retry) {
                controller.update(Action::Retry, 0); settle(controller);
                check(!controller.attemptPending(), "Restart must not make a finalized encounter pending again");
                requestHint(controller);
                check(!controller.attemptPending(), "Hint on a finalized encounter has no failure warning");
                reveal(controller); demonstrate(controller);
                controller.finish();
                check(count(history, "attempts") == 1 && count(history, "successes") == int(solved) &&
                      scalar(history, "SELECT count(*) FROM activity") == 1 &&
                      scalar(history, "SELECT count(*) FROM activity WHERE solved=0") == int(!solved) &&
                      history.playerRating().rating == rating.rating && history.playerRating().rd == rating.rd,
                      "Repeated restart/hint/solution preserves exactly one original outcome and rating");
            }
            controller.update(Action::Retry, 0); settle(controller);
            const auto next = controller.update(Action::Next, 0);
            check(next.navigation == Action::Next && controller.nextPuzzleDialog() == NextPuzzleDialog::Closed &&
                  count(history, "attempts") == 1 && count(history, "successes") == int(solved) &&
                  scalar(history, "SELECT count(*) FROM activity") == 1,
                  "Next after restarting a finalized encounter navigates without warning or another failure");
        }
        PuzzleFilter filter;
        filter.attempted = AttemptFilter::Unattempted;
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            filter.minimum = filter.maximum = std::stoi(catalog.next()->puzzle.rating);
        }
        for (bool unseen : {false, true}) {
            ProgressStore history(":memory:");
            auto selection = filter;
            if (unseen) { selection.attempted = AttemptFilter::All; selection.seen = SeenFilter::Unseen; }
            PuzzleStore catalog(history, argv[1], selection);
            PuzzleController controller(history, catalog);
            check(controller.game().puzzle().id == "00sHx", "Regression fixture changed");
            controller.presented(); settle(controller);
            move(controller, "a2b3"); // Legal, wrong; attempted but unfinished.
            const auto failedRating = controller.playerRating().rating;
            check(controller.playerRatingLabel() == "calibrating",
                  "Calibration hides rating and signed delta after failure");
            check(failedRating < 1500 && count(history, "attempts") == 1, "Rating-only filtered wrong move records a rated failure");
            for (int i = 0; i < 3; ++i) controller.update(Action::Next, 0);
            check(controller.status() == "No matching puzzles", "Failed Next must retain visit");
            check(count(history, "attempts") == 1 && count(history, "successes") == 0, "Repeated Next double-counted");
            solve(controller);
            check(!controller.game().successfulAttempt() && controller.playerRating().rating == failedRating,
                  "Correct sequence after mistake must not restore success or rating");
            for (int i = 0; i < 3; ++i) { controller.update(Action::Next, 0); controller.finish(); }
            check(count(history, "attempts") == 1 && count(history, "successes") == 0, "Wrong move must permanently fail visit");
            controller.update(Action::Retry, 0); settle(controller);
            check(!controller.game().state().attempted && !controller.game().state().cursorVisible, "Retry must reset visit");
            solve(controller); controller.finish();
            check(controller.playerRating().rating == failedRating, "Retry must not rate an already attempted puzzle");
            check(count(history, "attempts") == 1 && count(history, "successes") == 0 &&
                  scalar(history, "SELECT count(*) FROM activity") == 1,
                  "Retry must retain the single failed encounter without a success event");
            controller.update(Action::Retry, 0); settle(controller); solve(controller); controller.finish();
            check(count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Repeated retries must not reopen a failed encounter");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            settle(controller);
            go(controller, "a2"); controller.update(Action::Confirm, 0);
            go(controller, "a4"); controller.update(Action::Confirm, 0);
            check(!controller.game().state().attempted && !controller.game().state().mistaken &&
                  controller.playerRating().rating == 1500, "Illegal destination must not fail or rate");
            move(controller, "a2e6");
            check(controller.playerRating().rating == 1500 && count(history, "attempts") == 0,
                  "Clean partial solution must not rate yet");
            nextPuzzle(controller);
            const auto skippedRating = controller.playerRating().rating;
            check(skippedRating < 1500 && count(history, "attempts") == 1,
                  "Rating-only filtered Next rates failure even if no matching puzzle remains");
            move(controller, "f7f8");
            const auto rating = controller.playerRating().rating;
            check(!controller.game().successfulAttempt() && rating == skippedRating && count(history, "successes") == 0,
                  "Completion after skipping remains failed without another rating update");
            controller.finish(); controller.finish(); settle(controller);
            check(controller.playerRating().rating == rating && count(history, "attempts") == 1,
                  "Repeated updates must not rate again");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            settle(controller); move(controller, "a2b3"); controller.update(Action::Next, 0);
            controller.update(Action::Retry, 0); settle(controller); solve(controller); controller.finish();
            check(count(history, "attempts") == 1 && count(history, "successes") == 0, "Retry after failed Next must retain the failure");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            settle(controller); reveal(controller);
            demonstrate(controller); controller.finish();
            check(count(history, "attempts") == 1 && count(history, "successes") == 0, "Assisted success recorded");
            const auto rating = controller.playerRatingLabel();
            controller.update(Action::Left, 0); settle(controller);
            check(controller.game().state().solutionVisible && controller.game().state().assisted &&
                  controller.game().state().session.ply == 1 && controller.playerRatingLabel() == rating,
                  "Solution rewind must preserve assistance and rating delta");
            demonstrate(controller); controller.finish();
            check(count(history, "attempts") == 1 && count(history, "successes") == 0 &&
                  controller.playerRatingLabel() == rating, "Replaying solution must not count or rate again");
            controller.update(Action::Retry, 0); settle(controller); solve(controller);
            check(controller.game().successfulAttempt() && count(history, "attempts") == 1 && count(history, "successes") == 0,
                  "Retry clears board assistance but must not add a success to the failed encounter");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            settle(controller);
            nextPuzzle(controller); // Confirmed skip, with no other matching puzzle.
            const auto failedRating = controller.playerRating().rating;
            controller.update(Action::Retry, 0); settle(controller); solve(controller);
            check(count(history, "attempts") == 1 && count(history, "successes") == 0 &&
                  scalar(history, "SELECT count(*) FROM activity WHERE solved=0") == 1,
                  "Restart after a clean skipped puzzle must not add activity");
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && controller.reviewing() && controller.game().puzzle().id == "00sHx",
                  "Leaving the failed encounter for Review revisits the same puzzle");
            settle(controller); solve(controller);
            check(count(history, "attempts") == 2 && count(history, "successes") == 1 &&
                  scalar(history, "SELECT count(*) FROM activity WHERE solved=1 AND first_attempt=0") == 1 &&
                  controller.playerRating().rating == failedRating && !controller.streakSolvedToday(),
                  "A later Review encounter can record success without rating or Day streak credit");
            controller.update(Action::Next, 0); settle(controller); // Single-puzzle review wraps.
            move(controller, "a2b3");
            controller.update(Action::Retry, 0); settle(controller); solve(controller);
            check(count(history, "attempts") == 3 && count(history, "successes") == 1 &&
                  scalar(history, "SELECT count(*) FROM activity") == 3,
                  "Review retries also retain one failure within the same encounter");
        }
        for (const auto* failure : {"seen", "record", "preference"}) {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore catalog(history, fixture.catalog.string(), filter);
            PuzzleController controller(history, catalog);
            if (std::string(failure) != "seen") controller.presented();
            settle(controller);
            const auto rating = history.playerRating().rating;
            Database writer(fixture.history.string(), SQLITE_OPEN_READWRITE);
            writer.exec("BEGIN IMMEDIATE"); // Real second-connection contention, no sleeps.
            if (std::string(failure) == "seen") controller.presented();
            else if (std::string(failure) == "preference") controller.update(Action::CycleDifficulty, 0);
            else solve(controller);
            check(controller.historyWarning() == "History not saved" && history.playerRating().rating == rating &&
                  count(history, "attempts") == 0, "Busy history must warn without partially saving rating or attempts");
            writer.exec("ROLLBACK");
            int writes = 0;
            sqlite3_set_authorizer(history.handle(), [](void* value, int action, const char*, const char*, const char*, const char*) {
                if (action == SQLITE_INSERT || action == SQLITE_UPDATE || action == SQLITE_DELETE) {
                    ++*static_cast<int*>(value);
                    return SQLITE_DENY;
                }
                return SQLITE_OK;
            }, &writes);
            controller.update(Action::Retry, 0); settle(controller); solve(controller); controller.finish();
            check(controller.game().successfulAttempt() && writes == 0 && count(history, "attempts") == 0,
                  "Gameplay continues after a lock failure without further statistics write attempts");
            sqlite3_set_authorizer(history.handle(), nullptr, nullptr);
        }
        for (const auto* failure : {"seen", "record"}) {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1], filter);
            PuzzleController controller(history, catalog);
            settle(controller);
            {
                sql(history, "PRAGMA query_only=ON");
                if (std::string(failure) == "seen") {
                    check(controller.presented(), "New warning requires a redraw");
                    check(!controller.presented(), "Seen failure caused redraw loop");
                } else solve(controller);
            }
            check(controller.historyWarning() == "History not saved", "Statistics failure not surfaced");
            controller.update(Action::Retry, 0); settle(controller); solve(controller);
            controller.update(Action::Next, 0);
            controller.finish(); controller.update(Action::Quit, 0);
            check(!controller.game().state().running, "Statistics failure blocked quit");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            const auto first = controller.game().puzzle().id;
            nextPuzzle(controller);
            check(controller.game().puzzle().id != first && controller.game().state().opening, "Next failed during animation");
            // Catalog query failures must never become a statistics warning.
            sql(history, "DETACH DATABASE catalog");
            bool fatal = false;
            try { nextPuzzle(controller); } catch (const std::runtime_error&) { fatal = true; }
            check(fatal && controller.historyWarning().empty(), "Catalog error was swallowed");
        }
        for (const auto* field : {"fen", "moves"}) {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET " + std::string(field) + "='invalid' WHERE puzzle_key=2");
            }
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, fixture.catalog.string());
            PuzzleController controller(history, catalog);
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "00sO1" && controller.catalogWarning() == "Skipped bad puzzle", "Malformed row not skipped");
            bool strict = false;
            try { catalog.validateAll(); } catch (const std::runtime_error&) { strict = true; }
            check(strict, "Offline validation became permissive");
        }
        for (const auto* badId : {"'a-invalid'", "CAST(X'610062' AS TEXT)"}) {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("DELETE FROM puzzle_themes WHERE puzzle_key>3; DELETE FROM puzzles WHERE puzzle_key>3; "
                          "UPDATE puzzles SET id=CASE puzzle_key WHEN 1 THEN 'z-valid' WHEN 2 THEN " +
                          std::string(badId) + " ELSE 'm-valid' END; UPDATE puzzles SET fen='invalid' WHERE puzzle_key=2");
            }
            ProgressStore history(":memory:");
            auto selection = AppOptions().filter;
            selection.adaptive = false;
            PuzzleStore catalog(history, fixture.catalog.string(), selection);
            PuzzleController controller(history, catalog);
            check(controller.game().puzzle().id == "m-valid" && controller.catalogWarning() == "Skipped bad puzzle",
                  "ID cursor did not skip invalid first content");
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "z-valid", "ID cursor followed insertion keys");
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "z-valid" && controller.status() == "No valid puzzles",
                  "ID wrap must terminate after skipping attempted and invalid puzzles");
        }
        {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET fen='invalid'");
            }
            bool fatal = false;
            try { PuzzleController controller(fixture.catalog.string()); }
            catch (const std::runtime_error&) { fatal = true; }
            check(fatal, "All-invalid catalog must fail bounded startup");
        }
        for (bool wrongShape : {false, true}) {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.history.string(), SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
                edit.exec(wrongShape ? "PRAGMA application_id=0x50435052; PRAGMA user_version=1; CREATE TABLE wrong(x)" :
                                      "PRAGMA application_id=123; PRAGMA user_version=1");
            }
            bool fatal = false;
            try { PuzzleController controller(fixture.catalog.string(), fixture.history.string()); }
            catch (const SchemaError&) { fatal = true; }
            check(fatal, "History schema failure must not silently fall back");
        }
        {
            Fixture fixture(argv[1]);
            // A regular file cannot contain the requested history directory.
            PuzzleController controller(fixture.catalog.string(), (fixture.catalog / "history.sqlite3").string());
            check(controller.historyWarning() == "History not saved", "History-open failure not surfaced");
            settle(controller); solve(controller); controller.finish();
            check(controller.game().successfulAttempt(), "History-open failure prevented play");
        }
        {
            Fixture fixture(argv[1]);
            EnvironmentValue userdata("USERDATA_PATH", fixture.catalog.string());
            const auto path = defaultProgressPath();
            check(path == (fixture.catalog / "PocketChess/progress.sqlite3").string(),
                  "Default history path resolves without creating directories");
            PuzzleController controller(fixture.catalog.string(), path);
            check(controller.historyWarning() == "History not saved", "Default history failure must warn and fall back");
            settle(controller); solve(controller); controller.finish();
            check(controller.game().successfulAttempt(), "Default history failure prevented session-only play");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            settle(controller); controller.presented();
            const auto original = controller.game().puzzle().id;
            const auto fen = controller.game().state().session.board.getFen();
            controller.setThemes({"advancedPawn"});
            check(controller.game().puzzle().id == original && controller.game().state().session.board.getFen() == fen &&
                  !controller.game().state().attempted && count(history, "attempts") == 0,
                  "Filtering preserves the current clean visit and chess position");
            check(controller.databaseStatistics().total == 1, "Controller overview uses active theme selection");
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "001w5", "Next draw applies the new selection");
            controller.setThemes({"unknown-theme"});
            settle(controller);
            nextPuzzle(controller);
            check(controller.game().puzzle().id == "001w5" && controller.status() == "No matching puzzles",
                  "An empty theme selection leaves gameplay available with a clear notice");
            controller.setThemes({});
            controller.update(Action::Next, 0);
            check(controller.game().puzzle().id != "001w5", "All themes recovers from an empty selection");
        }
        for (int kind = 0; kind < 5; ++kind) for (bool solved : {false, true}) {
            Fixture fixture(argv[1]);
            {
                Database edit(fixture.catalog.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET fen=(SELECT fen FROM puzzles WHERE puzzle_key=1), "
                          "moves=(SELECT moves FROM puzzles WHERE puzzle_key=1)");
            }
            ProgressStore history(":memory:");
            PuzzleFilter selection;
            if (kind == 0) selection.themes = {"mate"};
            if (kind == 1) selection.themes = {"mate", "short"};
            if (kind == 2) selection.minimum = 1700;
            if (kind == 3) selection.maximum = 1800;
            if (kind == 4) { selection.themes = {"mate"}; selection.minimum = 1700; selection.maximum = 1800; }
            PuzzleStore catalog(history, fixture.catalog.string(), selection);
            PuzzleController controller(history, catalog);
            const auto before = controller.playerRating();
            controller.update(Action::Retry, 0);
            settle(controller);
            if (solved) solve(controller);
            else move(controller, "a2b3");
            const auto after = controller.playerRating();
            check(count(history, "attempts") == 1 && count(history, "successes") == int(solved),
                  "Filtered attempts record their outcomes normally");
            if (kind == 2 || kind == 3) {
                check((solved ? after.rating > before.rating : after.rating < before.rating) && after.rd < before.rd,
                      "First-ever rating-only filtered attempts update rating and uncertainty for wins and losses");
            } else {
                check(after.rating == before.rating && after.rd == before.rd && after.volatility == before.volatility &&
                      after.calibrating == before.calibrating,
                      "Theme-filtered attempts preserve every rating field, including with rating limits");
                check(controller.playerRatingLabel() == "calibrating", "Theme-filtered attempts cannot end calibration or show a rating delta");
            }
        }
        {
            Fixture fixture(argv[1]);
            std::string original;
            {
                PuzzleFilter selection; selection.minimum = selection.maximum = filter.minimum;
                PuzzleController controller(fixture.catalog.string(), fixture.history.string(), selection);
                controller.presented();
                original = controller.game().puzzle().id;
            }
            PuzzleController controller(fixture.catalog.string(), fixture.history.string());
            check(controller.game().puzzle().id == original && controller.selection().themeFiltered() == false &&
                  controller.selection().filtered(), "Rating-only filtered selection resumes with its saved range");
            controller.setThemes({"fork"});
            controller.update(Action::Retry, 0); settle(controller); solve(controller);
            check(controller.playerRating().rating > 1500,
                  "Restored rating-only draw stays rated through theme changes and Restart");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            settle(controller);
            controller.setThemes({"fork"});
            solve(controller);
            check(controller.playerRating().rating > 1500 && count(history, "successes") == 1,
                  "Filtering after an unrestricted draw does not remove that visit's rating eligibility");
        }
        {
            ProgressStore history(":memory:");
            PuzzleFilter selection; selection.themes = {"mate"};
            PuzzleStore catalog(history, argv[1], selection);
            PuzzleController controller(history, catalog);
            controller.setThemes({});
            controller.update(Action::Retry, 0); settle(controller); solveCurrent(controller);
            check(controller.playerRating().rating == 1500 && count(history, "successes") == 1,
                  "Clearing filters and restarting a filtered puzzle cannot make its visit rated");
            controller.update(Action::Next, 0); settle(controller);
            nextPuzzle(controller);
            check(controller.playerRating().rating < 1500,
                  "A subsequent puzzle actually selected from All themes/All ratings rates normally");
        }
        {
            Fixture fixture(argv[1]);
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string());
                controller.setThemes({"mate", "mateIn1"});
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string());
                check(controller.selection().themes == std::vector<std::string>({"mate", "mateIn1"}), "Theme selection survives an application restart");
                settle(controller); solve(controller);
                check(controller.playerRating().rating == 1500, "Restored filtered selection remains unrated");
                controller.setThemes({});
            }
            PuzzleController controller(fixture.catalog.string(), fixture.history.string());
            check(!controller.selection().filtered(), "All themes survives restart after clearing the filter");
        }
        {
            Fixture fixture(argv[1]);
            PlayerRating saved;
            {
                ProgressStore history(fixture.history.string());
                history.recordRated("preserved", false, 1600);
                history.setWrongMoveMode(WrongMoveMode::Explain);
                history.setDifficulty(Difficulty::Hard);
                history.markSeen("active", "resume-key");
                saved = history.playerRating();
            }
            {
                ProgressStore history(fixture.history.string());
                check(history.playerRating().rating == saved.rating && history.playerRating().rd == saved.rd &&
                      history.wrongMoveMode() == WrongMoveMode::Explain && history.difficulty() == Difficulty::Hard &&
                      count(history, "attempts") == 1 && history.puzzleSelection().themes.empty() && history.puzzleSelection().minimum == 0 &&
                      history.puzzleSelection().maximum == 4000,
                      "Reopening preserves history/rating/preferences and the default All themes/All ratings");
                const int changes = scalar(history, "PRAGMA data_version");
                history.setPuzzleSelection({0,4000,{}});
                check(scalar(history, "PRAGMA data_version") == changes, "Unchanged selection does not write to storage");
                history.setPuzzleSelection({1400,1800,{"short", "mate", "mate"}});
                check(scalar(history, "PRAGMA data_version") == changes + 1, "Selection commits as one preference-row update");
            }
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string());
                check(catalog.selection().themes == std::vector<std::string>({"mate", "short"}) &&
                      catalog.selection().minimum == 1400 && catalog.selection().maximum == 1800,
                      "Both themes and rating limits reload before puzzle selection");
            }
            {
                ProgressStore history(fixture.history.string());
                PuzzleFilter selection; selection.explicitThemes = selection.explicitRatingRange = true;
                PuzzleStore catalog(history, fixture.catalog.string(), selection);
                check(!catalog.selection().filtered(), "Explicit All themes/All ratings overrides saved filters");
                sql(history, "UPDATE preferences SET puzzle_themes='3:ab'");
            }
            bool rejected = false;
            try { ProgressStore history(fixture.history.string()); }
            catch (const SchemaError&) { rejected = true; }
            check(rejected, "Malformed saved theme data remains a fatal schema error");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            sql(history, "CREATE TRIGGER fail_filter BEFORE UPDATE OF puzzle_themes ON preferences "
                "BEGIN SELECT RAISE(ABORT,'filter write failed'); END");
            controller.setThemes({"fork"});
            check(controller.historyWarning() == "History not saved" && controller.selection().themes == std::vector<std::string>{"fork"},
                  "Preference write failures warn while filtering stays usable");
            nextPuzzle(controller);
            check(controller.game().puzzle().themes.find("fork") != std::string::npos, "Failed preference persistence does not stop gameplay");
        }
        {
            Fixture fixture(argv[1]);
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string());
                const auto original = controller.game().puzzle().id;
                controller.setThemes({"endgame"});
                controller.setRatingRange(1500, 1550);
                check(controller.selection().themes == std::vector<std::string>{"endgame"} &&
                      controller.game().puzzle().id == original && !controller.game().state().attempted,
                      "Rating edits retain themes and the current visit");
                check(controller.databaseStatistics().total == 2, "Rating and theme filters intersect in statistics");
                nextPuzzle(controller);
                check(controller.game().puzzle().id == "0000D", "Next uses the edited rating range together with themes");
            }
            {
                PuzzleController controller(fixture.catalog.string(), fixture.history.string());
                check(controller.selection().minimum == 1500 && controller.selection().maximum == 1550 &&
                      controller.selection().themes == std::vector<std::string>{"endgame"}, "Edited rating range survives relaunch");
                controller.setRatingRange(0, 4000);
                check(controller.selection().themes == std::vector<std::string>{"endgame"}, "All ratings retains the theme restriction");
                bool rejected = false;
                try { controller.setRatingRange(2000, 1000); } catch (const std::runtime_error&) { rejected = true; }
                check(rejected && controller.selection().minimum == 0 && controller.selection().maximum == 4000,
                      "Invalid rating edits cannot change the active filter");
            }
            PuzzleController controller(fixture.catalog.string(), fixture.history.string());
            check(controller.selection().minimum == 0 && controller.selection().maximum == 4000,
                   "All ratings is saved when clearing a restricted range");
        }
        {
            ProgressStore history(":memory:");
            PuzzleStore catalog(history, argv[1]);
            history.setPracticeMode(PracticeMode::Review);
            PuzzleController controller(history, catalog);
            check(controller.reviewPeriodCount() == 0 && controller.reviewCount() == 0 &&
                  controller.practiceMode() == PracticeMode::Regular && history.practiceMode() == PracticeMode::Regular,
                  "No mistakes means no periods, including when a saved Review mode must fall back to Regular");
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Streak,
                  "Without mistakes the practice selector skips Review entirely");
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Regular, "Streak cycles back to Regular");
            controller.update(Action::PreviousPracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Streak, "Left wraps Regular to Streak without Review");
            controller.update(Action::PreviousPracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Regular, "Left skips unavailable Review");
            history.recordRated("00sHx", false, 1760);
            history.recordRated("00sHx", false, 1760);
            history.recordRated("00sHx", true, 1760);
            controller.refreshReviewOptions();
            check(controller.reviewPeriodCount() == 1 && controller.reviewCount() == 1 &&
                  controller.reviewHorizon() == ReviewHorizon::Week,
                  "Repeated failures and later successes produce one useful seven-day review period");
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Review, "New mistakes make Review selectable immediately");
            for (const auto mode : {PracticeMode::Regular, PracticeMode::Streak, PracticeMode::Review}) {
                controller.update(Action::PreviousPracticeMode, 0);
                check(controller.practiceMode() == mode && history.practiceMode() == mode,
                      "Left cycles practice modes backward and persists each choice");
            }
            controller.update(Action::CycleReviewHorizon, 0);
            check(controller.reviewHorizon() == ReviewHorizon::Week && history.reviewHorizon() == ReviewHorizon::Week,
                  "A single useful period cannot cycle to redundant periods");
        }
        {
            ProgressStore history(":memory:");
            const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::array<std::string, 4> ids{{"00sHx", "00sJ9", "00sO1", "0000D"}};
            const int ages[] = {1, 45, 200, 500};
            for (size_t i = 0; i < ids.size(); ++i) {
                history.recordRated(ids[i], false, 1500);
                sql(history, ("UPDATE activity SET attempted_at=" + std::to_string(now-ages[i]*86400) +
                    " WHERE puzzle_id='" + ids[i] + "'").c_str());
            }
            const auto counts = history.failedPuzzleCounts(now);
            check(counts == std::array<size_t, 6>{{1,1,2,2,3,4}}, "All review counts aggregate distinct puzzle membership");
            for (int i = 0; i < 6; ++i)
                check(counts[i] == history.failedPuzzles(static_cast<ReviewHorizon>(i), now).size(),
                      "Review counts match playlist queries for every horizon");
            history.setReviewHorizon(ReviewHorizon::Month);
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            check(controller.reviewHorizon() == ReviewHorizon::Week && controller.reviewPeriodCount() == 4,
                  "A redundant saved month becomes the equivalent week");
            for (const auto horizon : {ReviewHorizon::ThreeMonths, ReviewHorizon::Year, ReviewHorizon::All, ReviewHorizon::Week}) {
                controller.update(Action::CycleReviewHorizon, 0);
                check(controller.reviewHorizon() == horizon && history.reviewHorizon() == horizon &&
                      controller.reviewCount() == counts[static_cast<size_t>(horizon)],
                      "Review cycling skips equal counts, wraps, and persists useful choices");
            }
            for (const auto horizon : {ReviewHorizon::All, ReviewHorizon::Year, ReviewHorizon::ThreeMonths, ReviewHorizon::Week}) {
                controller.update(Action::PreviousReviewHorizon, 0);
                check(controller.reviewHorizon() == horizon && history.reviewHorizon() == horizon,
                      "Left cycles useful review periods backward, skipping redundant periods and wrapping");
            }
            sql(history, "UPDATE activity SET attempted_at=attempted_at-600*86400");
            controller.refreshReviewOptions();
            check(controller.reviewPeriodCount() == 1 && controller.reviewHorizon() == ReviewHorizon::All &&
                  controller.reviewCount() == 4, "Empty recent periods are skipped when only older mistakes remain");
        }
        for (const auto previousMode : {PracticeMode::Review, PracticeMode::Streak}) {
            ProgressStore history(":memory:");
            history.recordRated("00sHx", false, 1760);
            history.setPracticeMode(previousMode);
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            const auto boardId = controller.game().puzzle().id;
            // Practice changes replace the board only after Options closes.
            controller.update(previousMode == PracticeMode::Review ? Action::PreviousPracticeMode :
                              Action::CyclePracticeMode, 0);
            check(controller.practiceMode() == PracticeMode::Regular &&
                  (controller.reviewing() || controller.streaking()),
                  "Regular preferences are visible before replacing the previous mode's board");
            MoreScreen more;
            more.configure(controller.selectionMode(), controller.difficulty());
            more.update(Action::More);
            while (more.selectedRow().item != MoreItem::SelectionMode) more.update(Action::Down);
            for (const auto action : {Action::Confirm, Action::Left, Action::Right}) {
                const auto before = controller.difficulty();
                const auto result = controller.update(more.update(action).puzzleAction, 0);
                check(result.redraw && controller.difficulty() != before &&
                      history.difficulty() == controller.difficulty() &&
                      history.selectionMode() == controller.selectionMode() &&
                      controller.game().puzzle().id == boardId,
                      "Selection confirm/arrows immediately save preferences without replacing the board");
                more.configure(controller.selectionMode(), controller.difficulty());
            }
        }
        {
            Fixture fixture(argv[1]);
            PlayerRating beforeReview;
            {
                ProgressStore history(fixture.history.string());
                history.recordRated("00sHx", false, 1760);
                history.recordRated("0000D", false, 1529);
                history.setPracticeMode(PracticeMode::Review);
                history.setReviewHorizon(ReviewHorizon::All);
                beforeReview = history.playerRating();
            }
            PuzzleController controller(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
            check(controller.reviewing() && controller.practiceMode() == PracticeMode::Review &&
                  controller.reviewHorizon() == ReviewHorizon::Week && controller.reviewPeriodCount() == 1,
                   "Persisted review mode loads and a redundant saved horizon becomes its shortest equivalent");
            const auto firstReview = controller.game().puzzle().id;
            check(firstReview == "00sHx" || firstReview == "0000D", "Review starts with a failed puzzle and ignores regular filters");
            const auto reviewDifficulty = controller.difficulty();
            controller.update(Action::CycleDifficulty, 0);
            check(controller.difficulty() == reviewDifficulty,
                  "Review ignores the difficulty shortcut");
            nextPuzzle(controller);
            check(controller.reviewing() && controller.game().puzzle().id != firstReview &&
                  controller.playerRating().rating == beforeReview.rating && controller.hotStreak() == 0,
                  "Review Next cycles the shuffled playlist while recording without rating or streak changes");

            controller.update(Action::CyclePracticeMode, 0);
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && !controller.reviewing(), "Leaving Options applies Regular practice immediately");
            const auto regular = controller.game().puzzle().id;
            check(regular != "00sHx" && regular != "0000D", "Regular practice resumes its suspended unseen puzzle");

            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && controller.reviewing(), "Re-entering Options generates a fresh review playlist");
            controller.update(Action::CyclePracticeMode, 0);
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && !controller.reviewing() && controller.game().puzzle().id == regular,
                  "Returning from review resumes the same clean regular puzzle from its beginning");
        }
        {
            Fixture fixture(argv[1]);
            const auto day = calendarDay(2026, 11, 5);
            const auto startedAt = localTimestamp(2026, 11, 5, 23, 59, 59);
            auto timestamp = startedAt;
            ProgressStore history(fixture.history.string(), [&] { return timestamp; });
            PuzzleStore catalog(history, fixture.catalog.string(), AppOptions().filter);
            const auto rating = history.playerRating();
            PuzzleController controller(history, catalog);
            controller.update(Action::CyclePracticeMode, 0); // No mistakes: Regular -> Puzzle Streak.
            check(controller.practiceMode() == PracticeMode::Streak && controller.leaveOptions() &&
                  controller.streakActive() && controller.puzzleStreakScore() == 0 && controller.game().puzzleRatingVisible(),
                  "Puzzle Streak starts automatically when Options closes");
            const auto first = controller.game().puzzle().id;
            controller.update(Action::Next, 0);
            check(controller.game().puzzle().id == first, "Next is disabled during an active Puzzle Streak");
            controller.update(Action::Retry, 0); settle(controller);
            check(controller.game().puzzle().id == first && controller.streakActive(),
                  "Restart resets only the current streak puzzle");
            solveCurrent(controller);
            check(controller.puzzleStreakScore() == 1 && controller.streakActive() &&
                  history.playerRating().rating == rating.rating && history.hotStreak().length == 1 &&
                  controller.hotStreak() == 1 && controller.streakSolvedToday(),
                   "A streak solve advances its score and Day streak without changing rating");
            check(history.activity(day).days.back().count == 1 && history.activity(day).days.back().solved == 1,
                  "A solve through the production streak controller counts as calendar activity immediately");
            controller.update(Action::None, 999);
            check(controller.game().puzzle().id == first, "Solved streak puzzle remains visible during the one-second delay");
            controller.update(Action::None, 1);
            check(controller.game().puzzle().id != first && history.activeStreak()->score == 1,
                  "The fixed ladder advances automatically and persists its position");
            settle(controller);

            timestamp = localTimestamp(2026, 11, 6, 0);
            failCurrent(controller);
            check(!controller.streakActive() && controller.streakResultVisible() &&
                  controller.streakResultOutcome() == StreakOutcome::Mistake &&
                  controller.puzzleStreakScore() == 1 && !history.activeStreak() &&
                  scalar(history, "SELECT count(*) FROM streak_runs WHERE score=1 AND outcome=0") == 1,
                  "A legal wrong move ends and records the streak after ordinary feedback");
            check(controller.streakRecord() == StreakRecord::None && !controller.streakPreviousBest(),
                  "A first Puzzle Streak run establishes records without insignificant congratulations");
            const auto activity = controller.activity();
            check(activity.days.back().date == "2026-11-06" && activity.days.back().count == 1 &&
                  activity.days.back().solved == 0 && activity.days.at(activity.days.size() - 2).solved == 1,
                  "Calendar uses the same clock and places the streak attempts on either side of midnight");
            check(scalar(history, ("SELECT count(*) FROM streak_runs r JOIN activity a ON a.solved=0 "
                    "JOIN progress p USING(puzzle_id) WHERE r.started_at=" + std::to_string(startedAt) +
                    " AND r.ended_at=" + std::to_string(timestamp) + " AND r.ended_day=" + std::to_string(day+1) +
                    " AND r.ended_at=a.attempted_at AND r.ended_day=a.local_day "
                    "AND a.attempted_at=p.last_attempt AND a.rated=0").c_str()) == 1,
                  "Finishing a run shares the attempt instant across run, calendar and progress rows");
            check(activity.streakBestEver == 1 && activity.streakBest7 == 1 &&
                  activity.streakBest30 == 1 && activity.streakBest365 == 1 &&
                  history.playerRating().rating == rating.rating,
                  "Activity exposes finished rolling-period and all-time Puzzle Streak records");
            controller.update(Action::Confirm, 0); // Dismiss is the safe default.
            check(!controller.streakResultVisible() && controller.puzzleStreakScore() == 1,
                  "Dismissing results retains the final sidebar score");
            sql(history, ("UPDATE streak_runs SET ended_day=" + std::to_string(day-10)).c_str());
            controller.update(Action::Next, 0);
            check(controller.streakActive() && controller.puzzleStreakScore() == 0,
                  "Next starts a fresh ladder after dismissed results");
            solveCurrent(controller);
            controller.update(Action::None, 1000); settle(controller);
            failCurrent(controller);
            check(controller.streakResultVisible() && controller.puzzleStreakScore() == 1 &&
                  controller.streakRecord() == StreakRecord::None && controller.streakPreviousBest() == 1,
                  "An empty 7-day window does not turn an ordinary run into a weekly record");
            controller.update(Action::Confirm, 0);
            controller.update(Action::Next, 0);
            solveCurrent(controller);
            controller.update(Action::None, 1000); settle(controller);
            solveCurrent(controller);
            bool ladderComplete = true;
            if (!controller.streakResultVisible()) {
                ladderComplete = false;
                controller.update(Action::None, 1000); settle(controller);
                failCurrent(controller);
            }
            check(controller.streakResultVisible() && controller.streakResultOutcome() ==
                  (ladderComplete ? StreakOutcome::Completed : StreakOutcome::Mistake) &&
                  controller.puzzleStreakScore() == 2 &&
                  controller.streakRecord() == StreakRecord::AllTime && controller.streakPreviousBest() == 1,
                  "Only the broadest qualifying record is announced, with its previous best");
            check(!controller.streakStandingBest() && controller.streakBestPeriod() == StreakRecord::None &&
                  streakResultRecords(controller.streakRecord(), controller.streakPreviousBest(),
                      controller.streakBestPeriod(), controller.streakStandingBest()) == "Previous all-time best: 1",
                  "Beating every record shows only the beaten record, without inventing a next target");
        }
        check(streakResultRecords(StreakRecord::Day, 5, StreakRecord::Week, 8) ==
                  "Previous daily best: 5, 7-day best: 8" &&
              streakResultRecords(StreakRecord::None, {}, StreakRecord::Month, 8) == "30-day best: 8" &&
              streakResultRecords(StreakRecord::None, {}, StreakRecord::None, {}).empty(),
              "Result record text labels both records on one line and omits absent records");
        for (const int baseline : {0, 10, 15, 20}) {
            const auto day = calendarDay(2026, 11, 5);
            ProgressStore history(":memory:", [] { return localTimestamp(2026, 11, 5); });
            history.setPracticeMode(PracticeMode::Streak);
            std::vector<std::string> ladder;
            for (int i = 0; i < 15; ++i) ladder.push_back("past" + std::to_string(i));
            ladder.push_back("00sHx");
            history.startStreak(ladder);
            // A broad standing record prevents a broader congratulations.
            sql(history, ("INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(0,0," +
                std::to_string(day-1) + ",30,0),(0,0," + std::to_string(day+1) + ",40,0)").c_str());
            if (baseline > 0)
                sql(history, ("INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(0,0," +
                    std::to_string(day) + "," + std::to_string(baseline) + ",0)").c_str());
            check(history.streakRecords(day).day == static_cast<size_t>(baseline),
                  "Daily best includes only runs ending on the exact local day");
            sql(history, "UPDATE active_streak SET position=15,score=15");
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller); failCurrent(controller);
            check(controller.streakRecord() == (baseline == 10 ? StreakRecord::Day : StreakRecord::None),
                  "Daily congratulations require beating a positive standing daily record, not tying or establishing it");
            check(controller.streakPreviousBest() == static_cast<size_t>(baseline == 0 ? 40 : baseline),
                  "Daily result uses the previous daily score, with broader records as fallback");
            if (baseline == 10)
                check(controller.streakStandingBest() == 40 && controller.streakBestPeriod() == StreakRecord::AllTime &&
                      streakResultRecords(controller.streakRecord(), controller.streakPreviousBest(),
                          controller.streakBestPeriod(), controller.streakStandingBest()) ==
                          "Previous daily best: 10, all-time best: 40",
                      "Congratulations include the nearest standing record with the broadest tied label");
            if (baseline >= 15)
                check(controller.streakBestPeriod() == StreakRecord::Day,
                      "Daily best offers the closest unbeaten target");
            check(history.activity(day).streakBestEver == 40,
                  "Daily result tracking leaves Activity's existing record periods unchanged");
        }
        for (const auto period : {StreakRecord::Week, StreakRecord::Month, StreakRecord::Year, StreakRecord::AllTime}) {
            const auto day = calendarDay(2026, 11, 5);
            ProgressStore history(":memory:", [] { return localTimestamp(2026, 11, 5); });
            history.setPracticeMode(PracticeMode::Streak);
            std::vector<std::string> ladder;
            for (int i = 0; i < 15; ++i) ladder.push_back("past" + std::to_string(i));
            ladder.push_back("00sHx");
            history.startStreak(ladder);
            sql(history, "UPDATE active_streak SET position=15,score=15");
            const int olderAge = period == StreakRecord::Week ? 10 : period == StreakRecord::Month ? 50 : 400;
            sql(history, ("INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(0,0," +
                std::to_string(day-1) + ",20,0)").c_str());
            if (period != StreakRecord::AllTime)
                sql(history, ("INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(0,0," +
                    std::to_string(day-olderAge) + ",30,0)").c_str());
            PuzzleStore catalog(history, argv[1]); PuzzleController controller(history, catalog);
            settle(controller); failCurrent(controller);
            check(controller.streakRecord() == StreakRecord::None && controller.streakPreviousBest() == 20 &&
                  controller.streakBestPeriod() == period,
                  "Unbeaten target is the closest standing score with the broadest tied period");
            check(controller.streakStandingBest() == 20 &&
                  streakResultRecords(controller.streakRecord(), controller.streakPreviousBest(), period,
                      controller.streakStandingBest()).find("20") != std::string::npos,
                  "Non-record results present the closest standing record");
        }
        {
            Fixture fixture(argv[1]);
            const auto day = calendarDay(2026, 11, 5);
            std::string expected;
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string());
                const auto ladder = catalog.selectStreak();
                check(ladder.size() >= 2, "Resume fixture has two streak puzzles");
                std::vector<std::string> ids;
                for (const auto& record : ladder) ids.push_back(record.puzzle.id);
                expected = ids[1];
                history.startStreak(ids);
                history.recordStreakPuzzle(ids[0], true, day, false);
                history.setPracticeMode(PracticeMode::Streak);
            }
            PuzzleController resumed(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
            check(resumed.streakActive() && resumed.puzzleStreakScore() == 1 &&
                  resumed.game().puzzle().id == expected,
                  "Relaunch resumes the saved fixed ladder at the beginning of its current puzzle");
        }
        {
            Fixture fixture(argv[1]);
            const auto day = calendarDay(2026, 11, 5);
            {
                ProgressStore history(fixture.history.string());
                history.recordRated("day-seed", true, 1500, day - 1);
                const auto rating = history.playerRating();
                history.startStreak({"fresh-one", "fresh-two", "fresh-one", "failed", "failed", "fresh-three"});
                history.recordStreakPuzzle("fresh-one", true, day, false);
                check(history.hotStreak().length == 2 && history.hotStreak().lastSolvedDay == day,
                      "A first-ever Puzzle Streak solve extends yesterday's Day streak");
                history.recordStreakPuzzle("fresh-two", true, day, false);
                check(history.hotStreak().length == 2,
                      "Multiple Puzzle Streak solves on one day count only once");
                history.recordStreakPuzzle("fresh-one", true, day + 1, false);
                history.recordStreakPuzzle("failed", false, day + 1, false);
                check(history.hotStreak().length == 2 && history.hotStreak().lastSolvedDay == day,
                      "Repeat solves and failed Puzzle Streak attempts do not extend Day streak");
                history.skipStreakPuzzle();
                history.recordStreakPuzzle("failed", true, day + 1, false);
                check(history.hotStreak().lastSolvedDay == day,
                      "Solving a previously failed Puzzle Streak puzzle does not extend Day streak");
                history.recordStreakPuzzle("fresh-three", true, day + 2, true, StreakOutcome::Completed);
                check(history.hotStreak().length == 1 && history.hotStreak().lastSolvedDay == day + 2,
                      "A fresh Puzzle Streak solve after a missed day starts a new Day streak");
                const auto after = history.playerRating();
                check(after.rating == rating.rating && after.rd == rating.rd &&
                      after.volatility == rating.volatility && after.calibrating == rating.calibrating,
                      "Puzzle Streak Day streak updates leave all rating and calibration fields unchanged");
            }
            ProgressStore reopened(fixture.history.string());
            check(reopened.hotStreak().length == 1 && reopened.hotStreak().lastSolvedDay == day + 2,
                  "Puzzle Streak Day streak updates persist across history reopen");
        }
        {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore catalog(history, fixture.catalog.string());
            const auto ladder = catalog.selectStreak();
            check(ladder.size() >= 2, "Mode-change fixture has at least two streak puzzles");
            history.startStreak({ladder[0].puzzle.id, ladder[1].puzzle.id});
            history.setPracticeMode(PracticeMode::Streak);
            PuzzleController controller(history, catalog);
            solveCurrent(controller);
            controller.update(Action::None, 1000); settle(controller);
            controller.update(Action::CyclePracticeMode, 0); // Confirm End streak in Options.
            check(!controller.streakActive() && !history.activeStreak() &&
                  scalar(history, "SELECT count(*) FROM streak_runs WHERE score=1 AND outcome=2") == 1,
                  "Changing mode finalizes the resumed run exactly once");
            controller.update(Action::CyclePracticeMode, 0); // No mistakes: Regular -> Streak, same Options visit.
            check(controller.leaveOptions() && controller.streakActive() && history.activeStreak() &&
                  history.activeStreak()->position == 0 && controller.puzzleStreakScore() == 0,
                  "Re-selecting Streak before closing Options starts a fresh live ladder");
            check(!controller.leaveOptions(), "Closing Options without a mode change retains a live run");
            solveCurrent(controller);
            check(history.activeStreak() && history.activeStreak()->score == 1,
                  "The replacement run records its first solve");
            const auto first = controller.game().puzzle().id;
            controller.update(Action::None, 1000); settle(controller);
            check(controller.game().puzzle().id != first && controller.streakActive() &&
                  !controller.game().state().session.solved,
                  "The replacement run automatically advances after its first solve");
        }
        {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore catalog(history, fixture.catalog.string());
            PuzzleController controller(history, catalog);
            const auto regular = controller.game().puzzle().id;
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && controller.streakActive(), "Start streak from Regular practice");
            controller.update(Action::CyclePracticeMode, 0);
            check(controller.leaveOptions() && !controller.streaking() && !history.activeStreak() &&
                  controller.game().puzzle().id == regular,
                  "Abandoning a streak and choosing Regular restores the suspended regular board");
        }
        for (const bool missingTail : {false, true}) for (const bool saveFailure : {false, true}) {
            ProgressStore history(":memory:");
            history.setPracticeMode(PracticeMode::Streak);
            history.startStreak({"00sHx", missingTail ? "missing-streak-tail" : "00sHx"});
            PuzzleStore catalog(history, argv[1]);
            PuzzleController controller(history, catalog);
            if (saveFailure)
                sql(history, "CREATE TRIGGER fail_streak_save BEFORE INSERT ON activity "
                             "BEGIN SELECT RAISE(ABORT,'streak save failed'); END");
            check(solveSoundEvents(controller) == 1 && controller.streakActive() &&
                  !controller.deferStreakEvaluation(),
                  "A nonfinal solve enters the live advancement wait, even after a save failure");
            check(controller.historyWarning().empty() != saveFailure,
                  "A failed streak save warns without blocking the phase transition");
            const auto board = controller.game().state().session.board.getFen();
            const auto delay = controller.nextVisualDelay(0, 0);
            const auto changes = sqlite3_total_changes(history.handle());
            check(delay && *delay > 1 && *delay <= 1000, "Waiting streak has one advancement deadline");
            check(!controller.update(Action::Next, 0).redraw && !controller.update(Action::Retry, 0).redraw &&
                  controller.game().state().session.board.getFen() == board &&
                  controller.nextVisualDelay(0, 0) == delay && sqlite3_total_changes(history.handle()) == changes,
                  "Next and Retry cannot replace a solved waiting puzzle or reset its deadline");
            controller.update(Action::None, *delay - 1);
            check(controller.streakActive() && controller.game().state().session.solved &&
                  controller.nextVisualDelay(0, 0) == std::optional<double>(1),
                  "Advancement cannot fire before its deadline");
            controller.update(Action::None, 1);
            if (!missingTail) {
                check(controller.streakActive() && !controller.game().state().session.solved &&
                      !controller.deferStreakEvaluation(), "The deadline loads the next live puzzle");
                check(solveSoundEvents(controller) == 1,
                      "The final solve celebrates once before pending results become visible");
            }
            check(!controller.streakActive() && controller.streakResultVisible() &&
                  controller.deferStreakEvaluation() && !controller.nextVisualDelay(0, 0) &&
                  controller.streakResultOutcome() == StreakOutcome::Completed &&
                  controller.puzzleStreakScore() == (missingTail ? 1u : 2u),
                  "Final solves and missing remaining entries both finish into idle results");
            if (!saveFailure)
                check(!history.activeStreak() && scalar(history, "SELECT count(*) FROM streak_runs") == 1,
                      "Exhaustion finalizes the persisted run exactly once");
            controller.update(Action::Cancel, 0);
            const auto finishedChanges = sqlite3_total_changes(history.handle());
            for (int i = 0; i < 3; ++i) {
                check(!controller.update(Action::None, 1000).cleanSolveLanded,
                      "An ended run cannot repeat the final celebration");
                controller.finish();
            }
            check(!controller.streakActive() && !controller.streakResultVisible() &&
                  !controller.deferStreakEvaluation() && !controller.nextVisualDelay(0, 0) &&
                  sqlite3_total_changes(history.handle()) == finishedChanges,
                  "Dismissal consumes pending results without reviving the run or retrying saves");
        }
        {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore catalog(history, fixture.catalog.string());
            history.startStreak({catalog.selectStreak().front().puzzle.id});
            history.setPracticeMode(PracticeMode::Streak);
            PuzzleController controller(history, catalog);
            solveCurrent(controller);
            check(!controller.streakActive() && !history.activeStreak() && controller.streakResultVisible() &&
                  controller.streakResultOutcome() == StreakOutcome::Completed &&
                  scalar(history, "SELECT count(*) FROM streak_runs WHERE score=1 AND outcome=1") == 1,
                  "Solving the final ladder entry completes the run and opens results");
            controller.update(Action::Confirm, 0); // Dismiss is selected by default.
            check(!controller.streakResultVisible() && !controller.streakActive() &&
                  controller.game().state().session.solved && controller.puzzleStreakScore() == 1,
                  "Dismissing completed results retains the final board and score");
            controller.update(Action::Confirm, 0);
            check(controller.streakResultVisible() && !controller.streakActive() && !history.activeStreak() &&
                  controller.streakResultChoice() == StreakResultChoice::Dismiss,
                  "Confirm on a completed, dismissed streak asks before starting a new run");
            check(!controller.update(Action::Left, 0).redraw &&
                  controller.streakResultChoice() == StreakResultChoice::Dismiss,
                  "Left keeps the default Stay here button selected");
            check(controller.update(Action::Right, 0).redraw &&
                  controller.streakResultChoice() == StreakResultChoice::NewStreak,
                  "Right selects the New streak button");
            check(!controller.update(Action::Right, 0).redraw,
                  "Right does not wrap or redraw at the last button");
            check(controller.update(Action::Left, 0).redraw &&
                  controller.streakResultChoice() == StreakResultChoice::Dismiss,
                  "Left returns to Stay here");
            controller.update(Action::Right, 0);
            controller.update(Action::Confirm, 0);
            check(controller.streakActive() && history.activeStreak() && controller.puzzleStreakScore() == 0 &&
                  !controller.game().state().session.solved,
                  "Explicit New streak confirmation starts a fresh run");
        }
        for (const bool restart : {false, true}) {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore catalog(history, fixture.catalog.string());
            history.setPracticeMode(PracticeMode::Streak);
            PuzzleController controller(history, catalog);
            failCurrent(controller);
            check(controller.streakResultVisible() && !controller.streakActive() && !history.activeStreak(),
                  "A mistake ends the run before offering to stay on the puzzle");
            controller.update(Action::Confirm, 0); // Stay here.
            const auto failed = controller.game().puzzle().id;
            const auto events = scalar(history, "SELECT count(*) FROM activity");
            if (restart) { controller.update(Action::Retry, 0); settle(controller); }
            solveCurrent(controller);
            controller.update(Action::None, 1500);
            check(controller.game().puzzle().id == failed && !controller.streakActive() &&
                  !history.activeStreak() && !controller.nextVisualDelay(0, 0) &&
                  scalar(history, "SELECT count(*) FROM activity") == events,
                  "Solving an ended streak puzzle, with or without Restart, never revives or records the run");
            controller.update(Action::Confirm, 0);
            check(controller.streakResultVisible() && controller.streakResultChoice() == StreakResultChoice::Dismiss &&
                  !history.activeStreak(), "Confirm after exploration reopens the safe-default new-streak dialog");
            controller.update(Action::Confirm, 0); // Stay here again.
            check(!controller.streakResultVisible() && controller.game().puzzle().id == failed &&
                  controller.game().state().session.solved && !history.activeStreak(),
                  "Stay here retains the solved board without starting a run");
            controller.update(Action::Confirm, 0);
            controller.update(Action::Cancel, 0);
            check(!controller.streakResultVisible() && !history.activeStreak(),
                  "Cancel also stays on the solved board");
            controller.update(Action::Confirm, 0);
            controller.update(Action::Right, 0);
            controller.update(Action::Confirm, 0);
            check(controller.streakActive() && history.activeStreak() && controller.puzzleStreakScore() == 0 &&
                  !controller.game().state().session.solved,
                  "Choosing New streak after exploring a failed puzzle starts a fresh ladder");
        }
        {
            // A crash between skipping the final ladder entry and run
            // finalization persists position==size. Reopening must recover by
            // finalizing the run, never reject the whole history.
            Fixture fixture(argv[1]);
            const auto day = calendarDay(2026, 11, 5);
            {
                ProgressStore history(fixture.history.string());
                PuzzleStore catalog(history, fixture.catalog.string());
                const auto ladder = catalog.selectStreak();
                check(ladder.size() >= 2, "Recovery fixture has two streak puzzles");
                std::vector<std::string> ids;
                for (const auto& record : ladder) ids.push_back(record.puzzle.id);
                history.startStreak(ids);
                history.recordStreakPuzzle(ids[0], true, day, false);
                sql(history, "UPDATE active_streak SET position=2 WHERE id=1");
            }
            const auto recoveredAt = localTimestamp(2026, 11, 6, 0);
            ProgressStore reopened(fixture.history.string(), [=] { return recoveredAt; });
            check(!reopened.activeStreak() &&
                  scalar(reopened, ("SELECT count(*) FROM streak_runs WHERE score=1 AND outcome=1 AND ended_at=" +
                      std::to_string(recoveredAt) + " AND ended_day=" + std::to_string(day+1)).c_str()) == 1 &&
                  reopened.practiceMode() == PracticeMode::Regular,
                  "Startup recovery stamps the finished run and its local day from the same clock");
        }
        {
            Fixture fixture(argv[1]);
            ProgressStore history(fixture.history.string());
            PuzzleStore all(history, fixture.catalog.string());
            std::optional<PuzzleCursor> cursor;
            while (auto record = all.next(cursor, false)) {
                history.recordRated(record->puzzle.id, false, std::stod(record->puzzle.rating));
                cursor = record->cursor;
            }
            PuzzleController regular(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
            check(!regular.reviewing() && regular.status().find("Pool exhausted") != std::string::npos,
                  "Exhausted regular catalog starts with random retry and warning");
            nextPuzzle(regular);
            check(regular.status().find("Pool exhausted") == std::string::npos,
                  "Repeated exhausted draws do not repeat warning");
            history.setPracticeMode(PracticeMode::Review);
            history.setReviewHorizon(ReviewHorizon::All);
            PuzzleController review(fixture.catalog.string(), fixture.history.string(), AppOptions().filter);
            check(review.reviewing() && review.reviewCount() == 10, "Review starts independently of exhausted regular pool and counts distinct puzzles");
            sql(history, "DELETE FROM activity");
            review.leaveOptions();
            check(!review.reviewing() && review.practiceMode() == PracticeMode::Regular &&
                  review.status().find("No failed puzzles") != std::string::npos,
                  "Empty review returns to regular practice with a notice");
            nextPuzzle(review);
            check(!review.reviewing(), "Next after empty review uses regular selection");
        }
        std::cout << "SDL-free controller regressions passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

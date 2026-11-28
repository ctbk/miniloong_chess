#pragma once
#include "animation.hpp"
#include "input.hpp"
#include "engine_feedback.hpp"
#include <array>
#include <utility>

namespace pocket {
enum class Action {
    None,
    Up,
    Down,
    Left,
    Right,
    UpLeft,
    UpRight,
    DownLeft,
    DownRight,
    Confirm,
    Cancel,
    Next,
    Retry,
    Quit,
    ShowSolution,
    CycleDifficulty,
    More,
    CycleActivity,
    PreviousActivityTab,
    NextActivityTab,
    CycleSelectionMode,
    FocusLost,
    CycleWrongMove,
    CyclePracticeMode,
    CycleReviewHorizon,
    PreviousSelectionMode,
    PreviousWrongMove,
    PreviousPracticeMode,
    PreviousReviewHorizon,
    ExplanationReady,
    ExplanationPresented,
    SuspendPlayOn,
    ResumePlayOn
};
enum class WrongMoveMode { TakeBack, Explain, PlayOn };
inline const char* wrongMoveLabel(WrongMoveMode mode) {
    return mode == WrongMoveMode::TakeBack  ? "Take back"
           : mode == WrongMoveMode::Explain ? "Evaluation + takeback"
                                            : "Evaluation & Play on";
}
enum class SolutionDialog { Closed, Cancel, Hint, Solution };
enum class NextPuzzleDialog { Closed, KeepSolving, NextPuzzle };
enum class MoveFeedback { None, Correct, Wrong };
struct SolutionOption {
    SolutionDialog choice;
    const char* label;
};
Action directionAction(DirectionStep step);
DirectionStep actionDirection(Action action);

struct UpdateResult {
    bool redraw = false;
    Action navigation = Action::None;
    unsigned movesLanded = 0;
    bool cleanSolveLanded = false;
    bool streakMistakeLanded = false; // Controller-only: first wrong-move landing that ends a live run.
};
struct ExplanationRequest {
    std::string decisionFen, solutionMove, wrongMove;
};
struct PlayOn {
    explicit PlayOn(const chess::Board& position) : board(position) {}
    chess::Board board;
    Animations animations;
    bool engineFailed = false;
    bool assessing = true;
    bool suspended = false;
    std::string mistake;
};

struct GameState {
    explicit GameState(const Puzzle& puzzle) : session(puzzle) {}
    Session session;
    Animations animations;
    RejectedMove rejected;
    int x = 4, y = 4, selected = -1, promotion = 0, solvedSquare = -1, hintSquare = -1;
    bool white = true, cursorVisible = false, choosing = false, opening = true;
    // Attempted means resolved: completion, mistake, solution assistance, or skip.
    bool running = true, attempted = false, assisted = false, solutionVisible = false, mistaken = false;
    bool statusInHeadline = false;
    bool pickedRandom = false;
    SolutionDialog solutionDialog = SolutionDialog::Closed;
    MoveFeedback moveFeedback = MoveFeedback::None;
    WrongMoveMode wrongMoveMode = WrongMoveMode::TakeBack;
    std::string status;
    std::optional<EngineFeedback> engineFeedback;
    std::optional<PlayOn> playOn;
};

// The complete game model: no SDL, renderer, storage, or wall clock dependency.
// Adapters send event actions with dt == 0. Elapsed time enters separately as
// update(Action::None, dt) ticks; menus intentionally pause model time.
class Game : private GameState {
  public:
    explicit Game(const Puzzle& puzzle, WrongMoveMode mode = WrongMoveMode::TakeBack, bool random = false)
        : GameState(puzzle) {
        wrongMoveMode = mode;
        pickedRandom = random;
        resetPresentation();
    }
    void load(const Puzzle& puzzle, bool random = false);
    UpdateResult update(Action action, double dt);
    const GameState& state() const { return *this; }
    bool busy() const {
        return animations.active() || rejected.active() ||
               (playOn && !playOn->suspended &&
                (playOn->assessing || playOn->animations.active() || opponentPosition().has_value()));
    }
    std::optional<std::string> opponentPosition() const;
    UpdateResult receiveOpponentMove(const std::string& fen, const std::string& move);
    const chess::Board& inputBoard() const { return playOn ? playOn->board : session.board; }
    const chess::Board& displayedBoard() const {
        if (playOn)
            return playOn->animations.board(playOn->board);
        if (rejected.waiting() && rejected.after)
            return *rejected.after;
        return animations.board(session.board);
    }
    std::optional<int> checkHaloSquare() const {
        // Never carry check decoration across puzzle navigation or flash it on
        // the incoming FEN while the opponent's setup move is being presented.
        if (opening || checkHaloCleared_)
            return std::nullopt;
        const auto& board = displayedBoard();
        return board.inCheck() ? std::optional<int>{board.kingSq(board.sideToMove()).index()} : std::nullopt;
    }
    std::optional<double> nextVisualDelay(double sinceUpdate, double sinceDraw) const;
    int atCursor() const { return white ? (7 - y) * 8 + x : y * 8 + 7 - x; }
    const Puzzle& puzzle() const { return session.puzzle; }
    bool successfulAttempt() const { return session.solved && !assisted && !mistaken; }
    bool finalMoveLanded() const { return session.solved && !animations.active(); }
    bool themesVisible() const { return finalMoveLanded() && !busy(); }
    bool puzzleRatingVisible() const { return !pickedRandom || mistaken || finalMoveLanded(); }
    std::optional<int> successBadgeSquare() const {
        return successfulAttempt() && finalMoveLanded() && solvedSquare >= 0 ? std::optional<int>{solvedSquare}
                                                                             : std::nullopt;
    }
    // Read the settled board, never a future position during a move animation.
    std::optional<int> mateBadgeSquare() const {
        if (animations.active() || rejected.active() || (playOn && playOn->animations.active()))
            return std::nullopt;
        const auto& board = inputBoard();
        chess::Movelist moves;
        chess::movegen::legalmoves(moves, board);
        return board.inCheck() && moves.empty() ? std::optional<int>{board.kingSq(board.sideToMove()).index()}
                                                : std::nullopt;
    }
    std::string sidebarHeadline() const;
    std::vector<std::string> remainingSolution() const;
    std::optional<ExplanationRequest> explanationPositions() const;
    UpdateResult receiveEngineFeedback(EngineFeedback feedback);

    inline static const std::string promotions = "qrbn";
    inline static constexpr std::array<SolutionOption, 3> solutionOptions{{{SolutionDialog::Cancel, "Keep solving"},
                                                                           {SolutionDialog::Hint, "Hint"},
                                                                           {SolutionDialog::Solution, "Solution"}}};

  private:
    UpdateResult updateImpl(Action action, double dt);
    unsigned moveLandings_ = 0;
    bool checkHaloCleared_ = false;
    void resetPresentation();
    // Callers must first validate the destination against inputBoard().
    void submit(const std::string& uci);
    void showNextSolutionMove();
    void rewindSolution();
};
} // namespace pocket

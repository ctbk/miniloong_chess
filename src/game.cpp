#include "game.hpp"

namespace pocket {
DirectionStep actionDirection(Action action) {
    switch (action) {
    case Action::Up:
        return {0, -1};
    case Action::Down:
        return {0, 1};
    case Action::Left:
        return {-1, 0};
    case Action::Right:
        return {1, 0};
    case Action::UpLeft:
        return {-1, -1};
    case Action::UpRight:
        return {1, -1};
    case Action::DownLeft:
        return {-1, 1};
    case Action::DownRight:
        return {1, 1};
    default:
        return {};
    }
}
Action directionAction(DirectionStep step) {
    if (step.y < 0)
        return step.x < 0 ? Action::UpLeft : step.x > 0 ? Action::UpRight : Action::Up;
    if (step.y > 0)
        return step.x < 0 ? Action::DownLeft : step.x > 0 ? Action::DownRight : Action::Down;
    return step.x < 0 ? Action::Left : step.x > 0 ? Action::Right : Action::None;
}

void Game::load(const Puzzle& puzzle, bool random) {
    session = Session(puzzle);
    pickedRandom = random;
    resetPresentation();
}
void Game::resetPresentation() {
    checkHaloCleared_ = false;
    white = session.board.sideToMove() == chess::Color::WHITE;
    x = y = white ? 4 : 3;
    selected = solvedSquare = hintSquare = -1;
    promotion = 0;
    cursorVisible = choosing = attempted = assisted = solutionVisible = mistaken = false;
    solutionDialog = SolutionDialog::Closed;
    moveFeedback = MoveFeedback::None;
    engineFeedback.reset();
    playOn.reset();
    opening = running = true;
    status.clear();
    statusInHeadline = false;
    animations.startPuzzle(puzzle());
    rejected.clear();
}

std::vector<std::string> Game::remainingSolution() const {
    return {puzzle().moves.begin() + std::min(session.ply, puzzle().moves.size()), puzzle().moves.end()};
}

std::string Game::sidebarHeadline() const {
    if (playOn) {
        if (playOn->engineFailed)
            return "Engine unavailable";
        const auto outcome = playOn->board.isGameOver();
        if (outcome.first == chess::GameResultReason::CHECKMATE)
            return "Play on: Checkmate";
        if (outcome.second != chess::GameResult::NONE)
            return "Play on: Draw";
        return (playOn->board.sideToMove() == chess::Color::WHITE) == white ? "Play on: Your move"
                                                                            : "Stockfish thinking";
    }
    if (opening)
        return "Opponent's move";
    if (session.solved && !busy())
        return successfulAttempt() ? "Solved!" : "Completed";
    if (solutionVisible)
        return "Solution shown";
    if (moveFeedback == MoveFeedback::Correct)
        return "Correct, keep going";
    if (moveFeedback == MoveFeedback::Wrong)
        return "Try another move";
    return white ? "White to move" : "Black to move";
}

std::optional<double> Game::nextVisualDelay(double sinceUpdate, double sinceDraw) const {
    if (playOn && playOn->suspended)
        return {};
    if (solutionDialog != SolutionDialog::Closed)
        return {};
    if (rejected.waiting()) {
        if (rejected.explanationReady && !rejected.explanationPresented)
            return std::max(0.0, 16.0 - sinceDraw);
        if (!rejected.explanationPresented)
            return {};
        return std::max(0.0, rejected.explanationRemaining - sinceUpdate);
    }
    if (rejected.active())
        return std::max(0.0, 16.0 - sinceDraw);
    const auto* animation = playOn ? playOn->animations.current() : animations.current();
    if (!animation)
        return {};
    if (animation->elapsed < 0)
        return std::max(0.0, -animation->elapsed - sinceUpdate);
    if (animation->elapsed >= MoveAnimation::duration)
        return std::max(0.0, MoveAnimation::duration + MoveAnimation::pause - animation->elapsed - sinceUpdate);
    return std::max(0.0, 16.0 - sinceDraw);
}

std::optional<ExplanationRequest> Game::explanationPositions() const {
    if (playOn && playOn->assessing)
        return ExplanationRequest{session.board.getFen(), puzzle().moves.at(session.ply), playOn->mistake};
    if (!rejected.awaitExplanation || rejected.explanationReady || !rejected.after)
        return {};
    return ExplanationRequest{session.board.getFen(), puzzle().moves.at(session.ply), rejected.uci};
}
UpdateResult Game::receiveEngineFeedback(EngineFeedback feedback) {
    const auto request = explanationPositions();
    if (!request || feedback.decisionFen != request->decisionFen || feedback.solutionMove != request->solutionMove ||
        feedback.wrongMove != request->wrongMove)
        return {};
    engineFeedback = std::move(feedback);
    if (playOn) {
        playOn->assessing = false;
        return {true};
    }
    return update(Action::ExplanationReady, 0);
}
std::optional<std::string> Game::opponentPosition() const {
    if (!playOn || playOn->suspended || playOn->assessing || playOn->engineFailed || playOn->animations.active() ||
        playOn->board.isGameOver().second != chess::GameResult::NONE ||
        (playOn->board.sideToMove() == chess::Color::WHITE) == white)
        return {};
    return playOn->board.getFen();
}
UpdateResult Game::receiveOpponentMove(const std::string& fen, const std::string& move) {
    if (opponentPosition() != std::optional<std::string>(fen))
        return {};
    try {
        const auto legal = legalMove(playOn->board, move);
        playOn->animations.add(playOn->board, move);
        playOn->board.makeMove(legal);
    } catch (const std::exception&) {
        playOn->engineFailed = true;
    }
    return {true};
}
void Game::submit(const std::string& uci) {
    if (playOn) {
        playOn->animations.add(playOn->board, uci);
        playOn->board.makeMove(legalMove(playOn->board, uci));
        if (choosing)
            playOn->animations.advance(MoveAnimation::duration, &moveLandings_);
        selected = -1;
        choosing = false;
        status.clear();
        statusInHeadline = false;
        return;
    }
    const auto before = session.board;
    const auto ply = session.ply;
    if (session.play(uci)) {
        moveFeedback = MoveFeedback::Correct;
        hintSquare = -1; // A piece hint belongs only to this unchanged position.
        if (session.solved)
            attempted = true;
        rejected.clear();
        animations.add(before, uci);
        if (session.ply > ply + 1) {
            auto replyBoard = before;
            replyBoard.makeMove(legalMove(replyBoard, uci));
            animations.add(replyBoard, puzzle().moves.at(ply + 1));
        }
        // The promotion preview is already on its destination. Commit it without
        // replaying the pawn's travel; retain the pause before any opponent reply.
        if (choosing)
            animations.advance(MoveAnimation::duration, &moveLandings_);
        status = session.solved ? (successfulAttempt() ? "Solved!" : "Completed") : "Correct, keep going";
        statusInHeadline = true;
        if (successfulAttempt())
            solvedSquare = chess::Square(uci.substr(2, 2)).index();
    } else {
        moveFeedback = MoveFeedback::Wrong;
        attempted = mistaken = true;
        status = "Try another move";
        statusInHeadline = true;
        engineFeedback.reset();
        if (wrongMoveMode == WrongMoveMode::PlayOn) {
            playOn.emplace(before);
            playOn->mistake = uci;
            playOn->animations.reset(animations.lastMove());
            playOn->animations.add(before, uci);
            playOn->board.makeMove(legalMove(before, uci));
            if (choosing)
                playOn->animations.advance(MoveAnimation::duration, &moveLandings_);
            hintSquare = -1;
            status.clear();
            statusInHeadline = false;
        } else {
            rejected.start(before, uci, wrongMoveMode == WrongMoveMode::Explain);
            if (choosing) {
                rejected.advance(MoveAnimation::duration);
                ++moveLandings_;
            }
        }
    }
    selected = -1;
    choosing = false;
}

void Game::showNextSolutionMove() {
    if (session.ply >= puzzle().moves.size())
        return;
    const auto& uci = puzzle().moves.at(session.ply);
    animations.add(session.board, uci);
    session.board.makeMove(legalMove(session.board, uci));
    ++session.ply;
    session.solved = session.ply == puzzle().moves.size();
    status = session.solved ? "Completed" : "Solution shown";
    statusInHeadline = true;
}

void Game::rewindSolution() {
    session = Session(puzzle());
    selected = solvedSquare = hintSquare = -1;
    promotion = 0;
    x = y = white ? 4 : 3;
    cursorVisible = choosing = false;
    moveFeedback = MoveFeedback::None;
    opening = true;
    rejected.clear();
    animations.startPuzzle(puzzle());
    status = "Solution shown";
    statusInHeadline = true;
    // Keep assistance and the recorded failed visit: this is navigation within
    // the demonstration, not a new attempt or a normal puzzle restart.
}

UpdateResult Game::update(Action action, double dt) {
    const bool wasFinal = finalMoveLanded();
    auto result = updateImpl(action, dt);
    if (result.navigation == Action::Next || result.navigation == Action::Retry)
        checkHaloCleared_ = true;
    result.movesLanded = std::exchange(moveLandings_, 0);
    result.cleanSolveLanded = !wasFinal && finalMoveLanded() && successfulAttempt() && action != Action::Next &&
                              action != Action::Quit && result.navigation == Action::None;
    return result;
}

UpdateResult Game::updateImpl(Action action, double dt) {
    if (action == Action::SuspendPlayOn || action == Action::ResumePlayOn) {
        if (playOn)
            playOn->suspended = action == Action::SuspendPlayOn;
        return {};
    }
    if (solutionDialog != SolutionDialog::Closed) {
        if (action == Action::Cancel || action == Action::FocusLost || action == Action::Quit) {
            solutionDialog = SolutionDialog::Closed;
            if (action == Action::Quit)
                running = false;
            return {true};
        }
        if (action == Action::Left || action == Action::Right) {
            const auto current = std::find_if(solutionOptions.begin(), solutionOptions.end(),
                                              [&](const auto& option) { return option.choice == solutionDialog; });
            const int index = static_cast<int>(current - solutionOptions.begin());
            const auto choice = solutionOptions[std::clamp(index + (action == Action::Right ? 1 : -1), 0,
                                                           static_cast<int>(solutionOptions.size()) - 1)]
                                    .choice;
            const bool changed = choice != solutionDialog;
            solutionDialog = choice;
            return {changed};
        }
        if (action == Action::Confirm) {
            const auto choice = solutionDialog;
            solutionDialog = SolutionDialog::Closed;
            if (choice != SolutionDialog::Cancel)
                attempted = assisted = true;
            if (choice == SolutionDialog::Hint) {
                hintSquare = chess::Square(puzzle().moves.at(session.ply).substr(0, 2)).index();
                // Restore the actual pawn when a promotion preview was covering
                // its source, so the hinted piece is visibly on the board.
                if (choosing) {
                    choosing = false;
                    selected = -1;
                }
                status = "Hint shown";
                statusInHeadline = false;
            } else if (choice == SolutionDialog::Solution) {
                solutionVisible = true;
                hintSquare = -1;
                cursorVisible = choosing = false;
                selected = -1;
                showNextSolutionMove();
            }
            return {true};
        }
        // Modal: H/Y, More, navigation, difficulty and diagonals cannot reveal,
        // move pieces, write preferences, or turn a clean visit into a failure.
        return {};
    }
    if (action == Action::FocusLost)
        return {};
    if (action == Action::CycleWrongMove || action == Action::PreviousWrongMove) {
        if (action == Action::PreviousWrongMove)
            wrongMoveMode = wrongMoveMode == WrongMoveMode::TakeBack ? WrongMoveMode::PlayOn
                            : wrongMoveMode == WrongMoveMode::PlayOn ? WrongMoveMode::Explain
                                                                     : WrongMoveMode::TakeBack;
        else
            wrongMoveMode = wrongMoveMode == WrongMoveMode::TakeBack  ? WrongMoveMode::Explain
                            : wrongMoveMode == WrongMoveMode::Explain ? WrongMoveMode::PlayOn
                                                                      : WrongMoveMode::TakeBack;
        return {true};
    }
    if (action == Action::ExplanationReady) {
        if (!rejected.awaitExplanation || rejected.explanationReady)
            return {};
        rejected.explanationReady = true;
        return {true};
    }
    if (action == Action::ExplanationPresented) {
        if (rejected.waiting() && rejected.explanationReady && !rejected.explanationPresented) {
            rejected.explanationPresented = true;
            rejected.explanationRemaining = RejectedMove::explanationDuration;
        }
        return {};
    }
    bool changed = animations.advance(dt, &moveLandings_);
    const bool rejectionLanding = rejected.remaining > MoveAnimation::duration;
    changed = rejected.advance(dt) || changed;
    if (rejectionLanding && rejected.remaining <= MoveAnimation::duration)
        ++moveLandings_;
    if (playOn && !playOn->suspended)
        changed = playOn->animations.advance(dt, &moveLandings_) || changed;
    if (opening && !animations.active())
        opening = false;
    if (session.solved && !busy() && engineFeedback) {
        engineFeedback.reset();
        changed = true;
    }
    if (action == Action::None)
        return {changed || (rejected.waiting() && rejected.explanationReady && !rejected.explanationPresented)};
    if (action == Action::Quit) {
        running = false;
        return {true};
    }
    if (action == Action::Next) {
        playOn.reset();
        selected = -1;
        choosing = false;
        engineFeedback.reset();
        hintSquare = -1;
        // Selection can be exhausted, leaving this model visible. Cancel every
        // presentation-only lock rather than relying on a subsequent load().
        rejected.clear();
        if (animations.active())
            animations.reset(animations.lastMove());
        opening = false;
        if (!session.solved) {
            attempted = mistaken = true;
            status = "Skipped (failed)";
            statusInHeadline = false;
        }
        return {true, action};
    }
    if (action == Action::Retry)
        return {true, action};
    if (busy() || (playOn && playOn->suspended))
        return {changed};
    if (playOn && (playOn->engineFailed || playOn->board.isGameOver().second != chess::GameResult::NONE))
        return {changed};
    if (action == Action::Confirm && session.solved)
        return {true, Action::Next};
    if (action == Action::ShowSolution && !playOn && !session.solved && !solutionVisible) {
        solutionDialog = SolutionDialog::Cancel;
        return {true};
    }
    const auto step = actionDirection(action);
    if (solutionVisible) {
        if (action == Action::Left) {
            rewindSolution();
            return {true};
        }
        const auto previousPly = session.ply;
        if (action == Action::Confirm || action == Action::Right)
            showNextSolutionMove();
        return {session.ply != previousPly};
    }
    if (step.x || step.y) {
        if (choosing) {
            if (action != Action::Left && action != Action::Right)
                return {};
            promotion = (promotion + step.x + 4) % 4;
            return {true};
        }
        if (!cursorVisible) {
            cursorVisible = true;
            return {true};
        }
        x = wrapBoardStep(x, step.x);
        y = wrapBoardStep(y, step.y);
        return {true};
    }
    if (action == Action::Cancel) {
        const bool deselected = selected >= 0 || choosing;
        bool replayed = false;
        if (!playOn && selected < 0 && session.ply == 1 && !session.solved) {
            animations.startPuzzle(puzzle());
            opening = true;
            cursorVisible = false;
            x = y = white ? 4 : 3;
            replayed = true;
        }
        selected = -1;
        choosing = false;
        return {changed || deselected || replayed};
    }
    if (action != Action::Confirm)
        return {changed};
    if (choosing) {
        submit(std::string(chess::Square(selected)) + std::string(chess::Square(atCursor())) + promotions[promotion]);
    } else if (cursorVisible && !session.solved) {
        const int dest = atCursor();
        if (selected == dest) {
            selected = -1;
            return {true};
        }
        const auto piece = inputBoard().at(chess::Square(dest));
        if (piece != chess::Piece::NONE && piece.color() == inputBoard().sideToMove()) {
            const bool selectionChanged = selected != dest || !status.empty();
            selected = dest;
            status.clear();
            statusInHeadline = false;
            return {changed || selectionChanged};
        } else if (selected >= 0) {
            if (!legalDestination(inputBoard(), selected, dest)) {
                const bool newFeedback = status != "Illegal move";
                status = "Illegal move";
                statusInHeadline = false;
                return {changed || newFeedback};
            }
            const std::string uci = std::string(chess::Square(selected)) + std::string(chess::Square(dest));
            const auto source = inputBoard().at(chess::Square(selected));
            if (source.type() == chess::PieceType::PAWN && (dest / 8 == 0 || dest / 8 == 7)) {
                choosing = true;
                promotion = 0;
                status.clear();
                statusInHeadline = false;
            } else
                submit(uci);
        } else
            return {changed};
    } else
        return {changed};
    if (session.solved && !busy())
        engineFeedback.reset();
    return {true};
}
} // namespace pocket

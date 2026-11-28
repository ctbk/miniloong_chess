#include "game.hpp"
#include "engine_coordinator.hpp"
#include <iostream>

using pocket::Action;
using pocket::Game;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void settle(Game& game) { while (game.busy()) game.update(Action::None, 16); }
void reveal(Game& game) {
    game.update(Action::ShowSolution, 0);
    check(game.state().solutionDialog == pocket::SolutionDialog::Cancel, "Reveal defaults to Cancel");
    game.update(Action::Right, 0); game.update(Action::Right, 0); game.update(Action::Confirm, 0);
}
void requestHint(Game& game) {
    game.update(Action::ShowSolution, 0); game.update(Action::Right, 0);
    check(game.state().solutionDialog == pocket::SolutionDialog::Hint, "Hint is the middle option");
    game.update(Action::Confirm, 0);
}
void go(Game& game, const std::string& square) {
    if (!game.state().cursorVisible) game.update(Action::Left, 0);
    const int file = square[0] - 'a', rank = square[1] - '1';
    const int x = game.state().white ? file : 7-file, y = game.state().white ? 7-rank : rank;
    while (game.state().x != x) game.update(game.state().x < x ? Action::Right : Action::Left, 0);
    while (game.state().y != y) game.update(game.state().y < y ? Action::Down : Action::Up, 0);
}
void move(Game& game, const std::string& uci) {
    go(game, uci.substr(0, 2)); game.update(Action::Confirm, 0);
    go(game, uci.substr(2, 2)); game.update(Action::Confirm, 0);
    if (uci.size() == 5) {
        while (Game::promotions[game.state().promotion] != uci[4]) game.update(Action::Right, 0);
        game.update(Action::Confirm, 0);
    }
    settle(game);
}
void enterPlayOn(Game& game, const std::string& wrong) {
    settle(game);
    game.update(Action::CycleWrongMove, 0); game.update(Action::CycleWrongMove, 0);
    const auto decision = game.state().session.board.getFen();
    go(game, wrong.substr(0, 2)); game.update(Action::Confirm, 0);
    go(game, wrong.substr(2, 2)); game.update(Action::Confirm, 0);
    const auto request = game.explanationPositions();
    check(request.has_value(), "Free-play fixture submits a legal wrong move");
    game.receiveEngineFeedback(pocket::buildEngineFeedback(decision, request->solutionMove, wrong, {}, {}));
    game.update(Action::None, 220);
}

int main() {
    try {
        const auto puzzles = pocket::loadPuzzles("data/sample.tsv");
        {
            const pocket::Puzzle mates[] = {
                {"white-mate", "6k1/8/5KQ1/8/8/8/8/8 b - - 0 1", "1500", "", {"g8h8", "g6g7"}},
                {"black-mate", "8/8/8/8/8/5kq1/8/6K1 w - - 0 1", "1500", "", {"g1h1", "g3g2"}}
            };
            for (const auto& puzzle : mates) {
                Game game(puzzle);
                check(!game.mateBadgeSquare(), "No mate badge during setup");
                check(game.displayedBoard().inCheck() && !game.checkHaloSquare(),
                      "Incoming setup hold hides check decoration for either color");
                game.update(Action::None, 300);
                check(!game.checkHaloSquare(), "Incoming setup travel cannot flash a check halo");
                settle(game);
                check(!game.checkHaloSquare(), "King escaping check clears halo on landing");
                const auto& uci = puzzle.moves.back();
                go(game, uci.substr(0, 2)); game.update(Action::Confirm, 0);
                go(game, uci.substr(2, 2)); game.update(Action::Confirm, 0);
                check(!game.mateBadgeSquare(), "Mate badge waits for mating move to land");
                check(!game.checkHaloSquare(), "Checking move does not show the future halo during travel");
                settle(game);
                const auto king = game.inputBoard().kingSq(game.inputBoard().sideToMove()).index();
                check(game.checkHaloSquare() == king, "Mating move lands with a halo under the losing king");
                check(game.mateBadgeSquare() == king && game.successBadgeSquare(),
                      "Both solving colors get a mate badge on the losing king alongside the solved tick");
                const auto outgoingFen = game.displayedBoard().getFen();
                check(game.update(Action::Retry, 0).navigation == Action::Retry, "Restart requests controller reload");
                check(!game.checkHaloSquare() && game.displayedBoard().getFen() == outgoingFen,
                      "Restart clears halo while the old pieces are still in place");
                game.load(puzzle);
                check(!game.checkHaloSquare(), "Restarted puzzle has no incoming setup halo");
                settle(game);
                check(!game.mateBadgeSquare(), "Restart clears mate badge");
                reveal(game); settle(game);
                check(game.mateBadgeSquare() == king && !game.successBadgeSquare(),
                      "Demonstration mate shows losing king badge without a solved tick");
                game.update(Action::Left, 0); settle(game);
                check(!game.mateBadgeSquare(), "Demo rewind clears mate badge");
                check(!game.checkHaloSquare(), "Rewinding and replaying the escape clears the mate halo");
                game.update(Action::Confirm, 0); settle(game);
                check(game.checkHaloSquare() == king, "Fresh check after rewind restores the halo");
                const auto completedFen = game.displayedBoard().getFen();
                check(game.update(Action::Confirm, 0).navigation == Action::Next && !game.checkHaloSquare() &&
                      game.displayedBoard().getFen() == completedFen,
                      "Completed-puzzle confirm clears halo before replacing the old pieces");
                game.load(puzzles.front());
                check(!game.mateBadgeSquare(), "Loading another puzzle clears mate badge");
                check(!game.checkHaloSquare(), "Next puzzle has no incoming setup halo");
            }
        }
        {
            const pocket::Puzzle checking{"check-only", "6k1/8/5KQ1/8/8/8/8/8 b - - 0 1", "1500", "", {"g8h8", "g6h6"}};
            Game game(checking); settle(game);
            move(game, "g6h6");
            check(game.checkHaloSquare() == chess::Square("h8").index() && !game.mateBadgeSquare(),
                  "Ordinary check shows a halo without a mate badge");

            const auto outgoingFen = game.displayedBoard().getFen();
            check(game.update(Action::Next, 0).navigation == Action::Next && !game.checkHaloSquare() &&
                  game.displayedBoard().getFen() == outgoingFen,
                  "Direct Next clears halo even if no replacement puzzle is available");

            Game rejected({"rejected-check", checking.fen, "1500", "", {"g8h8", "g6g7"}},
                          pocket::WrongMoveMode::Explain);
            settle(rejected);
            go(rejected, "g6"); rejected.update(Action::Confirm, 0);
            go(rejected, "h6"); rejected.update(Action::Confirm, 0);
            check(!rejected.checkHaloSquare(), "Rejected checking move has no premature destination halo");
            rejected.update(Action::None, 220);
            check(rejected.state().rejected.waiting() && rejected.checkHaloSquare() == chess::Square("h8").index(),
                  "Held rejected position shows its own check, not the unchanged puzzle board");
            check(!rejected.inputBoard().inCheck(), "Halo does not mutate the puzzle board");
        }
        {
            const pocket::Puzzle checkedStarts[] = {
                {"white-checked-start", "6k1/8/8/8/8/8/6r1/6K1 b - - 0 1", "1500", "", {"g2g3", "g1h1"}},
                {"black-checked-start", "6k1/6R1/8/8/8/8/8/6K1 w - - 0 1", "1500", "", {"g7g6", "g8h8"}}
            };
            for (const auto& puzzle : checkedStarts) {
                Game game(puzzle);
                game.update(Action::None, 519);
                check(!game.checkHaloSquare(), "No incoming check halo before setup landing");
                check(game.update(Action::None, 1).redraw, "Setup landing requests its own redraw");
                const auto king = game.inputBoard().kingSq(game.inputBoard().sideToMove()).index();
                check(game.checkHaloSquare() == king, "Setup landing reveals a genuine check on the incoming board");
                move(game, puzzle.moves.back());
                check(!game.checkHaloSquare(), "Escaping the incoming check removes its halo normally");
            }
        }
        {
            Game adjusted(puzzles.front());
            check(adjusted.puzzleRatingVisible(), "Adjust puzzles show rating immediately, including setup");
            Game random(puzzles.front(), pocket::WrongMoveMode::TakeBack, true);
            check(!random.puzzleRatingVisible(), "Random puzzle starts with a hidden rating");
            settle(random);
            go(random,"a2"); random.update(Action::Confirm,0);
            go(random,"a1"); random.update(Action::Confirm,0);
            check(!random.puzzleRatingVisible(), "Illegal destinations do not reveal random rating");
            random.update(Action::Cancel,0);
            move(random,"a2b3");
            check(random.state().mistaken && random.puzzleRatingVisible(), "Legal wrong move reveals random rating");
            random.load(puzzles.front(),true); settle(random);
            check(!random.puzzleRatingVisible(), "Restart resets random puzzle rating visibility");
            requestHint(random);
            check(!random.puzzleRatingVisible(), "Hint alone does not reveal random rating");
            reveal(random); settle(random);
            while (!random.state().session.solved) { random.update(Action::Confirm,0); settle(random); }
            check(random.puzzleRatingVisible(), "Completed solution demonstration reveals random rating");
            random.load(puzzles.front());
            check(random.puzzleRatingVisible(), "Loading a nonrandom puzzle restores immediate rating visibility");
        }
        {
            Game promotion({"play-promotion", "7k/P7/8/8/8/8/8/R5K1 b - - 0 1", "1500", "", {"h8h7", "a1b1"}});
            enterPlayOn(promotion, "a1a2");
            promotion.receiveOpponentMove(*promotion.opponentPosition(), "h7g6"); settle(promotion);
            const auto before = promotion.inputBoard().getFen();
            go(promotion, "a7"); promotion.update(Action::Confirm, 0);
            go(promotion, "a8"); promotion.update(Action::Confirm, 0);
            check(promotion.state().choosing && promotion.inputBoard().getFen() == before,
                  "Free-play promotion previews before committing");
            promotion.update(Action::Down, 0); promotion.update(Action::Cancel, 0);
            check(!promotion.state().choosing && promotion.inputBoard().getFen() == before,
                  "Cancelling free-play promotion leaves its board unchanged");
            go(promotion, "a7"); promotion.update(Action::Confirm, 0);
            go(promotion, "a8"); promotion.update(Action::Confirm, 0);
            promotion.update(Action::Confirm, 0);
            check(!promotion.state().choosing && !promotion.state().playOn->animations.active() &&
                  promotion.inputBoard().at(chess::Square("a8")) == chess::Piece::WHITEQUEEN &&
                  promotion.opponentPosition() && promotion.state().session.ply == 1,
                  "Confirmed free-play promotion lands once, without replaying travel or advancing the puzzle");

            Game draw({"play-draw", "6k1/8/5KQ1/8/8/8/8/8 b - - 0 1", "1500", "", {"g8h8", "g6g7"}});
            enterPlayOn(draw, "g6f7");
            check(draw.state().playOn && !draw.busy() && !draw.opponentPosition() &&
                  draw.sidebarHeadline() == "Play on: Draw" && !draw.update(Action::Confirm, 0).redraw,
                  "An immediately drawn mistake stops free play without requesting an engine move");
            check(!draw.mateBadgeSquare(), "Stalemate does not show a mate badge");
            check(!draw.checkHaloSquare(), "Stalemate does not show a check halo");

            Game playerMate({"play-player-mate", "6k1/8/5KQ1/8/8/8/8/8 b - - 0 1", "1500", "", {"g8h8", "g6g7"}});
            enterPlayOn(playerMate, "g6h6");
            playerMate.receiveOpponentMove(*playerMate.opponentPosition(), "h8g8"); settle(playerMate);
            move(playerMate, "h6g7");
            check(playerMate.mateBadgeSquare() == chess::Square("g8").index() && !playerMate.state().session.solved,
                  "Player mating in free play marks enemy king without solving the puzzle");

            Game mate({"play-mate", "rnbqkbnr/pppppppp/8/8/8/5P2/PPPPP1PP/RNBQKBNR b KQkq - 0 1", "1500", "", {"e7e5", "g2g3"}});
            enterPlayOn(mate, "g2g4");
            check(!mate.mateBadgeSquare(), "Check alone does not show mate badge");
            mate.receiveOpponentMove(*mate.opponentPosition(), "d8h4");
            check(!mate.mateBadgeSquare(), "Engine mate badge waits for landing");
            settle(mate);
            check(mate.mateBadgeSquare() == chess::Square("e1").index(), "Player being mated marks their own king");
            check(mate.checkHaloSquare() == chess::Square("e1").index(), "Play-on halo follows the isolated board");
            check(mate.sidebarHeadline() == "Play on: Checkmate" && !mate.opponentPosition() &&
                  !mate.nextVisualDelay(0, 0) && !mate.state().session.solved && !mate.themesVisible(),
                  "Stockfish checkmate stops searching and never completes the real puzzle");

            const auto blackPuzzle = std::find_if(puzzles.begin(), puzzles.end(), [](const auto& p) { return !Game(p).state().white; });
            check(blackPuzzle != puzzles.end(), "Black free-play fixture exists");
            Game black(*blackPuzzle); settle(black);
            chess::Movelist moves; chess::movegen::legalmoves(moves, black.inputBoard());
            std::string wrong;
            for (auto m : moves) {
                const auto uci = chess::uci::moveToUci(m);
                auto board = black.inputBoard(); board.makeMove(m);
                if (uci != black.puzzle().moves[1] && uci.size() == 4 && board.isGameOver().second == chess::GameResult::NONE) { wrong = uci; break; }
            }
            check(!wrong.empty(), "Black has a nonterminal wrong candidate");
            enterPlayOn(black, wrong);
            chess::Movelist replies; chess::movegen::legalmoves(replies, black.inputBoard());
            black.receiveOpponentMove(*black.opponentPosition(), chess::uci::moveToUci(replies.front())); settle(black);
            check(!black.state().white && black.inputBoard().sideToMove() == chess::Color::BLACK && !black.busy(),
                  "Free play keeps Black's orientation and gives White's engine reply before accepting Black input");
        }
        {
            Game game(puzzles.front()); settle(game);
            game.update(Action::CycleWrongMove, 0); game.update(Action::CycleWrongMove, 0);
            const auto decision = game.state().session.board.getFen();
            go(game, "a2"); game.update(Action::Confirm, 0);
            go(game, "b3"); game.update(Action::Confirm, 0);
            check(game.state().mistaken && game.state().attempted && game.explanationPositions(),
                  "Play on still records the original legal mistake and requests its explanation");
            auto wrongBoard = game.state().session.board;
            wrongBoard.makeMove(pocket::legalMove(wrongBoard, "a2b3"));
            check(game.state().playOn && game.inputBoard().getFen() == wrongBoard.getFen() &&
                  !game.state().rejected.active(), "Wrong move enters free play immediately, without a rejection or take-back");
            game.update(Action::None, 220);
            check(game.state().playOn->assessing && !game.nextVisualDelay(0, 0) && !game.opponentPosition(),
                  "The mistaken position stays still during its initial assessment, with no reading deadline or parallel reply");
            const auto feedback = pocket::buildEngineFeedback(decision, "a2e6", "a2b3", {}, {});
            game.receiveEngineFeedback(feedback);
            check(game.state().playOn && !game.state().rejected.active() && game.opponentPosition() &&
                  game.state().session.board.getFen() == decision && game.state().session.ply == 1,
                  "Mistake stays on a separate board without a take-back or real puzzle mutation");
            check(!game.nextVisualDelay(0, 0), "Engine turn has no animation/polling deadline");
            check(!game.update(Action::Confirm, 0).redraw && !game.update(Action::ShowSolution, 0).redraw,
                  "Board input and assistance are blocked while the opponent is thinking");
            check(!game.receiveOpponentMove(decision, "d7d8").redraw, "Stale engine reply is ignored");
            for (int turn = 0; turn < 4; ++turn) {
                const auto fen = game.opponentPosition();
                check(fen.has_value(), "Each legal player move schedules another opponent turn");
                chess::Movelist replies; chess::movegen::legalmoves(replies, game.inputBoard());
                check(game.receiveOpponentMove(*fen, chess::uci::moveToUci(replies.front())).redraw,
                      "Legal engine reply is accepted");
                settle(game);
                check(!game.opponentPosition() && !game.busy(), "Player input resumes after engine landing");
                chess::Movelist moves; chess::movegen::legalmoves(moves, game.inputBoard());
                const auto candidate = std::find_if(moves.begin(), moves.end(), [&](auto m) {
                    auto board = game.inputBoard(); board.makeMove(m);
                    return m.typeOf() != chess::Move::PROMOTION && board.isGameOver().second == chess::GameResult::NONE;
                });
                check(candidate != moves.end(), "Nonterminal player continuation exists");
                const auto uci = chess::uci::moveToUci(*candidate);
                go(game, uci.substr(0, 2)); game.update(Action::Confirm, 0);
                go(game, uci.substr(2, 2)); game.update(Action::Confirm, 0);
                game.update(Action::None, 220);
                check(game.state().engineFeedback->text == feedback.text && game.state().session.board.getFen() == decision &&
                      !game.state().session.solved && !game.themesVisible(),
                      "Free play never updates mistake scores, puzzle progress or rating secrecy");
            }
            game.receiveOpponentMove(*game.opponentPosition(), "invalid");
            check(game.state().playOn->engineFailed && !game.busy() && !game.nextVisualDelay(0, 0),
                  "Invalid/missing engine move ends thinking without a retry loop");
            check(game.update(Action::Retry, 0).navigation == Action::Retry, "Restart remains responsive after engine failure");
            game.load(puzzles.front()); settle(game);
            check(!game.state().playOn && !game.state().engineFeedback && !game.state().mistaken &&
                  game.state().wrongMoveMode == pocket::WrongMoveMode::PlayOn,
                  "Restart restores the puzzle from its beginning and preserves the setting");
            check(!game.receiveOpponentMove(decision, "d7d8").redraw, "Late engine result cannot affect a restarted puzzle");
        }
        {
            const auto promotionPuzzle = *std::find_if(puzzles.begin(), puzzles.end(), [](const auto& p) { return p.id == "001w5"; });
            Game promotion(promotionPuzzle); settle(promotion); move(promotion, "c2h7");
            const auto fen = promotion.state().session.board.getFen();
            const auto ply = promotion.state().session.ply;
            auto choose = [&] {
                go(promotion, "g7"); promotion.update(Action::Confirm, 0);
                go(promotion, "g8"); promotion.update(Action::Confirm, 0);
            };
            choose();
            check(promotion.state().choosing && promotion.state().promotion == 0 && !promotion.state().attempted &&
                  promotion.state().session.board.getFen() == fen && promotion.state().session.ply == ply,
                  "Queen preview does not submit the promotion or record an attempt");
            promotion.update(Action::Up, 0); promotion.update(Action::DownRight, 0);
            check(promotion.state().promotion == 0 && promotion.atCursor() == chess::Square("g8").index(), "Only horizontal promotion input cycles pieces");
            promotion.update(Action::Left, 0);
            check(Game::promotions[promotion.state().promotion] == 'n' && !promotion.state().mistaken, "Knight preview gives no wrong-move feedback");
            promotion.update(Action::ShowSolution, 0); promotion.update(Action::Cancel, 0);
            check(promotion.state().choosing && Game::promotions[promotion.state().promotion] == 'n' &&
                  promotion.state().session.board.getFen() == fen, "Cancel reveal preserves pending promotion preview");
            promotion.update(Action::Cancel, 0);
            check(!promotion.state().choosing && !promotion.state().attempted && promotion.state().session.board.getFen() == fen,
                  "Cancel restores the unchanged position");
            choose(); promotion.update(Action::Left, 0); promotion.update(Action::Confirm, 0);
            check(promotion.state().mistaken && !promotion.state().choosing && promotion.state().rejected.returning(),
                  "Wrong promotion rejected only on confirmation, returning from preview destination");
            settle(promotion);
            check(promotion.state().session.board.getFen() == fen, "Rejected promotion preserves board");
            promotion.load(promotionPuzzle); settle(promotion); move(promotion, "c2h7"); choose();
            promotion.update(Action::Confirm, 0);
            check(promotion.successfulAttempt() && !promotion.state().choosing && !promotion.busy(), "Confirmed queen commits without replaying travel");
            promotion.load(promotionPuzzle); settle(promotion); move(promotion, "c2h7"); choose();
            requestHint(promotion);
            check(promotion.state().hintSquare == chess::Square("g7").index() && !promotion.state().choosing &&
                  promotion.state().selected == -1 && promotion.state().session.board.getFen() == fen && !promotion.busy(),
                  "Hint restores the actual pawn from a promotion preview without submitting or moving it");
        }
        check(std::string(Game::solutionOptions[0].label) == "Keep solving" && std::string(Game::solutionOptions[1].label) == "Hint" &&
              std::string(Game::solutionOptions[2].label) == "Solution", "Navigation and drawing share the three ordered choices");
        for (const auto& puzzle : puzzles) {
            Game hints(puzzle); settle(hints);
            const bool white = hints.state().white;
            for (size_t step = 0; step < puzzle.moves.size() && !hints.state().session.solved; ++step) {
                const auto before = hints.state();
                const auto uci = puzzle.moves.at(before.session.ply);
                requestHint(hints);
                check(hints.state().hintSquare == chess::Square(uci.substr(0,2)).index() &&
                      hints.state().session.board.getFen() == before.session.board.getFen() &&
                      hints.state().session.ply == before.session.ply && hints.state().selected == before.selected &&
                      hints.state().x == before.x && hints.state().y == before.y &&
                      hints.state().cursorVisible == before.cursorVisible && hints.state().white == white &&
                      hints.state().animations.lastMove() == before.animations.lastMove() &&
                      hints.state().attempted && hints.state().assisted && !hints.state().solutionVisible && !hints.busy() &&
                      !hints.themesVisible(),
                      "Hint identifies only the current solution piece, preserving board/cursor/selection/orientation and ply");
                requestHint(hints);
                check(hints.state().session.ply == before.session.ply, "Repeated hints cannot advance the line");
                move(hints, uci);
                check(hints.state().hintSquare == -1 && hints.state().assisted && !hints.state().solutionVisible,
                      "Correct manual play clears the old square but retains assisted status");
                check(hints.themesVisible() == hints.state().session.solved, "Hinted play reveals themes only on completion");
            }
            check(hints.state().session.solved && !hints.successfulAttempt() && hints.state().solvedSquare == -1 &&
                  hints.state().status == "Completed" && hints.sidebarHeadline() == "Completed",
                  "Manual completion after hints uses Completed in the headline and remains failed");
        }
        {
            Game hints(puzzles.front()); settle(hints); requestHint(hints);
            move(hints, "a2b3");
            check(hints.state().hintSquare == chess::Square("a2").index(), "Wrong move keeps the hint for the unchanged position");
            hints.update(Action::ShowSolution, 0); hints.update(Action::Right, 0); hints.update(Action::FocusLost, 0);
            check(hints.state().hintSquare == chess::Square("a2").index(), "Canceling a later request preserves the existing hint");
            reveal(hints);
            check(hints.state().hintSquare == -1 && hints.state().solutionVisible, "Full solution replaces the piece hint");
            hints.load(puzzles.front());
            check(hints.state().hintSquare == -1 && !hints.state().assisted, "Restart/Next clears hints and visit assistance");
            settle(hints); requestHint(hints);
            check(hints.update(Action::Next, 0).navigation == Action::Next && hints.state().hintSquare == -1,
                   "Even an exhausted Next clears the old hint while navigation is resolved");
        }
        {
            Game skipped(puzzles.front()); settle(skipped);
            go(skipped, "a2"); skipped.update(Action::Confirm, 0);
            go(skipped, "b3"); skipped.update(Action::Confirm, 0);
            check(skipped.state().rejected.active(), "Ordinary rejection fixture is active");
            check(skipped.update(Action::Next, 0).navigation == Action::Next && !skipped.busy() &&
                  !skipped.state().rejected.active() && skipped.state().status == "Skipped (failed)",
                  "Next cancels ordinary rejection even if catalog selection is exhausted");

            Game demonstration(puzzles.front()); settle(demonstration); reveal(demonstration);
            check(demonstration.state().animations.active(), "Demonstration fixture is animating");
            check(demonstration.update(Action::Next, 0).navigation == Action::Next && !demonstration.busy(),
                  "Next cancels an in-flight demonstration if no replacement is loaded");
        }
        for (auto cancel : {Action::Cancel, Action::Confirm, Action::FocusLost}) {
            Game dialog(puzzles.front()); settle(dialog); move(dialog, "a2e6");
            go(dialog, "f7"); dialog.update(Action::Confirm, 0);
            const auto before = dialog.state();
            check(dialog.update(Action::ShowSolution, 0).redraw &&
                  dialog.state().solutionDialog == pocket::SolutionDialog::Cancel, "Opening dialog redraws with safe default");
            for (auto ignored : {Action::None, Action::ShowSolution, Action::More, Action::Next, Action::Retry,
                                 Action::CycleDifficulty, Action::CycleSelectionMode, Action::CycleActivity,
                                 Action::Up, Action::Down, Action::UpLeft, Action::UpRight, Action::DownLeft, Action::DownRight}) {
                const auto result = dialog.update(ignored, 1000);
                check(!result.redraw && result.navigation == Action::None &&
                      dialog.state().solutionDialog == pocket::SolutionDialog::Cancel && !dialog.state().attempted,
                      "Modal ignores unrelated/repeated/diagonal actions without navigating or failing visit");
            }
            dialog.update(Action::Right, 0);
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Hint, "First Right selects Hint, not confirmation");
            dialog.update(Action::Right, 0);
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Solution, "Second Right selects full solution");
            check(!dialog.update(Action::Right, 0).redraw, "Right clamps at Solution without cycling to Cancel");
            dialog.update(Action::ShowSolution, 0);
            check(!dialog.state().assisted && !dialog.busy(), "Repeated H/Y cannot reveal the solution");
            dialog.update(Action::Left, 0);
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Hint, "Left from Solution selects Hint");
            dialog.update(Action::Left, 0);
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Cancel, "Left selects Cancel");
            check(!dialog.update(Action::Left, 0).redraw, "Left clamps at Cancel");
            if (cancel != Action::Confirm) { dialog.update(Action::Right, 0); dialog.update(Action::Right, 0); }
            dialog.update(cancel, 0);
            const auto& after = dialog.state();
            check(after.solutionDialog == pocket::SolutionDialog::Closed && !after.attempted && !after.assisted &&
                  !after.solutionVisible && !dialog.busy() && after.session.board.getFen() == before.session.board.getFen() &&
                  after.session.ply == before.session.ply && after.selected == before.selected &&
                  after.x == before.x && after.y == before.y && after.cursorVisible == before.cursorVisible &&
                  after.status == before.status && after.animations.lastMove() == before.animations.lastMove(),
                  "Cancel/default Confirm/focus loss restores exact clean partial-puzzle presentation");
            reveal(dialog);
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Closed && dialog.state().session.solved &&
                  dialog.state().assisted && dialog.state().attempted && !dialog.successfulAttempt() && dialog.busy() && !dialog.themesVisible(),
                  "Explicit reveal alone commits assistance and animates the last missing move");
            settle(dialog);
            check(dialog.themesVisible(), "Final demonstrated move reveals themes only after landing");
        }
        {
            Game dialog(puzzles.front()); settle(dialog);
            dialog.update(Action::ShowSolution, 0); dialog.update(Action::Right, 0);
            dialog.load(puzzles.front());
            check(dialog.state().solutionDialog == pocket::SolutionDialog::Closed, "Loading clears stale modal selection");
            settle(dialog); dialog.update(Action::ShowSolution, 0); dialog.update(Action::Quit, 0);
            check(!dialog.state().running && !dialog.state().attempted && !dialog.state().assisted &&
                  dialog.state().solutionDialog == pocket::SolutionDialog::Closed, "Quit closes dialog without finalizing clean visit");
        }
        {
            Game completed(puzzles.front()); settle(completed);
            move(completed, "a2b3"); move(completed, "a2e6"); move(completed, "f7f8");
            check(completed.state().session.solved && !completed.state().assisted && !completed.successfulAttempt() &&
                  completed.state().status == "Completed" && completed.sidebarHeadline() == "Completed" && completed.themesVisible(),
                  "Finishing after a mistake says Completed and reveals themes without changing the failed outcome");
        }
        Game game(puzzles.front());
        check(game.sidebarHeadline() == "Opponent's move", "Opening uses its own headline until setup lands");
        check(game.state().animations.board(game.state().session.board).getFen() == puzzles.front().fen, "Opening FEN");
        game.update(Action::Up, 0);
        check(!game.state().cursorVisible, "Input during opening");
        game.update(Action::ShowSolution, 0);
        check(game.state().solutionDialog == pocket::SolutionDialog::Closed, "Opening animation cannot open confirmation");
        game.update(Action::None, 300);
        check(game.state().animations.current()->progress() == 0, "Opening hold");
        game.update(Action::None, 110);
        check(game.state().animations.current()->progress() == 0.5, "Opening midpoint");
        game.update(Action::None, 110);
        check(!game.state().opening && !game.busy(), "Opening did not finish");
        check(game.sidebarHeadline() == "White to move", "A fresh settled puzzle shows the solving color");
        const auto setupFen = game.state().session.board.getFen();
        game.update(Action::Cancel, 0);
        check(game.state().opening && game.busy() && game.state().session.ply == 1 &&
              game.state().animations.board(game.state().session.board).getFen() == puzzles.front().fen &&
              game.state().session.board.getFen() == setupFen && !game.state().attempted,
              "Cancel at solution start replays setup without mutating session or attempt");
        game.update(Action::None, 300);
        check(game.state().animations.current()->progress() == 0, "Replayed setup uses original hold");
        settle(game);
        game.update(Action::Confirm, 0);
        check(game.state().selected == -1, "Invisible square selected");
        game.update(Action::UpRight, 0);
        check(game.atCursor() == chess::Square("e4").index(), "First diagonal did not reveal e4");
        go(game, "h8"); game.update(Action::UpRight, 0);
        check(game.atCursor() == chess::Square("a1").index(), "Diagonal wrap");
        go(game, "a2"); game.update(Action::Confirm, 0);
        game.update(Action::Cancel, 0);
        check(!game.busy() && game.state().selected == -1, "Cancel selected piece does not replay setup");
        game.update(Action::Confirm, 0);
        go(game, "a4"); game.update(Action::Confirm, 0);
        check(game.state().status == "Illegal move" && !game.state().attempted && game.state().selected == chess::Square("a2").index(), "Illegal destination");
        const auto before = game.state().session.board.getFen();
        go(game, "b3"); game.update(Action::Confirm, 0);
        check(game.state().attempted && game.state().rejected.active() && game.state().session.ply == 1, "Wrong legal move");
        game.update(Action::None, 220);
        check(game.state().rejected.returning(), "Wrong move turnaround");
        game.update(Action::None, 220);
        check(!game.busy() && game.state().session.board.getFen() == before, "Wrong move mutated board");
        check(game.sidebarHeadline() == "Try another move", "Wrong move replaces the color headline");
        go(game, "a2"); game.update(Action::Confirm, 0);
        check(game.state().status.empty() && game.sidebarHeadline() == "Try another move",
              "Selecting a piece cannot erase feedback from the last entered move");
        game.update(Action::Cancel, 0);
        reveal(game);
        check(game.state().assisted && game.state().attempted && game.state().solutionVisible, "Solution assistance state");
        check(game.remainingSolution() == std::vector<std::string>({"d7d8", "f7f8"}), "First solution move must start automatically");
        check(game.state().session.board.getFen() != before && game.state().session.ply == 2 && game.busy(), "Solution must animate one ply");
        game.update(Action::Confirm, 0);
        check(game.state().session.ply == 2, "Animation input must not skip solution moves");
        settle(game);
        game.update(Action::Cancel, 0);
        check(game.state().solutionVisible, "Solution demonstration ends only with navigation/restart");
        game.update(Action::Right, 0); settle(game);
        check(game.state().session.ply == 3 && game.state().animations.lastMove() == "d7d8", "Opponent reply must wait for one press");
        game.update(Action::Confirm, 0); settle(game);
        check(game.state().session.solved && !game.successfulAttempt(), "Assisted solve counted as success");
        check(game.update(Action::Confirm, 0).navigation == Action::Next, "Confirm after solution must advance puzzle");
        game.load(puzzles.front()); settle(game);
        check(!game.state().assisted && !game.state().attempted && !game.state().cursorVisible, "Restart did not clear visit state");
        move(game, "a2e6");
        check(!game.state().attempted, "Clean partial solution must remain unattempted");
        check(game.state().status == "Correct, keep going", "Correct nonfinal move encourages continued play");
        check(game.sidebarHeadline() == "Correct, keep going", "Correct move replaces the color headline");
        reveal(game);
        check(game.remainingSolution().empty() && game.state().session.ply == 4, "Solution includes already played moves");
        game.load(puzzles.front()); settle(game);
        move(game, "a2e6");
        go(game, "f7"); game.update(Action::Confirm, 0); go(game, "f8"); game.update(Action::Confirm, 0);
        check(game.sidebarHeadline() == "Correct, keep going", "Final-animation headline waits until the move lands");
        check(game.state().session.solved && !game.themesVisible(), "Entered final move cannot reveal themes before it lands");
        game.update(Action::None, 219);
        check(!game.themesVisible(), "Themes stay hidden through the final animation");
        game.update(Action::None, 1);
        check(game.themesVisible(), "Themes become visible exactly when the final move lands");
        check(game.successfulAttempt() && game.state().status == "Solved!" && game.sidebarHeadline() == "Solved!",
              "Clean unassisted solution replaces feedback with Solved!");
        check(game.update(Action::Confirm, 0).navigation == Action::Next, "Confirm after clean solve must advance puzzle");
        game.update(Action::ShowSolution, 0);
        check(!game.state().assisted, "Showing solution downgraded an already completed solve");
        game.load(puzzles[1]); settle(game);
        game.update(Action::DownLeft, 0);
        check(game.atCursor() == chess::Square("e4").index(), "Black orientation first direction");
        const auto navigation = game.update(Action::Next, 0);
        check(navigation.redraw && navigation.navigation == Action::Next && game.puzzle().id == puzzles[1].id, "Navigation must be resolved by catalog adapter");
        check(game.state().attempted && game.state().mistaken && !game.successfulAttempt(), "Skipping unsolved puzzle must fail it");

        for (const auto& puzzle : puzzles) {
            Game demo(puzzle); settle(demo);
            const bool orientation = demo.state().white;
            auto expected = demo.state().session.board;
            for (size_t ply = 1; ply < puzzle.moves.size(); ++ply) {
                const auto action = ply == 1 ? Action::ShowSolution : ply % 2 ? Action::Confirm : Action::Right;
                demo.update(action, 0);
                if (ply == 1) { demo.update(Action::Right, 0); demo.update(Action::Right, 0); demo.update(Action::Confirm, 0); }
                expected.makeMove(pocket::legalMove(expected, puzzle.moves[ply]));
                check(demo.state().session.board.getFen() == expected.getFen() && demo.state().session.ply == ply + 1,
                      "Solution demonstration must apply exactly one legal move per press");
                check(demo.state().white == orientation && !demo.state().cursorVisible, "Demo must preserve orientation and hide cursor");
                check(!demo.themesVisible(), "Demonstration cannot reveal themes while a move is still animating");
                settle(demo); demo.update(Action::None, 1000);
                check(demo.themesVisible() == demo.state().session.solved, "Only a completed settled demonstration reveals themes");
                check(demo.state().session.ply == ply + 1, "Solution must wait indefinitely between steps");
            }
            check(demo.state().session.solved && !demo.successfulAttempt() && demo.state().solvedSquare == -1,
                  "Full demonstration must remain failed without success badge");
            check(demo.sidebarHeadline() == "Completed", "Demonstration ends with Completed in the same headline");
            for (const auto ignored : {Action::Up, Action::Down, Action::UpLeft, Action::UpRight,
                                       Action::DownLeft, Action::DownRight}) {
                const auto result = demo.update(ignored, 0);
                check(!result.redraw && result.navigation == Action::None &&
                      demo.state().session.board.getFen() == expected.getFen(), "Vertical/diagonal inputs must not advance solution");
            }
            check(demo.update(Action::Left, 0).navigation == Action::None, "Solution rewind must not navigate puzzles");
            check(demo.state().session.ply == 1 && !demo.state().session.solved && demo.state().opening &&
                  !demo.themesVisible() &&
                  demo.state().solutionVisible && demo.state().assisted && demo.state().attempted &&
                  demo.state().white == orientation && !demo.state().cursorVisible,
                   "Left must rewind within the same failed demonstration");
            check(demo.state().x == (orientation ? 4 : 3) && demo.state().y == (orientation ? 4 : 3),
                  "Rewind resets hidden cursor coordinates for the next e4 reveal");
            check(demo.state().animations.board(demo.state().session.board).getFen() == puzzle.fen,
                  "Rewind must display original FEN before opponent setup");
            demo.update(Action::None, 300);
            check(demo.state().animations.current()->progress() == 0, "Rewind must preserve opening hold");
            demo.update(Action::None, 220);
            check(!demo.busy() && !demo.state().opening && demo.state().session.ply == 1 &&
                  demo.state().animations.lastMove() == puzzle.moves.front(), "Rewind must animate only the opponent setup automatically");
            for (const auto ignored : {Action::Up, Action::Down}) {
                check(!demo.update(ignored, 0).redraw && demo.state().session.ply == 1,
                      "Up/Down after rewind must do nothing");
            }
            demo.update(Action::Right, 0); settle(demo);
            check(demo.state().session.ply == 2 && demo.state().animations.lastMove() == puzzle.moves[1],
                  "Right after rewind must advance the first solution move");
            demo.update(Action::Left, 0); settle(demo);
            check(demo.state().session.ply == 1 && demo.state().assisted, "Left must also rewind from the middle");
            demo.update(Action::Confirm, 0); settle(demo);
            check(demo.state().session.ply == 2, "Confirm after rewind must advance the first solution move");
            demo.load(puzzle);
            check(!demo.state().solutionVisible && !demo.state().assisted, "Restart clears demonstration");
        }

        {
            const pocket::Puzzle capture{"capture-landing", "7k/p7/8/8/8/8/8/R6K b - - 0 1",
                                         "1500", "", {"h8g8", "a1a2"}};
            for (const bool comparisonReady : {false, true}) {
                Game game(capture, pocket::WrongMoveMode::PlayOn); settle(game);
                const auto original = game.inputBoard().getFen();
                go(game, "a1"); game.update(Action::Confirm, 0);
                go(game, "a7"); game.update(Action::Confirm, 0);
                game.update(Action::None, 219); // Last drawn frame still contains the captured pawn.
                check(game.displayedBoard().at(chess::Square("a7")) == chess::Piece::BLACKPAWN,
                      "Capture travel displays the victim until landing");
                if (comparisonReady) {
                    const auto request = game.explanationPositions();
                    check(request.has_value(), "Wrong capture requests comparison during travel");
                    game.receiveEngineFeedback(pocket::buildEngineFeedback(original,
                        request->solutionMove, request->wrongMove, {}, {}));
                }
                const auto landing = game.update(Action::None, 1);
                check(landing.redraw && landing.movesLanded == 1 && game.busy(),
                      "Capture lands while comparison or opponent work keeps play-on busy");
                check(pocket::animationFrameDue(game.busy(), landing.movesLanded, 1),
                      "Landing must draw even one millisecond after the previous frame");
                check(game.displayedBoard().at(chess::Square("a7")) == chess::Piece::WHITEROOK &&
                      game.displayedBoard().at(chess::Square("a1")) == chess::Piece::NONE,
                      "Landing frame replaces captured pawn with the moving rook");
                check(!game.nextVisualDelay(0, 1) && !game.update(Action::None, 1000).redraw,
                      "Engine wait after landing sleeps without polling or repeated redraws");
            }
            check(!pocket::animationFrameDue(true, 0, 1), "Ordinary travel remains frame-throttled");
            check(pocket::animationFrameDue(true, 0, 16), "Ordinary travel draws at its frame deadline");
            check(pocket::animationFrameDue(false, 0, 1), "Idle UI changes draw without frame throttling");
        }
        {
            Game early(puzzles.front(), pocket::WrongMoveMode::Explain); settle(early);
            go(early, "a2"); early.update(Action::Confirm, 0);
            go(early, "b3"); early.update(Action::Confirm, 0);
            early.update(Action::None, 219);
            const auto request = early.explanationPositions();
            pocket::EngineFeedback failure;
            failure.decisionFen = request->decisionFen; failure.solutionMove = request->solutionMove;
            failure.wrongMove = request->wrongMove; failure.text = "Engine error";
            early.receiveEngineFeedback(failure);
            early.update(Action::ExplanationPresented, 0); // Draw just before destination landing.
            check(early.update(Action::None, 1).redraw && early.state().rejected.waiting() &&
                  early.nextVisualDelay(0, 1) == 15,
                  "An early engine failure followed by a throttled landing keeps the next frame scheduled");
            check(early.update(Action::None, 15).redraw, "The scheduled frame still requests presentation");
            early.update(Action::ExplanationPresented, 0);
            check(early.nextVisualDelay(0, 0) == 1500, "Only destination presentation starts the reading pause");
            early.update(Action::None, 1500); early.update(Action::None, 220);
            check(!early.busy() && !early.nextVisualDelay(0, 0), "Early engine failure cannot strand the board or create idle redraws");
        }
        {
            Game explained(puzzles.front()); settle(explained);
            check(explained.state().wrongMoveMode == pocket::WrongMoveMode::TakeBack,
                  "Wrong moves default to the existing immediate take-back behavior");
            explained.update(Action::CycleWrongMove, 0);
            const auto before = explained.state().session.board;
            const auto ply = explained.state().session.ply;
            const auto last = explained.state().animations.lastMove();
            go(explained, "a2"); explained.update(Action::Confirm, 0);
            go(explained, "b3"); explained.update(Action::Confirm, 0);
            check(explained.state().rejected.awaitExplanation && explained.state().attempted &&
                  explained.state().mistaken && !explained.state().assisted,
                  "Explained legal wrong move fails the same visit once and requests a held rejection");
            const auto positions = explained.explanationPositions();
            pocket::EngineCoordinator coordinator;
            check(coordinator.beginComparison(explained).has_value() && coordinator.label() == "Analyzing...",
                  "SDL-free coordinator captures a comparison request");
            pocket::EngineFeedback error; error.text = "Engine error";
            const auto normalized = coordinator.comparisonResult(explained, error);
            check(normalized && normalized->decisionFen == before.getFen() && normalized->wrongMove == "a2b3",
                  "Worker failures recover their request identity so the hold can be released");
            auto anotherPuzzle = puzzles.front(); anotherPuzzle.id = "different-puzzle";
            Game replacement(anotherPuzzle, pocket::WrongMoveMode::Explain); settle(replacement);
            check(!coordinator.comparisonResult(replacement, error) && coordinator.invalidation(replacement).has_value(),
                  "Identical FENs in different puzzles cannot accept a stale result");
            error.decisionFen = before.getFen(); error.wrongMove = "a2c4";
            check(!coordinator.comparisonResult(explained, error), "Coordinator rejects another move's result");
            auto expectedWrong = before;
            expectedWrong.makeMove(pocket::legalMove(expectedWrong, "a2b3"));
            check(positions && positions->decisionFen == before.getFen() && positions->solutionMove == "a2e6" &&
                  positions->wrongMove == "a2b3" && explained.state().rejected.after->getFen() == expectedWrong.getFen(),
                  "Comparison starts from the same current decision position, after setup, with both candidate moves");
            check(explained.update(Action::None, 220).redraw && explained.state().rejected.waiting() &&
                  explained.state().rejected.progress() == 1 && !explained.nextVisualDelay(0, 0),
                  "Wrong piece lands and sleeps at its destination awaiting the engine");
            check(!explained.update(Action::None, 10000).redraw && explained.state().rejected.waiting(),
                  "A delayed engine cannot cause early take-back or polling redraws");
            const auto evidence = pocket::buildEngineFeedback(before.getFen(), "a2e6", "a2b3",
                {pocket::EngineEvaluation{true, 1, true}, {"d7d8", "f7f8"}},
                {pocket::EngineEvaluation{false, 0, false}, {"d7d8"}});
            check(coordinator.comparisonResult(explained, evidence).has_value(), "Current comparison is accepted");
            coordinator.retain(explained, evidence);
            check(explained.receiveEngineFeedback(evidence).redraw && !explained.explanationPositions(),
                  "Engine result requests a single redraw without resubmitting the comparison");
            explained.update(Action::None, 10000);
            check(explained.state().rejected.waiting() && explained.nextVisualDelay(0, 0) == 16 &&
                  explained.nextVisualDelay(0, 7) == 9 && explained.nextVisualDelay(0, 16) == 0 &&
                  explained.update(Action::None, 0).redraw,
                   "An unpresented result retains a frame deadline and redraw even if landing's redraw was throttled");
            explained.update(Action::ExplanationPresented, 0);
            check(explained.nextVisualDelay(0, 0) == 1500 && !explained.update(Action::None, 1499).redraw,
                  "Shown explanation gets one 1.5-second deadline without repainting the hold");
            check(explained.update(Action::None, 1).redraw && explained.state().rejected.returning(),
                  "Take-back starts only after the shown explanation's reading interval");
            explained.update(Action::None, 219);
            check(explained.busy(), "Explained take-back retains the 220ms return animation");
            explained.update(Action::None, 1);
            check(!explained.busy() && explained.state().session.board.getFen() == before.getFen() &&
                  explained.state().session.ply == ply && explained.state().animations.lastMove() == last,
                  "Explanation never mutates the real position, solution progress or prior last move");
            check(explained.state().engineFeedback.has_value(), "A completed comparison retains its assessment");
            go(explained, "a2"); explained.update(Action::Confirm, 0);
            const auto selected = explained.state().selected, cursor = explained.atCursor();
            const auto status = explained.state().status;
            check(!explained.update(Action::CycleActivity, 0).redraw && explained.state().selected == selected &&
                  explained.atCursor() == cursor && explained.state().status == status,
                  "X does not open another mode or disturb selection after an explanation");
            go(explained, "e6"); explained.update(Action::Confirm, 0); settle(explained);
            check(coordinator.invalidation(explained) == std::optional<bool>(true),
                  "A changed decision cancels stale work while retaining the same puzzle's explanation");
            coordinator.clear(true);
            check(coordinator.label() == evidence.text && !coordinator.comparisonResult(explained, evidence),
                  "Cleared request cannot accept late feedback even when its explanation is retained");
            coordinator.beginReply("opponent-fen");
            check(coordinator.replyPending() && coordinator.takeReply() == "opponent-fen" && !coordinator.replyPending(),
                  "Opponent request identity is consumed exactly once");
            coordinator.clear();
            check(coordinator.label().empty() && !coordinator.hasFeedback(), "Next/Restart clears all analysis state");
            check(explained.state().engineFeedback && explained.state().session.ply == 3,
                  "The assessment survives further correct moves");
            move(explained, "f7f8");
            check(!explained.state().engineFeedback, "Final solution landing clears the assessment");
            explained.load(puzzles.front()); settle(explained);
            check(explained.state().wrongMoveMode == pocket::WrongMoveMode::Explain &&
                  !explained.state().rejected.awaitExplanation && !explained.state().mistaken,
                  "Restart preserves the development setting but clears pending explanations and mistakes");
            go(explained, "a2"); explained.update(Action::Confirm, 0);
            go(explained, "a4"); explained.update(Action::Confirm, 0);
            check(!explained.busy() && !explained.explanationPositions() && !explained.state().attempted,
                  "Illegal destinations never start comparison or count as mistakes");
            explained.update(Action::Cancel, 0);
            explained.update(Action::ShowSolution, 0);
            check(!explained.update(Action::CycleWrongMove, 0).redraw &&
                  explained.state().wrongMoveMode == pocket::WrongMoveMode::Explain,
                  "Assistance modal blocks setting changes");
            explained.update(Action::Cancel, 0);
            explained.update(Action::CycleWrongMove, 0);
            check(explained.state().wrongMoveMode == pocket::WrongMoveMode::PlayOn,
                  "Third setting enables Evaluation & Play on");
            explained.update(Action::CycleWrongMove, 0);
            check(explained.state().wrongMoveMode == pocket::WrongMoveMode::TakeBack,
                  "Setting cycles back to ordinary take-back");
            explained.update(Action::CycleWrongMove, 0);
            go(explained, "a2"); explained.update(Action::Confirm, 0);
            go(explained, "b3"); explained.update(Action::Confirm, 0);
            explained.update(Action::None, 220);
            check(explained.update(Action::Next, 0).navigation == Action::Next && !explained.busy() &&
                  !explained.state().rejected.awaitExplanation && !explained.update(Action::ExplanationReady, 0).redraw,
                  "Even an unavailable Next cannot strand the current failed visit in a cancelled explanation hold");
        }
        {
            const auto promotionPuzzle = *std::find_if(puzzles.begin(), puzzles.end(), [](const auto& p) { return p.id == "001w5"; });
            Game promotion(promotionPuzzle); settle(promotion); move(promotion, "c2h7");
            promotion.update(Action::CycleWrongMove, 0);
            go(promotion, "g7"); promotion.update(Action::Confirm, 0);
            go(promotion, "g8"); promotion.update(Action::Confirm, 0);
            promotion.update(Action::Left, 0); promotion.update(Action::Confirm, 0);
            check(promotion.state().rejected.waiting() && promotion.state().rejected.after &&
                  promotion.state().rejected.after->at(chess::Square("g8")).type() == chess::PieceType::KNIGHT,
                  "Explained rejected promotion holds the actual promoted piece on its destination without replaying travel");
            promotion.load(promotionPuzzle);
            check(!promotion.update(Action::ExplanationReady, 0).redraw && !promotion.state().rejected.active(),
                  "Restart discards stale explanation completion");
        }
        {
            const auto blackPuzzle = std::find_if(puzzles.begin(), puzzles.end(), [](const auto& puzzle) {
                return !Game(puzzle).state().white;
            });
            check(blackPuzzle != puzzles.end(), "Black feedback fixture exists");
            Game black(*blackPuzzle); settle(black); black.update(Action::CycleWrongMove, 0);
            const auto before = black.state().session.board;
            const auto expected = black.puzzle().moves.at(black.state().session.ply);
            chess::Movelist legal; chess::movegen::legalmoves(legal, before);
            std::string wrong;
            for (const auto move : legal) {
                const auto uci = chess::uci::moveToUci(move);
                if (uci == expected || uci.size() != 4) continue;
                auto after = before; after.makeMove(move);
                if (after.isGameOver().second == chess::GameResult::NONE) { wrong = uci; break; }
            }
            check(!wrong.empty(), "Black legal wrong move exists");
            go(black, wrong.substr(0, 2)); black.update(Action::Confirm, 0);
            go(black, wrong.substr(2, 2)); black.update(Action::Confirm, 0);
            auto line = [&](const std::string& candidate) {
                auto board = before; board.makeMove(pocket::legalMove(board, candidate));
                chess::Movelist replies; chess::movegen::legalmoves(replies, board);
                pocket::EngineSearch search; search.score = pocket::EngineEvaluation{false, -300, false};
                if (!replies.empty()) search.pv.push_back(chess::uci::moveToUci(replies.front()));
                return search;
            };
            black.receiveEngineFeedback(pocket::buildEngineFeedback(before.getFen(), expected, wrong, line(expected), line(wrong)));
            black.update(Action::None, 220); black.update(Action::ExplanationPresented, 0);
            black.update(Action::None, 1500); settle(black);
            check(!black.state().white && !black.state().assisted &&
                  black.state().session.board.getFen() == before.getFen() &&
                  black.state().engineFeedback->text.find("Your move: +3.0") != std::string::npos,
                  "Black feedback keeps the solving orientation, player-perspective scores and real board unchanged");
        }
        {
            Game idle(puzzles.front());
            check(idle.nextVisualDelay(0, 0) == 300 && idle.nextVisualDelay(7, 7) == 293,
                  "Opening hold schedules one boundary accounting for elapsed processing time");
            check(!idle.update(Action::None, 299).redraw && idle.nextVisualDelay(0, 299) == 1,
                  "No redraw during the stationary initial hold");
            check(idle.update(Action::None, 1).redraw && idle.nextVisualDelay(0, 0) == 16,
                  "Hold boundary starts the normal movement frame deadline");
            check(!idle.update(Action::None, 0).redraw && idle.update(Action::None, 16).redraw,
                  "Moving frames redraw only when time advances");
            settle(idle);
            check(!idle.nextVisualDelay(1000, 1000) && !idle.update(Action::None, 1000).redraw &&
                  !idle.update(Action::Confirm, 0).redraw,
                  "Settled idle and invisible confirm do not schedule frames or redraw");
            go(idle, "a2"); idle.update(Action::Confirm, 0);
            go(idle, "a4");
            check(idle.update(Action::Confirm, 0).redraw && !idle.update(Action::Confirm, 0).redraw,
                  "Repeated identical illegal feedback does not redraw");
            go(idle, "a2");
            const auto beforeDeselect = idle.state();
            check(idle.update(Action::Confirm, 0).redraw && idle.state().selected == -1 &&
                  idle.atCursor() == chess::Square("a2").index() && idle.state().cursorVisible &&
                  idle.state().session.board.getFen() == beforeDeselect.session.board.getFen() &&
                  idle.state().session.ply == beforeDeselect.session.ply &&
                  idle.state().attempted == beforeDeselect.attempted && !idle.busy() &&
                  idle.state().status == beforeDeselect.status,
                  "Confirm on the selected square deselects without moving, attempting, or clearing feedback");
            check(idle.update(Action::Confirm, 0).redraw && idle.state().selected == chess::Square("a2").index(),
                  "Confirm on a deselected friendly piece selects it again");
            go(idle, "e6"); idle.update(Action::Confirm, 0);
            check(idle.update(Action::None, 220).redraw && idle.nextVisualDelay(0, 0) == 90,
                  "Accepted player move lands, then schedules one reply-pause boundary");
            check(!idle.update(Action::None, 89).redraw && idle.nextVisualDelay(0, 89) == 1,
                  "No redraw during the stationary reply pause");
            check(idle.update(Action::None, 1).redraw && idle.nextVisualDelay(0, 0) == 16,
                  "Reply starts at its deadline and resumes frame scheduling");
            settle(idle);
            check(!idle.update(Action::Cancel, 0).redraw, "Cancel without a selection/replay has no visible effect");
        }
        check(pocket::eventWaitTimeout(false, {}, {}) == -1, "Static screen must block");
        check(pocket::eventWaitTimeout(true, {}, {}) == 0, "Dirty screen must draw immediately");
        check(pocket::eventWaitTimeout(false, 11, {}) == 11, "Animation frame deadline");
        check(pocket::eventWaitTimeout(false, 0, {}) == 0, "Overdue frame must not wait again");
        check(pocket::eventWaitTimeout(false, {}, 350) == 350, "Held direction deadline");
        check(pocket::eventWaitTimeout(false, 11, 4) == 4, "Earliest deadline wins");
        check(pocket::eventWaitTimeout(false, 299.2, {}) == 300, "Hold deadlines round up without polling");
        std::cout << "SDL-free game tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

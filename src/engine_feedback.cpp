#include "engine_feedback.hpp"
#include <cmath>
#include <iomanip>
#include <sstream>

namespace pocket {
namespace {
std::string decisionEvaluation(std::optional<EngineEvaluation> score, bool solverWhite) {
    // Searches start AFTER the forced candidate. Count that candidate as the
    // player's first mating move when presenting mate distance at the decision.
    if (score && score->mate && score->whiteWinsMate == solverWhite) {
        const auto distance = std::abs(score->whiteValue) + 1;
        score->whiteValue = score->whiteWinsMate ? distance : -distance;
    }
    return playerEvaluation(score, solverWhite);
}
} // namespace

std::string playerEvaluation(const std::optional<EngineEvaluation>& score, bool solverWhite) {
    if (!score)
        return "unavailable";
    std::ostringstream out;
    if (score->mate)
        out << (score->whiteWinsMate == solverWhite ? "#" : "-#") << std::abs(score->whiteValue);
    else
        out << std::showpos << std::fixed << std::setprecision(1)
            << score->whiteValue * (solverWhite ? 1.0 : -1.0) / 100;
    return out.str();
}

std::optional<EngineSearch> terminalEngineSearch(const std::string& fen) {
    chess::Board board;
    if (!board.setFen(fen))
        return {};
    const auto outcome = board.isGameOver();
    if (outcome.second == chess::GameResult::NONE)
        return {};
    EngineSearch result;
    if (outcome.first == chess::GameResultReason::CHECKMATE) {
        const bool whiteWon = board.sideToMove() == chess::Color::BLACK;
        result.score = EngineEvaluation{true, 0, whiteWon};
    } else {
        result.score = EngineEvaluation{false, 0, false};
    }
    return result;
}

FeedbackLine inspectContinuation(const std::string& decisionFen, const std::string& candidate,
                                 const EngineSearch& search) {
    FeedbackLine line;
    line.score = search.score;
    if (!search.score || !search.score->mate)
        return line;
    if (search.pv.size() > 128)
        return line;
    try {
        chess::Board board(decisionFen);
        std::vector<std::string> moves{candidate};
        moves.insert(moves.end(), search.pv.begin(), search.pv.end());
        int winnerMoves = 0;
        for (size_t i = 0; i < moves.size(); ++i) {
            if (board.isGameOver().second != chess::GameResult::NONE)
                throw std::runtime_error("Continuation extends past game end");
            if (i && (board.sideToMove() == chess::Color::WHITE) == search.score->whiteWinsMate)
                ++winnerMoves;
            board.makeMove(legalMove(board, moves[i]));
        }
        const auto outcome = board.isGameOver();
        if (outcome.first == chess::GameResultReason::CHECKMATE) {
            const bool whiteWon = board.sideToMove() == chess::Color::BLACK;
            line.mateProven =
                whiteWon == search.score->whiteWinsMate && winnerMoves == std::abs(search.score->whiteValue);
        }
    } catch (const std::exception&) {
        line.mateProven = false;
    }
    return line;
}

EngineFeedback buildEngineFeedback(const std::string& decisionFen, const std::string& solutionMove,
                                   const std::string& wrongMove, const EngineSearch& solution,
                                   const EngineSearch& wrong) {
    EngineFeedback result;
    result.decisionFen = decisionFen;
    result.solutionMove = solutionMove;
    result.wrongMove = wrongMove;
    result.solverWhite = chess::Board(decisionFen).sideToMove() == chess::Color::WHITE;
    result.solution = inspectContinuation(decisionFen, solutionMove, solution);
    result.wrong = inspectContinuation(decisionFen, wrongMove, wrong);
    // A mate score is factual only when its legal continuation proves the same
    // winner and distance. Centipawn scores do not require a concrete PV claim.
    if (result.solution.score && result.solution.score->mate && !result.solution.mateProven)
        result.solution.score.reset();
    if (result.wrong.score && result.wrong.score->mate && !result.wrong.mateProven)
        result.wrong.score.reset();
    result.text = "Solution: " + decisionEvaluation(result.solution.score, result.solverWhite) +
                  "\nYour move: " + decisionEvaluation(result.wrong.score, result.solverWhite);
    return result;
}
} // namespace pocket

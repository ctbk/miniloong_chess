#pragma once
#include "puzzle.hpp"
#include <optional>
#include <string>
#include <vector>

namespace pocket {
struct EngineEvaluation {
    bool mate = false;
    long long whiteValue = 0;
    bool whiteWinsMate = false;
};
struct EngineSearch {
    std::optional<EngineEvaluation> score;
    std::vector<std::string> pv; // From the position AFTER the candidate move.
    std::string bestMove{};
};
struct FeedbackLine {
    std::optional<EngineEvaluation> score;
    bool mateProven = false;
};
struct EngineFeedback {
    std::string decisionFen, solutionMove, wrongMove, text;
    FeedbackLine solution, wrong;
    bool solverWhite = true;
};
std::string playerEvaluation(const std::optional<EngineEvaluation>& score, bool solverWhite);
// Terminal successor positions have objective results without requiring UCI output.
std::optional<EngineSearch> terminalEngineSearch(const std::string& fen);
FeedbackLine inspectContinuation(const std::string& decisionFen, const std::string& candidate,
                                 const EngineSearch& search);
EngineFeedback buildEngineFeedback(const std::string& decisionFen, const std::string& solutionMove,
                                   const std::string& wrongMove, const EngineSearch& solution,
                                   const EngineSearch& wrong);
} // namespace pocket

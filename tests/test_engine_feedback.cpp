#include "engine_feedback.hpp"
#include <iostream>
#include <stdexcept>

using namespace pocket;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
EngineSearch cp(int white, std::vector<std::string> pv = {}) {
    return {{EngineEvaluation{false, white, false}}, std::move(pv)};
}
EngineSearch mate(int white, bool whiteWins, std::vector<std::string> pv = {}) {
    return {{EngineEvaluation{true, white, whiteWins}}, std::move(pv)};
}

int main() {
    try {
        const std::string start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        auto comparison = buildEngineFeedback(start, "e2e4", "d2d4", cp(320), cp(40));
        check(comparison.text == "Solution: +3.2\nYour move: +0.4",
              "Feedback contains only both numerical evaluations");
        const std::string black = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 1";
        comparison = buildEngineFeedback(black, "e7e5", "d7d5", cp(-320), cp(-40));
        check(comparison.text == "Solution: +3.2\nYour move: +0.4",
              "Both scores use the solver's perspective when the solver is Black");
        comparison = buildEngineFeedback(start, "e2e4", "d2d4", cp(320), cp(500));
        check(comparison.text.find("Your move: +5.0") != std::string::npos,
              "A rejected move may still have the better numerical evaluation");

        const std::string kqk = "7k/8/5KQ1/8/8/8/8/8 w - - 0 1";
        comparison = buildEngineFeedback(kqk, "g6g7", "g6g5", mate(0, true), cp(800, {"h8h7"}));
        check(comparison.solution.mateProven && comparison.text == "Solution: #1\nYour move: +8.0",
              "A legal replayable mate is shown from the decision position");
        const std::string fool = "rnbqkbnr/pppp1ppp/8/4p3/8/5P2/PPPPP1PP/RNBQKBNR w KQkq - 0 2";
        comparison = buildEngineFeedback(fool, "g2g3", "g2g4", cp(0, {"d8e7"}),
                                         mate(-1, false, {"d8h4"}));
        check(comparison.wrong.mateProven && comparison.text == "Solution: +0.0\nYour move: -#1",
              "A validated opponent mate is shown without redundant prose");

        comparison = buildEngineFeedback(fool, "g2g3", "g2g4", cp(0), mate(-1, false, {"d8d1"}));
        check(!comparison.wrong.mateProven && !comparison.wrong.score &&
              comparison.text == "Solution: +0.0\nYour move: unavailable",
              "An illegal mating PV cannot expose an unvalidated mate score");
        comparison = buildEngineFeedback(fool, "g2g3", "g2g4", cp(0), mate(-2, false, {"d8h4"}));
        check(!comparison.wrong.score && comparison.text.find("-#") == std::string::npos,
              "Mate distance must agree with the replayable continuation");
        comparison = buildEngineFeedback(fool, "g2g3", "g2g4", cp(0), mate(-2, false, {"d8e7"}));
        check(!comparison.wrong.score, "A truncated mating PV is unavailable rather than factual");
        auto overlong = mate(-1, false); overlong.pv.assign(129, "d8h4");
        comparison = buildEngineFeedback(fool, "g2g3", "g2g4", cp(0), overlong);
        check(!comparison.wrong.score, "Overlong mate evidence is bounded and suppressed");

        const auto terminalMate = terminalEngineSearch("7k/6Q1/6K1/8/8/8/8/8 b - - 1 1");
        check(terminalMate && terminalMate->score && terminalMate->score->mate &&
              terminalMate->score->whiteWinsMate && terminalMate->score->whiteValue == 0,
              "An already checkmated successor has an objective zero-distance result");
        const auto terminalDraw = terminalEngineSearch("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
        check(terminalDraw && terminalDraw->score && !terminalDraw->score->mate &&
              terminalDraw->score->whiteValue == 0,
              "An already drawn successor has an objective zero evaluation");
        check(!terminalEngineSearch(start), "A live position still requires an engine search");
        std::cout << "Engine numerical feedback tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}

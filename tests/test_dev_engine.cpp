#include "dev_engine.hpp"
#include "engine_process.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <fstream>
#include <cstdio>
#include <unistd.h>

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int main(int argc, char** argv) {
    // The same executable is a deterministic fake UCI child when spawned with no arguments.
    if (getenv("POCKET_FAKE_ENGINE_CHILD")) {
        bool threads = false, hash = false, position = false, multiPV = false;
        int searches = 0;
        if (const auto* trace = getenv("POCKET_FAKE_ENGINE_TRACE")) { std::ofstream log(trace, std::ios::app); log << "launch\n"; }
        for (std::string line; std::getline(std::cin, line);) {
            if (line == "transport-lines") std::cout << "first\r\nsecond\n" << std::flush;
            if (line == "transport-long-line") std::cout << std::string(128, 'x') << '\n' << std::flush;
            if (line == "uci") std::cout << "id name Test engine\nuciok\n" << std::flush;
            if (line == "setoption name Threads value 1") threads = true;
            if (line == "setoption name Hash value 16") hash = true;
            if (line == "setoption name MultiPV value 2") multiPV = true;
            if (line == "isready") std::cout << "readyok\n" << std::flush;
            if (line.rfind("position fen ", 0) == 0) {
                position = true;
                if (getenv("POCKET_FAKE_ENGINE_STALL") || line.find("stall") != std::string::npos) std::this_thread::sleep_for(std::chrono::seconds(3));
                if (line.find("crash") != std::string::npos) return 2;
            }
            if (line == "go movetime 500") {
                if (!threads || !hash || !position) return 3;
                std::cout << "info depth 1 score cp 20 pv e2e4\ninfo depth 2 score cp 125 pv e2e4\n"
                             "info depth 3 score cp 999 lowerbound pv d2d4\nbestmove " <<
                    (getenv("POCKET_FAKE_ENGINE_BAD_BESTMOVE") ? "d2d4\n" : "e2e4\n") << std::flush;
            }
            if (line == "go movetime 1000") {
                if (!threads || !hash || !position) return 3;
                // No score or PV: play-on must use UCI bestmove itself.
                std::cout << "bestmove e2e4\n" << std::flush;
            }
            if (line.rfind("go movetime 500 searchmoves ", 0) == 0) {
                if (!threads || !hash || !position || !multiPV || ++searches != 1) return 4;
                if (const auto* trace = getenv("POCKET_FAKE_ENGINE_TRACE")) { std::ofstream log(trace, std::ios::app); log << "search\n"; }
                if (getenv("POCKET_FAKE_ENGINE_MISSING")) {
                    std::cout << "info depth 1 multipv 1 score cp 25 pv e2e4 e7e5\nbestmove e2e4\n" << std::flush;
                } else if (line == "go movetime 500 searchmoves e7e5 d7d5") {
                    std::cout << "info depth 1 multipv 1 score cp 125 pv e7e5 g1f3\n"
                                 "info depth 1 multipv 2 score cp -40 pv d7d5 e4d5\nbestmove e7e5\n" << std::flush;
                } else if (getenv("POCKET_FAKE_ENGINE_MATE")) {
                    std::cout << "info depth 8 multipv 1 score mate 2 pv a2e6 d7d8 f7f8\n"
                                 "info depth 8 multipv 2 score cp -200 pv a2b3 d7d8\n"
                                 "bestmove a2e6\n" << std::flush;
                } else {
                    std::cout << "info depth 1 multipv 1 score cp 125 pv e2e4 e7e5\n"
                                 "info depth 1 multipv 2 score cp -40 pv d2d4 d7d5\n"
                                 "info depth 2 multipv 1 score cp 50 pv d2d4 d7d5\n"
                                 "info depth 2 multipv 2 score cp 25 pv e2e4 e7e5\n"
                                 "info depth 3 multipv 2 score cp 999 lowerbound pv e2e4 e7e5\n"
                                 "info depth 3 multipv 1 score cp 999 pv g1f3\n"
                                 "info depth 3 multipv 1 score cp 999\n"
                                 "bestmove d2d4\n" << std::flush;
                }
            }
            if (line == "quit") return 0;
        }
        return 0;
    }
    const std::string fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    std::atomic<bool> cancelled{false};
    if (argc == 2) {
        std::cout << pocket::playerEvaluation(pocket::analyzeContinuation(argv[1], fen, cancelled).score, true) << '\n';
        return 0;
    }
    const auto white = pocket::parseEngineScore("info depth 10 score cp 125 pv e2e4", false);
    check(white && !white->mate && white->whiteValue == 125, "White score");
    const auto black = pocket::parseEngineScore("info score cp 125 pv e7e5", true);
    check(black && !black->mate && black->whiteValue == -125, "Black score normalized to White");
    const auto winning = pocket::parseEngineScore("info score mate -3 pv e2e4", true);
    check(winning && winning->mate && winning->whiteValue == 3 && winning->whiteWinsMate, "Mate sign normalization");
    const auto losing = pocket::parseEngineScore("info score mate 2", true);
    check(losing && losing->mate && losing->whiteValue == -2 && !losing->whiteWinsMate, "Black winning mate");
    const auto terminal = pocket::parseEngineScore("info score mate 0", true);
    check(terminal && terminal->mate && terminal->whiteValue == 0 && terminal->whiteWinsMate, "Already mated position");
    const auto terminalWithoutEngine = pocket::analyzeContinuation(
        "/nonexistent/pocket-chess-engine", "7k/6Q1/6K1/8/8/8/8/8 b - - 1 1", cancelled);
    check(terminalWithoutEngine.score && terminalWithoutEngine.score->mate &&
          terminalWithoutEngine.score->whiteWinsMate,
          "Terminal positions are evaluated without launching Stockfish");
    const auto multiPv = pocket::parseEngineScore("info depth 10 multipv 2 score cp -125 pv e7e5", true);
    check(multiPv && !multiPv->mate && multiPv->whiteValue == 125,
          "MultiPV audit scores use the same White-perspective conversion");
    check(!pocket::parseEngineScore("info multipv 2 score mate 3 upperbound pv e7e5", true),
          "MultiPV mate bounds are not exact evaluations");
    check(!pocket::parseEngineScore("info score cp 100 lowerbound", false), "Bound is not exact evaluation");
    check(!pocket::parseEngineScore("info string score cp 999", false), "Ignore diagnostic strings");
    check(!pocket::parseEngineScore("info score cp broken", false), "Ignore malformed score");
    setenv("POCKET_FAKE_ENGINE_CHILD", "1", 1);
    const std::string self = argv[0];
    {
        pocket::EngineProcess process(self);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        for (int request = 0; request < 2; ++request) {
            process.send("transport-lines");
            check(process.line(deadline) == "first" && process.line(deadline) == "second",
                  "Shared transport handles CRLF, buffered lines and repeated requests on one child");
        }
        cancelled = true;
        bool stopped = false;
        try { process.line(deadline, &cancelled); }
        catch (const std::runtime_error& error) { stopped = std::string(error.what()) == "engine cancelled"; }
        cancelled = false;
        check(stopped, "Shared transport accepts production cancellation without requiring it for audit reads");
        process.send("quit");
    }
    {
        pocket::EngineProcess process(self, 64);
        process.send("transport-long-line");
        bool oversized = false;
        try { process.line(std::chrono::steady_clock::now() + std::chrono::seconds(2)); }
        catch (const std::runtime_error& error) { oversized = std::string(error.what()) == "engine output line too long"; }
        check(oversized, "Shared transport enforces the caller's output buffer limit");
    }
    const auto trace = self + ".uci-trace";
    std::remove(trace.c_str());
    setenv("POCKET_FAKE_ENGINE_TRACE", trace.c_str(), 1);
    const auto candidates = pocket::analyzeCandidates(self, fen, "e2e4", "d2d4", cancelled);
    unsetenv("POCKET_FAKE_ENGINE_TRACE");
    std::ifstream log(trace); const std::string transcript((std::istreambuf_iterator<char>(log)), {});
    std::remove(trace.c_str());
    check(transcript == "launch\nsearch\n", "A comparison uses exactly one process and one 500ms restricted MultiPV search");
    check(candidates.first.score && candidates.first.score->whiteValue == 25 &&
          candidates.second.score && candidates.second.score->whiteValue == 50 &&
          candidates.first.pv == std::vector<std::string>{"e7e5"} &&
          candidates.second.pv == std::vector<std::string>{"d7d5"},
          "Root moves identify scores despite swapped ranks, bounds, unknown roots and missing PVs");
    setenv("POCKET_FAKE_ENGINE_MATE", "1", 1);
    const std::string mateFen = "q5nr/1ppknQpp/3p4/1P2p3/4P3/B1PP1b2/B5PP/5K2 w - - 1 18";
    const auto mateCandidates = pocket::analyzeCandidates(self, mateFen, "a2e6", "a2b3", cancelled);
    const auto mateFeedback = pocket::buildEngineFeedback(mateFen, "a2e6", "a2b3", mateCandidates.first, mateCandidates.second);
    check(mateFeedback.solution.mateProven && mateFeedback.text.find("Solution: #2") == 0,
          "Root mate distances are converted without double-counting the candidate move");
    unsetenv("POCKET_FAKE_ENGINE_MATE");
    const std::string blackFen = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1";
    const auto blackCandidates = pocket::analyzeCandidates(self, blackFen, "e7e5", "d7d5", cancelled);
    const auto blackFeedback = pocket::buildEngineFeedback(blackFen, "e7e5", "d7d5", blackCandidates.first, blackCandidates.second);
    check(blackCandidates.first.score->whiteValue == -125 && blackCandidates.second.score->whiteValue == 40 &&
          blackFeedback.text == "Solution: +1.2\nYour move: -0.4", "Restricted root scores keep Black's solving perspective");
    setenv("POCKET_FAKE_ENGINE_MISSING", "1", 1);
    bool missingCandidate = false;
    try { pocket::analyzeCandidates(self, fen, "e2e4", "d2d4", cancelled); }
    catch (const std::exception&) { missingCandidate = true; }
    unsetenv("POCKET_FAKE_ENGINE_MISSING");
    check(missingCandidate, "A missing candidate is an engine error, never the other candidate's score");
    const std::string terminalDecision = "7k/8/5KQ1/8/8/8/8/8 w - - 0 1";
    const auto terminals = pocket::analyzeCandidates("/nonexistent/pocket-chess-engine", terminalDecision,
                                                    "g6g7", "g6f7", cancelled);
    check(pocket::buildEngineFeedback(terminalDecision, "g6g7", "g6f7", terminals.first, terminals.second).text ==
          "Solution: #1\nYour move: +0.0", "Two terminal candidates need no process and retain objective mate/draw results");
    const auto exact = pocket::analyzeContinuation(self, fen, cancelled);
    const auto reply = pocket::analyzeContinuation(self, fen, cancelled, 5000, 1000);
    check(reply.bestMove == "e2e4" && !reply.score, "Play-on uses bestmove with a one-second budget, Threads=1 and Hash=16");
    check(exact.score && exact.score->whiteValue == 125 && exact.pv == std::vector<std::string>{"e2e4"},
          "PV belongs to the exact score's info line, not a later bound-only line");
    setenv("POCKET_FAKE_ENGINE_BAD_BESTMOVE", "1", 1);
    check(pocket::analyzeContinuation(self, fen, cancelled).pv.empty(), "Mismatched bestmove/PV is not replayable evidence");
    unsetenv("POCKET_FAKE_ENGINE_BAD_BESTMOVE");
    for (const auto& mode : {std::string("stall"), std::string("crash")}) {
        bool failed = false;
        const auto start = std::chrono::steady_clock::now();
        try { pocket::analyzeContinuation(self, mode, cancelled, 100); }
        catch (const std::exception&) { failed = true; }
        check(failed && std::chrono::steady_clock::now()-start < std::chrono::seconds(2), "Timeout/crash is bounded and reaped");
    }
    bool missing = false;
    try { pocket::analyzeContinuation("/nonexistent/pocket-chess-engine", fen, cancelled); }
    catch (const std::exception&) { missing = true; }
    check(missing, "Missing binary is a recoverable error");
    pocket::DevEngine engine;
    std::atomic<int> wakes{0};
    setenv("POCKET_FAKE_ENGINE_STALL", "1", 1);
    check(engine.compare(self, fen, "e2e4", "d2d4", [&] { ++wakes; }), "Asynchronous comparison start");
    check(!engine.compare(self, fen, "e2e4", "d2d4", [&] { ++wakes; }), "Repeated comparison cannot spawn concurrent engines");
    engine.cancel();
    unsetenv("POCKET_FAKE_ENGINE_STALL");
    check(!engine.take() && wakes == 1, "Cancelled results are discarded and worker joined");
    check(engine.compare(self, fen, "e2e4", "d2d4", [&] { ++wakes; }), "Can compare again after cancellation");
    const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(10);
    std::optional<pocket::DevEngineResult> result;
    while (!(result = engine.take()) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(result.has_value(), "Async comparison result deadline (including host process startup)");
    check(result->kind == pocket::EngineTaskKind::Comparison && result->feedback.decisionFen == fen &&
          result->feedback.solutionMove == "e2e4" && result->feedback.wrongMove == "d2d4" &&
           result->feedback.solution.score && result->feedback.solution.score->whiteValue == 25 &&
          result->feedback.text.find("Solution: ") != std::string::npos && result->feedback.text.find("Your move: ") != std::string::npos,
          "Async comparison keeps both candidate identities, position-normalized scores and evaluations");
    engine.cancel();
    check(engine.compare(self, fen, "e2e4", "d2d4", [&] { ++wakes; }), "Comparison launches a restricted MultiPV search");
    result.reset();
    const auto comparisonDeadline = std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (!(result = engine.take()) && std::chrono::steady_clock::now() < comparisonDeadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(result && result->kind == pocket::EngineTaskKind::Comparison && result->feedback.solution.score &&
           result->feedback.wrong.score && result->feedback.solution.score->whiteValue == 25 && result->feedback.wrong.score->whiteValue == 50,
           "Comparison worker combines both UCI results without subtracting them");
    engine.cancel();
    check(engine.reply(self, fen, [&] { ++wakes; }), "Free-play reply launches on the bounded worker");
    result.reset();
    const auto replyDeadline = std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (!(result = engine.take()) && std::chrono::steady_clock::now() < replyDeadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(result && result->kind == pocket::EngineTaskKind::Reply && result->feedback.decisionFen == fen &&
          result->feedback.wrongMove == "e2e4" && result->feedback.text.empty(),
          "One-second reply delivers bestmove without generating a new evaluation label");
    engine.cancel();
    setenv("POCKET_FAKE_ENGINE_STALL", "1", 1);
    check(engine.reply(self, fen, [&] { ++wakes; }), "Free-play reply can start again");
    const auto cancelStart = std::chrono::steady_clock::now();
    engine.cancel();
    check(!engine.take() && std::chrono::steady_clock::now()-cancelStart < std::chrono::seconds(1),
          "Cancelling an opponent search discards its result and reaps the child promptly");
    unsetenv("POCKET_FAKE_ENGINE_STALL");
    unsetenv("POCKET_FAKE_ENGINE_CHILD");
    std::cout << "Engine subprocess tests passed\n";
}

#include "dev_engine.hpp"
#include "engine_process.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <sstream>

namespace pocket {
namespace {
using Clock = std::chrono::steady_clock;
} // namespace

std::optional<EngineEvaluation> parseEngineScore(const std::string& line, bool blackToMove) {
    std::istringstream input(line);
    std::string token, kind;
    if (!(input >> token) || token != "info")
        return {};
    bool found = false, bounded = false;
    int value = 0;
    while (input >> token) {
        if (token == "pv" || token == "string")
            break;
        if (token == "lowerbound" || token == "upperbound")
            bounded = true;
        if (token == "score") {
            if (!(input >> kind >> value) || (kind != "cp" && kind != "mate"))
                return {};
            found = true;
        }
    }
    if (!found || bounded)
        return {};
    const auto white = blackToMove ? -static_cast<long long>(value) : value;
    return EngineEvaluation{kind == "mate", white, value == 0 ? blackToMove : ((value > 0) != blackToMove)};
}
EngineSearch analyzeContinuation(const std::string& executable, const std::string& fen,
                                 const std::atomic<bool>& cancelled, int timeoutMs, int moveTimeMs) {
    if (fen.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("invalid engine FEN");
    if (auto terminal = terminalEngineSearch(fen))
        return *terminal;
    EngineProcess process(executable);
    const auto deadline = [&] { return Clock::now() + std::chrono::milliseconds(timeoutMs); };
    auto waitFor = [&](const std::string& reply) {
        const auto until = deadline();
        while (process.line(until, &cancelled) != reply) {
        }
    };
    process.send("uci");
    waitFor("uciok");
    process.send("setoption name Threads value 1");
    process.send("setoption name Hash value 16");
    process.send("ucinewgame");
    process.send("isready");
    waitFor("readyok");
    process.send("position fen " + fen);
    process.send("go movetime " + std::to_string(std::clamp(moveTimeMs, 1, 1000)));
    EngineSearch result;
    const auto until = deadline();
    for (;;) {
        const auto line = process.line(until, &cancelled);
        if (line.rfind("bestmove ", 0) == 0) {
            std::istringstream reply(line);
            std::string marker, best;
            reply >> marker >> best;
            result.bestMove = best;
            if (!result.pv.empty() && result.pv.front() != best)
                result.pv.clear();
            break;
        }
        if (auto next = parseEngineScore(line, fen.find(" b ") != std::string::npos)) {
            result.score = std::move(next);
            result.pv.clear();
            std::istringstream info(line);
            std::string token;
            while (info >> token && token != "pv") {
            }
            while (info >> token) {
                result.pv.push_back(token);
                if (result.pv.size() > 128)
                    break; // Validation rejects the overlong line.
            }
        }
    }
    process.send("quit");
    return result;
}

std::pair<EngineSearch, EngineSearch> analyzeCandidates(const std::string& executable, const std::string& fen,
                                                        const std::string& solutionMove, const std::string& wrongMove,
                                                        const std::atomic<bool>& cancelled, int timeoutMs) {
    if (fen.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("invalid engine FEN");
    if (solutionMove == wrongMove)
        throw std::runtime_error("comparison needs two different moves");
    chess::Board board(fen), solutionBoard(fen), wrongBoard(fen);
    solutionBoard.makeMove(legalMove(solutionBoard, solutionMove));
    wrongBoard.makeMove(legalMove(wrongBoard, wrongMove));
    const auto solutionTerminal = terminalEngineSearch(solutionBoard.getFen());
    const auto wrongTerminal = terminalEngineSearch(wrongBoard.getFen());
    if (solutionTerminal && wrongTerminal)
        return {*solutionTerminal, *wrongTerminal};
    EngineProcess process(executable);
    const auto deadline = [&] { return Clock::now() + std::chrono::milliseconds(timeoutMs); };
    auto waitFor = [&](const std::string& reply) {
        const auto until = deadline();
        while (process.line(until, &cancelled) != reply) {
        }
    };
    process.send("uci");
    waitFor("uciok");
    process.send("setoption name Threads value 1");
    process.send("setoption name Hash value 16");
    process.send("setoption name MultiPV value 2");
    process.send("ucinewgame");
    process.send("isready");
    waitFor("readyok");
    process.send("position fen " + fen);
    process.send("go movetime 500 searchmoves " + solutionMove + " " + wrongMove);
    EngineSearch solution, wrong;
    const bool solverWhite = board.sideToMove() == chess::Color::WHITE;
    const auto until = deadline();
    for (;;) {
        const auto line = process.line(until, &cancelled);
        if (line.rfind("bestmove ", 0) == 0)
            break;
        auto score = parseEngineScore(line, !solverWhite);
        if (!score)
            continue;
        std::istringstream info(line);
        std::string token;
        while (info >> token && token != "pv") {
        }
        std::vector<std::string> pv;
        while (info >> token) {
            pv.push_back(token);
            if (pv.size() > 129)
                break;
        }
        if (pv.empty() || pv.size() > 129)
            continue;
        auto* candidate = pv.front() == solutionMove ? &solution : pv.front() == wrongMove ? &wrong : nullptr;
        if (!candidate)
            continue;
        // MultiPV ranks can swap. Associate each exact score with its root move,
        // then adapt the root PV/distance to the existing successor validator.
        if (score->mate && score->whiteWinsMate == solverWhite) {
            const auto distance = std::abs(score->whiteValue);
            if (distance == 0)
                continue;
            score->whiteValue = (score->whiteWinsMate ? 1 : -1) * (distance - 1);
        }
        candidate->score = score;
        candidate->pv.assign(pv.begin() + 1, pv.end());
    }
    process.send("quit");
    if (solutionTerminal)
        solution = *solutionTerminal;
    if (wrongTerminal)
        wrong = *wrongTerminal;
    if (!solution.score || !wrong.score)
        throw std::runtime_error("engine omitted a candidate's exact evaluation");
    return {solution, wrong};
}

DevEngine::~DevEngine() {
    cancel();
}
void DevEngine::cancel() {
    cancelled = true;
    if (worker.joinable())
        worker.join();
    running = false;
    std::lock_guard<std::mutex> lock(mutex);
    result.reset();
}
bool DevEngine::compare(const std::string& executable, const std::string& decisionFen, const std::string& solutionMove,
                        const std::string& wrongMove, std::function<void()> wake) {
    return startTask(
        EngineTaskKind::Comparison,
        [executable, decisionFen, solutionMove, wrongMove](const std::atomic<bool>& cancelled) {
            const auto [solution, wrong] =
                analyzeCandidates(executable, decisionFen, solutionMove, wrongMove, cancelled);
            return buildEngineFeedback(decisionFen, solutionMove, wrongMove, solution, wrong);
        },
        std::move(wake));
}
bool DevEngine::startTask(EngineTaskKind kind, std::function<EngineFeedback(const std::atomic<bool>&)> task,
                          std::function<void()> wake) {
    if (running)
        return false;
    cancel();
    cancelled = false;
    running = true;
    worker = std::thread([this, kind, task = std::move(task), wake = std::move(wake)] {
        EngineFeedback feedback;
        try {
            feedback = task(cancelled);
        } catch (const std::exception& error) {
            if (!cancelled)
                std::cerr << "Engine: " << error.what() << '\n';
            feedback.text = "Engine error";
        }
        if (!cancelled) {
            std::lock_guard<std::mutex> lock(mutex);
            result = DevEngineResult{kind, std::move(feedback)};
        }
        running = false;
        wake();
    });
    return true;
}
bool DevEngine::reply(const std::string& executable, const std::string& fen, std::function<void()> wake) {
    return startTask(
        EngineTaskKind::Reply,
        [executable, fen](const std::atomic<bool>& cancelled) {
            EngineFeedback result;
            result.decisionFen = fen;
            result.wrongMove = analyzeContinuation(executable, fen, cancelled, 5000, 1000).bestMove;
            return result;
        },
        std::move(wake));
}
std::optional<DevEngineResult> DevEngine::take() {
    std::lock_guard<std::mutex> lock(mutex);
    auto value = std::move(result);
    result.reset();
    return value;
}
} // namespace pocket

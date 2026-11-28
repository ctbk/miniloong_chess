#include "dev_engine.hpp"
#include "engine_process.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
using Clock = std::chrono::steady_clock;

struct Options {
    std::string database, engine, output;
    int moveTimeMs = 200, timeoutMs = 5000, limit = 0;
    int jobs = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    bool resume = false;
};

void usage(const char* program) {
    std::cerr << "Usage: " << program
              << " --database PACK.sqlite3 --engine STOCKFISH --output RESULTS.tsv\n"
                 "       [--movetime 200] [--timeout 5000] [--jobs N] [--limit N] [--resume]\n";
}

int positive(const std::string& value, const char* option, bool allowZero = false) {
    size_t used = 0;
    const long parsed = std::stol(value, &used);
    if (used != value.size() || parsed < (allowZero ? 0 : 1) || parsed > 1000000000L)
        throw std::runtime_error(std::string("Invalid ") + option + ": " + value);
    return static_cast<int>(parsed);
}

Options arguments(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        auto value = [&]() -> std::string {
            if (++i == argc) throw std::runtime_error("Missing value for " + argument);
            return argv[i];
        };
        if (argument == "--database") options.database = value();
        else if (argument == "--engine") options.engine = value();
        else if (argument == "--output") options.output = value();
        else if (argument == "--movetime") options.moveTimeMs = positive(value(), "--movetime");
        else if (argument == "--timeout") options.timeoutMs = positive(value(), "--timeout");
        else if (argument == "--jobs") options.jobs = positive(value(), "--jobs");
        else if (argument == "--limit") options.limit = positive(value(), "--limit", true);
        else if (argument == "--resume") options.resume = true;
        else if (argument == "--help" || argument == "-h") { usage(argv[0]); std::exit(0); }
        else throw std::runtime_error("Unknown option: " + argument);
    }
    if (options.database.empty() || options.engine.empty() || options.output.empty())
        throw std::runtime_error("--database, --engine and --output are required");
    if (options.moveTimeMs > 10000) throw std::runtime_error("--movetime must be at most 10000 ms");
    if (options.jobs > 256) throw std::runtime_error("--jobs must be at most 256");
    return options;
}

class ProgressBar {
public:
    explicit ProgressBar(size_t total) : total_(total), started_(Clock::now()) {}
    void advance() {
        const size_t done = ++done_;
        const auto now = Clock::now();
        std::lock_guard<std::mutex> lock(mutex_);
        if (done != total_ && now-lastDraw_ < std::chrono::milliseconds(100)) return;
        lastDraw_ = now;
        const double elapsed = std::chrono::duration<double>(now-started_).count();
        const double rate = elapsed > 0 ? done/elapsed : 0;
        const double fraction = total_ ? static_cast<double>(done)/total_ : 1;
        constexpr int width = 30;
        const int filled = static_cast<int>(fraction*width);
        std::cerr << '\r' << '[';
        for (int i = 0; i < width; ++i) std::cerr << (i < filled ? '=' : (i == filled && done < total_ ? '>' : ' '));
        std::cerr << "] " << done << '/' << total_ << ' ' << std::fixed << std::setprecision(1)
                  << fraction*100 << "%  " << rate << "/s  elapsed " << duration(elapsed);
        if (done < total_ && rate > 0) std::cerr << "  ETA " << duration((total_-done)/rate);
        std::cerr << "     " << std::flush;
        if (done == total_) std::cerr << '\n';
    }
    double seconds() const { return std::chrono::duration<double>(Clock::now()-started_).count(); }
private:
    static std::string duration(double seconds) {
        const auto value = static_cast<long long>(std::max(0.0, seconds));
        std::ostringstream output;
        if (value >= 3600) output << value/3600 << 'h' << std::setw(2) << std::setfill('0') << value%3600/60 << 'm';
        else if (value >= 60) output << value/60 << 'm' << std::setw(2) << std::setfill('0') << value%60 << 's';
        else output << value << 's';
        return output.str();
    }
    size_t total_; std::atomic<size_t> done_{0}; Clock::time_point started_, lastDraw_{};
    std::mutex mutex_;
};

class Engine {
public:
    Engine(const std::string& executable, int timeout)
        : process(executable, maximumBufferedBytes), timeoutMs(timeout) {
        process.send("uci"); waitFor("uciok");
        process.send("setoption name Threads value 1");
        process.send("setoption name Hash value 16");
        process.send("setoption name MultiPV value 1");
        process.send("isready"); waitFor("readyok");
    }
    ~Engine() { try { process.send("quit"); } catch (...) {} }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    std::map<int, pocket::EngineSearch> search(const std::string& positionCommand, int moveTimeMs, int multiPv) {
        process.send("setoption name MultiPV value " + std::to_string(multiPv));
        process.send("setoption name Clear Hash");
        process.send("ucinewgame");
        process.send("isready"); waitFor("readyok");
        process.send(positionCommand);
        process.send("go movetime " + std::to_string(moveTimeMs));
        std::map<int, pocket::EngineSearch> results;
        const bool blackToMove = sideToMoveAfter(positionCommand) == 'b';
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs + moveTimeMs);
        for (;;) {
            const std::string output = process.line(deadline);
            if (output.rfind("bestmove ", 0) == 0) {
                std::istringstream stream(output); std::string marker, best;
                stream >> marker >> best;
                if (results.count(1)) {
                    results[1].bestMove = best;
                    if (!results[1].pv.empty() && results[1].pv.front() != best) results[1].pv.clear();
                }
                return results;
            }
            parseInfo(output, blackToMove, results);
        }
    }

private:
    static constexpr size_t maximumBufferedBytes = 131072;
    pocket::EngineProcess process;
    int timeoutMs;
    void waitFor(const std::string& expected) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
        while (process.line(deadline) != expected) {}
    }
    static char sideToMoveAfter(const std::string& command) {
        const auto fen = command.find("position fen ");
        const auto moves = command.find(" moves ");
        if (fen == std::string::npos || moves == std::string::npos) throw std::runtime_error("invalid position command");
        std::istringstream fields(command.substr(fen+13, moves-(fen+13)));
        std::string placement, side; fields >> placement >> side;
        int moveCount = 0; std::istringstream list(command.substr(moves+7)); std::string move;
        while (list >> move) ++moveCount;
        const bool black = (side == "b") != (moveCount % 2 != 0);
        return black ? 'b' : 'w';
    }
    static void parseInfo(const std::string& line, bool blackToMove,
                          std::map<int, pocket::EngineSearch>& results) {
        const auto score = pocket::parseEngineScore(line, blackToMove);
        if (!score) return;
        std::istringstream input(line); std::string token; int rank = 1;
        std::vector<std::string> pv;
        while (input >> token) {
            if (token == "multipv") {
                if (!(input >> rank)) return;
            } else if (token == "pv") {
                while (input >> token) { pv.push_back(token); if (pv.size() > 128) break; }
                break;
            } else if (token == "string") break;
        }
        if (pv.empty() || rank < 1) return;
        auto& result = results[rank];
        result.score = score;
        result.pv = std::move(pv);
    }
};

std::string escaped(const std::string& value) {
    std::string result;
    for (char c : value) {
        if (c == '\\') result += "\\\\";
        else if (c == '\t') result += "\\t";
        else if (c == '\n') result += "\\n";
        else if (c == '\r') result += "\\r";
        else result += c;
    }
    return result;
}

std::string jsonEscaped(const std::string& value) {
    std::ostringstream output;
    for (const unsigned char c : value) {
        switch (c) {
        case '\\': output << "\\\\"; break;
        case '"': output << "\\\""; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (c < 0x20) output << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c)
                                 << std::dec << std::setfill(' ');
            else output << c;
        }
    }
    return output.str();
}

template <typename T> std::string joined(const T& values) {
    std::ostringstream output;
    for (size_t i = 0; i < values.size(); ++i) { if (i) output << ','; output << values[i]; }
    return output.str();
}

constexpr std::array<int, 5> prototypeValues{1, 3, 3, 5, 9};
std::array<int, 5> prototypeMaterial(const chess::Board& board, chess::Color color) {
    constexpr std::array<chess::PieceType, 5> types{
        chess::PieceType::PAWN, chess::PieceType::KNIGHT, chess::PieceType::BISHOP,
        chess::PieceType::ROOK, chess::PieceType::QUEEN};
    std::array<int, 5> counts{};
    for (size_t i = 0; i < types.size(); ++i) counts[i] = board.pieces(types[i], color).count();
    return counts;
}
bool prototypeQuiet(const chess::Board& board) {
    if (board.inCheck()) return false;
    chess::Movelist legal; chess::movegen::legalmoves(legal, board);
    return std::none_of(legal.begin(), legal.end(), [&](auto move) {
        return board.isCapture(move) || move.typeOf() == chess::Move::PROMOTION;
    });
}
struct PrototypeLine {
    std::optional<pocket::EngineEvaluation> score;
    std::array<int, 5> player{}, opponent{};
    bool settled = false;
    int net() const {
        int result = 0;
        for (size_t i = 0; i < prototypeValues.size(); ++i)
            result += prototypeValues[i]*(player[i]-opponent[i]);
        return result;
    }
};
PrototypeLine prototypeLine(const std::string& decisionFen, const std::string& candidate,
                            const pocket::EngineSearch& search) {
    PrototypeLine result; result.score = search.score;
    chess::Board board(decisionFen); const auto player = board.sideToMove();
    const auto ownBefore = prototypeMaterial(board, player), otherBefore = prototypeMaterial(board, ~player);
    bool previousQuiet = false, lastQuiet = false;
    try {
        std::vector<std::string> moves{candidate}; moves.insert(moves.end(), search.pv.begin(), search.pv.end());
        for (size_t i = 0; i < moves.size(); ++i) {
            if (board.isGameOver().second != chess::GameResult::NONE) return result;
            const auto move = pocket::legalMove(board, moves[i]);
            const bool quietMove = !board.isCapture(move) && move.typeOf() != chess::Move::PROMOTION;
            board.makeMove(move);
            previousQuiet = lastQuiet; lastQuiet = quietMove && prototypeQuiet(board);
            // Unlike production's arbitrary PV endpoint test, freeze the first
            // completed forcing phase and ignore later strategic play.
            if (i+1 >= 4 && previousQuiet && lastQuiet) {
                const auto ownAfter = prototypeMaterial(board, player), otherAfter = prototypeMaterial(board, ~player);
                for (size_t piece = 0; piece < prototypeValues.size(); ++piece) {
                    result.player[piece] = ownAfter[piece]-ownBefore[piece];
                    result.opponent[piece] = otherAfter[piece]-otherBefore[piece];
                }
                result.settled = true; return result;
            }
        }
    } catch (const std::exception&) {}
    return result;
}
struct PrototypeFeedback {
    std::string text, reason;
    PrototypeLine solution, wrong;
};
PrototypeFeedback prototypeFeedback(const std::string& decisionFen, const std::string& solutionMove,
                                    const std::string& wrongMove, const pocket::EngineSearch& solutionSearch,
                                    const pocket::EngineSearch& wrongSearch) {
    PrototypeFeedback result;
    result.solution = prototypeLine(decisionFen, solutionMove, solutionSearch);
    result.wrong = prototypeLine(decisionFen, wrongMove, wrongSearch);
    const auto& solution = result.solution; const auto& wrong = result.wrong;
    if ((solution.score && solution.score->mate) || (wrong.score && wrong.score->mate)) {
        result.reason = "mate_policy"; return result;
    }
    if (!solution.score || !wrong.score) { result.reason = "missing_score"; return result; }
    if (!solution.settled && !wrong.settled) { result.reason = "both_lines_unsettled"; return result; }
    if (!solution.settled) { result.reason = "solution_line_unsettled"; return result; }
    if (!wrong.settled) { result.reason = "second_best_line_unsettled"; return result; }
    const bool solverWhite = chess::Board(decisionFen).sideToMove() == chess::Color::WHITE;
    const double sign = solverWhite ? 1.0 : -1.0;
    const double solutionCp = solution.score->whiteValue*sign, wrongCp = wrong.score->whiteValue*sign;
    const int solutionNet = solution.net(), wrongNet = wrong.net(), difference = solutionNet-wrongNet;
    if (wrongNet < 0 && solutionNet >= 0 && wrongCp <= wrongNet*100 &&
        solutionCp-wrongCp >= difference*100) {
        result.text = "Your move loses material."; result.reason = "concrete_claim"; return result;
    }
    if (solutionNet > 0 && difference > 0 && solutionCp >= solutionNet*100 &&
        solutionCp-wrongCp >= difference*100) {
        result.text = "The solution wins more material."; result.reason = "concrete_claim"; return result;
    }
    result.reason = difference ? "score_or_compensation_gate" : "no_material_difference";
    return result;
}

std::string field(const std::string& text, const std::string& prefix) {
    const auto start = text.find(prefix);
    if (start == std::string::npos) return {};
    const auto value = start + prefix.size(), end = text.find('\n', value);
    return text.substr(value, end == std::string::npos ? end : end-value);
}

std::string kind(const pocket::EngineFeedback& feedback) {
    if ((feedback.solution.score && feedback.solution.score->mate) ||
        (feedback.wrong.score && feedback.wrong.score->mate)) return "mate_evaluation";
    if (!feedback.solution.score || !feedback.wrong.score) return "unavailable_evaluation";
    return "evaluation_only";
}

std::string position(const std::string& fen, const std::vector<std::string>& moves) {
    std::ostringstream result; result << "position fen " << fen << " moves";
    for (const auto& move : moves) result << ' ' << move;
    return result.str();
}

struct PuzzleRow {
    long long key = 0;
    std::string id, fen, moves, rating, themes;
};

struct AuditRow {
    PuzzleRow puzzle;
    std::string decisionFen, solution, second, best, status = "ok", explanationKind = "not_evaluated";
    std::string feedbackText, solutionEval, secondEval, gap, error;
    std::string prototypeText, prototypeReason = "not_evaluated";
    bool prototypeSolutionSettled = false, prototypeSecondSettled = false;
    int prototypeSolutionNet = 0, prototypeSecondNet = 0;
};

AuditRow analyze(const PuzzleRow& puzzle, Engine& engine, int moveTimeMs) {
    AuditRow result; result.puzzle = puzzle;
    try {
        std::vector<std::string> moves; std::istringstream moveStream(puzzle.moves); std::string move;
        while (moveStream >> move) moves.push_back(move);
        if (moves.size() < 2) throw std::runtime_error("puzzle has no solver move");
        chess::Board board(puzzle.fen); board.makeMove(pocket::legalMove(board, moves[0]));
        result.decisionFen = board.getFen(); result.solution = moves[1];
        const auto discovery = engine.search(position(puzzle.fen, {moves[0]}), moveTimeMs, 2);
        if (discovery.count(1) && !discovery.at(1).pv.empty()) result.best = discovery.at(1).pv.front();
        if (!discovery.count(2) || discovery.at(2).pv.empty()) {
            result.status = "fewer_than_two_moves";
            return result;
        }
        result.second = discovery.at(2).pv.front();
        pocket::legalMove(board, result.second);
        if (result.second == result.solution) result.status = "second_best_is_solution";
        auto candidateSearch = [&](const std::string& candidate) {
            auto after = board; after.makeMove(pocket::legalMove(after, candidate));
            if (auto terminal = pocket::terminalEngineSearch(after.getFen())) return *terminal;
            const auto searches = engine.search(position(puzzle.fen, {moves[0], candidate}), moveTimeMs, 1);
            return searches.count(1) ? searches.at(1) : pocket::EngineSearch{};
        };
        const auto solutionSearch = candidateSearch(result.solution);
        const auto secondSearch = candidateSearch(result.second);
        const auto feedback = pocket::buildEngineFeedback(
            result.decisionFen, result.solution, result.second, solutionSearch, secondSearch);
        result.explanationKind = kind(feedback); result.feedbackText = feedback.text;
        result.solutionEval = field(feedback.text, "Solution: ");
        result.secondEval = field(feedback.text, "Your move: ");
        const auto prototype = prototypeFeedback(
            result.decisionFen, result.solution, result.second, solutionSearch, secondSearch);
        result.prototypeText = prototype.text; result.prototypeReason = prototype.reason;
        result.prototypeSolutionSettled = prototype.solution.settled;
        result.prototypeSecondSettled = prototype.wrong.settled;
        result.prototypeSolutionNet = prototype.solution.net();
        result.prototypeSecondNet = prototype.wrong.net();
        if (feedback.solution.score && feedback.wrong.score &&
            !feedback.solution.score->mate && !feedback.wrong.score->mate) {
            const double sign = feedback.solverWhite ? 1.0 : -1.0;
            std::ostringstream value; value << std::fixed << std::setprecision(2)
                << (feedback.solution.score->whiteValue-feedback.wrong.score->whiteValue)*sign/100.0;
            result.gap = value.str();
        }
    } catch (const std::exception& exception) {
        result.status = "error"; result.error = exception.what();
    }
    return result;
}

long long resumeKey(const Options& options, std::map<std::string, long long>& statuses,
                    std::map<std::string, long long>& kinds,
                    std::map<std::string, long long>& prototypeReasons) {
    std::ifstream input(options.output);
    if (!input) return 0;
    if (!options.resume) throw std::runtime_error("Output exists; use --resume or choose another path");
    std::string line; long long last = 0;
    std::getline(input, line);
    while (std::getline(input, line)) {
        std::vector<std::string> columns; std::istringstream row(line); std::string column;
        while (std::getline(row, column, '\t')) columns.push_back(column);
        if (columns.size() < 16) continue;
        try { last = std::max(last, std::stoll(columns[0])); } catch (...) { continue; }
        ++statuses[columns[8]]; ++kinds[columns[9]]; ++prototypeReasons[columns[15]];
    }
    return last;
}

void summary(const Options& options, long long total, const std::map<std::string, long long>& statuses,
             const std::map<std::string, long long>& kinds,
             const std::map<std::string, long long>& prototypeReasons,
             double seconds) {
    std::ofstream output(options.output + ".summary.json.tmp");
    auto object = [&](const auto& values) {
        output << "{"; bool first = true;
        for (const auto& [name, count] : values) {
            if (!first) output << ','; first = false;
            output << "\n      \"" << name << "\": " << count;
        }
        if (!values.empty()) output << '\n' << "    ";
        output << "}";
    };
    output << "{\n  \"database\": \"" << jsonEscaped(options.database) << "\",\n"
           << "  \"engine\": \"" << jsonEscaped(options.engine) << "\",\n"
           << "  \"movetime_ms_per_position\": " << options.moveTimeMs << ",\n"
           << "  \"positions_per_completed_puzzle\": 3,\n"
           << "  \"rows\": " << total << ",\n"
           << "  \"elapsed_seconds_this_run\": " << std::fixed << std::setprecision(3) << seconds << ",\n"
           << "  \"statuses\": "; object(statuses);
    output << ",\n  \"explanation_kinds\": "; object(kinds);
    output << ",\n  \"forcing_prototype_reasons\": "; object(prototypeReasons);
    long long evaluated = 0;
    for (const auto& [name, count] : kinds) if (name != "not_evaluated") evaluated += count;
    output << ",\n  \"evaluated_comparisons\": " << evaluated
           << ",\n  \"explanation_kind_percentages\": {";
    bool firstPercentage = true;
    for (const auto& [name, count] : kinds) {
        if (name == "not_evaluated") continue;
        if (!firstPercentage) output << ','; firstPercentage = false;
        output << "\n    \"" << name << "\": " << std::fixed << std::setprecision(3)
               << (evaluated ? 100.0*count/evaluated : 0.0);
    }
    if (!firstPercentage) output << '\n' << "  ";
    output << '}';
    output << "\n}\n"; output.close();
    if (std::rename((options.output + ".summary.json.tmp").c_str(),
                    (options.output + ".summary.json").c_str()))
        throw std::runtime_error("Cannot replace summary file");
}

} // namespace

int main(int argc, char** argv) {
    sqlite3* database = nullptr; sqlite3_stmt* statement = nullptr;
    try {
        const Options options = arguments(argc, argv);
        std::map<std::string, long long> statuses, kinds, prototypeReasons;
        const long long startKey = resumeKey(options, statuses, kinds, prototypeReasons);
        const bool append = startKey > 0;
        std::ofstream output(options.output, append ? std::ios::app : std::ios::trunc);
        if (!output) throw std::runtime_error("Cannot open output: " + options.output);
        if (!append) output << "puzzle_key\tid\trating\tthemes\tdecision_fen\tsolution_move\tsecond_best_move\tengine_best_move\tstatus\texplanation_kind\ttext\tsolution_evaluation\tsecond_best_evaluation\tevaluation_gap_pawns\tprototype_text\tprototype_reason\tprototype_solution_settled\tprototype_second_best_settled\tprototype_solution_net\tprototype_second_best_net\terror\n";

        const std::string uri = "file:" + options.database + "?mode=ro";
        if (sqlite3_open_v2(uri.c_str(), &database, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) != SQLITE_OK)
            throw std::runtime_error("Cannot open database: " + std::string(sqlite3_errmsg(database)));
        const char* sql = "SELECT puzzle_key,id,fen,moves,rating,themes FROM puzzles WHERE puzzle_key>? ORDER BY puzzle_key";
        if (sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(database));
        sqlite3_bind_int64(statement, 1, startKey);
        std::vector<PuzzleRow> puzzles;
        int step = SQLITE_ROW;
        while ((!options.limit || static_cast<int>(puzzles.size()) < options.limit) &&
               (step = sqlite3_step(statement)) == SQLITE_ROW) {
            const auto textColumn = [&](int index) { const auto* value = sqlite3_column_text(statement, index); return value ? reinterpret_cast<const char*>(value) : ""; };
            puzzles.push_back(PuzzleRow{sqlite3_column_int64(statement, 0), textColumn(1), textColumn(2),
                                        textColumn(3), textColumn(4), textColumn(5)});
        }
        if (step != SQLITE_DONE && (!options.limit || static_cast<int>(puzzles.size()) < options.limit))
            throw std::runtime_error(sqlite3_errmsg(database));
        sqlite3_finalize(statement); statement = nullptr; sqlite3_close(database); database = nullptr;

        long long total = 0;
        for (const auto& [_, count] : statuses) total += count;
        if (puzzles.empty()) {
            summary(options, total, statuses, kinds, prototypeReasons, 0);
            std::cerr << "No pending puzzles\n";
            return 0;
        }
        const size_t workerCount = std::min(puzzles.size(), static_cast<size_t>(options.jobs));
        std::vector<std::unique_ptr<Engine>> engines;
        for (size_t i = 0; i < workerCount; ++i)
            engines.push_back(std::make_unique<Engine>(options.engine, options.timeoutMs));
        std::cerr << "Analyzing " << puzzles.size() << " puzzles with " << workerCount << " workers\n";
        ProgressBar progress(puzzles.size());
        std::vector<std::unique_ptr<AuditRow>> results(puzzles.size());
        std::atomic<size_t> next{0}; std::mutex resultMutex; std::condition_variable ready;
        std::vector<std::thread> workers;
        for (size_t worker = 0; worker < workerCount; ++worker) {
            workers.emplace_back([&, worker] {
                for (;;) {
                    const size_t index = next++;
                    if (index >= puzzles.size()) break;
                    auto result = std::make_unique<AuditRow>(
                        analyze(puzzles[index], *engines[worker], options.moveTimeMs));
                    {
                        std::lock_guard<std::mutex> lock(resultMutex);
                        results[index] = std::move(result);
                    }
                    ready.notify_all(); progress.advance();
                }
            });
        }
        for (size_t index = 0; index < puzzles.size(); ++index) {
            std::unique_ptr<AuditRow> row;
            {
                std::unique_lock<std::mutex> lock(resultMutex);
                ready.wait(lock, [&] { return static_cast<bool>(results[index]); });
                row = std::move(results[index]);
            }
            ++statuses[row->status]; ++kinds[row->explanationKind];
            ++prototypeReasons[row->prototypeReason]; ++total;
            const auto& p = row->puzzle;
            output << p.key << '\t' << escaped(p.id) << '\t' << p.rating << '\t' << escaped(p.themes) << '\t'
                   << escaped(row->decisionFen) << '\t' << row->solution << '\t' << row->second << '\t' << row->best << '\t'
                   << row->status << '\t' << row->explanationKind << '\t' << escaped(row->feedbackText) << '\t'
                   << row->solutionEval << '\t' << row->secondEval << '\t' << row->gap << '\t'
                   << row->prototypeText << '\t' << row->prototypeReason << '\t'
                   << row->prototypeSolutionSettled << '\t' << row->prototypeSecondSettled << '\t'
                   << row->prototypeSolutionNet << '\t' << row->prototypeSecondNet
                   << '\t' << escaped(row->error) << '\n' << std::flush;
        }
        for (auto& worker : workers) worker.join();
        summary(options, total, statuses, kinds, prototypeReasons, progress.seconds());
        std::cerr << "Wrote " << puzzles.size() << " rows to " << options.output << "\n";
        return 0;
    } catch (const std::exception& error) {
        if (statement) sqlite3_finalize(statement);
        if (database) sqlite3_close(database);
        std::cerr << "Explanation audit: " << error.what() << '\n';
        usage(argv[0]); return 1;
    }
}

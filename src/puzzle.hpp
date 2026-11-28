#pragma once
#include "chess.hpp"
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <array>
#include <limits>
#include <cstdint>

namespace pocket {
struct Puzzle {
    std::string id, fen, rating, themes;
    std::vector<std::string> moves;
};

inline chess::Move legalMove(const chess::Board& board, const std::string& uci) {
    chess::Movelist legal;
    chess::movegen::legalmoves(legal, board);
    for (auto move : legal)
        if (chess::uci::moveToUci(move) == uci)
            return move;
    throw std::runtime_error("Illegal puzzle move: " + uci);
}

// Promotions share a source/destination pair: validate before opening the chooser.
// Use legal moves (not pseudo-legal ones) so pins and king safety are respected.
inline bool legalDestination(const chess::Board& board, int from, int to) {
    const auto squares = std::string(chess::Square(from)) + std::string(chess::Square(to));
    chess::Movelist legal;
    chess::movegen::legalmoves(legal, board);
    for (auto move : legal)
        if (chess::uci::moveToUci(move).substr(0, 4) == squares)
            return true;
    return false;
}

inline void validatePuzzle(const Puzzle& puzzle) {
    if (puzzle.moves.size() < 2)
        throw std::runtime_error("Puzzle requires setup and solution: " + puzzle.id);
    // The library assumes kings and structurally valid FEN fields in some paths.
    // Reject malformed external rows before reaching its assertions/move generator.
    auto invalidFen = [&]() { throw std::runtime_error("Invalid FEN: " + puzzle.id); };
    std::array<std::string, 6> fields;
    std::istringstream fen(puzzle.fen);
    for (auto& field : fields)
        if (!(fen >> field))
            invalidFen();
    std::string extra;
    if (fen >> extra)
        invalidFen();
    if (fields[1] != "w" && fields[1] != "b")
        invalidFen();
    std::array<int, 2> kings{}, pieces{}, pawns{};
    int rank = 0, file = 0;
    for (char c : fields[0]) {
        if (c == '/') {
            if (file != 8 || ++rank > 7)
                invalidFen();
            file = 0;
        } else if (c >= '1' && c <= '8')
            file += c - '0';
        else {
            if (std::string("PNBRQKpnbrqk").find(c) == std::string::npos)
                invalidFen();
            const int color = c >= 'a';
            ++pieces[color];
            ++file;
            if (c == 'K' || c == 'k')
                ++kings[color];
            if (c == 'P' || c == 'p') {
                ++pawns[color];
                if (rank == 0 || rank == 7)
                    invalidFen();
            }
        }
        if (file > 8)
            invalidFen();
    }
    if (rank != 7 || file != 8 || kings[0] != 1 || kings[1] != 1 || pieces[0] > 16 || pieces[1] > 16 || pawns[0] > 8 ||
        pawns[1] > 8)
        invalidFen();
    if (fields[2] != "-" && (fields[2].size() > 4 || fields[2].find_first_not_of("KQkq") != std::string::npos))
        invalidFen();
    if (fields[3] != "-" && (fields[3].size() != 2 || fields[3][0] < 'a' || fields[3][0] > 'h' ||
                             (fields[3][1] != '3' && fields[3][1] != '6')))
        invalidFen();
    for (int i = 4; i < 6; ++i) {
        std::istringstream number(fields[i]);
        int64_t value;
        if (!(number >> value) || number.peek() != std::char_traits<char>::eof() || value < (i == 5 ? 1 : 0) ||
            value > std::numeric_limits<int>::max() / 2)
            invalidFen();
    }
    chess::Board board;
    if (!board.setFen(puzzle.fen))
        throw std::runtime_error("Invalid FEN: " + puzzle.id);
    if (board.isAttacked(board.kingSq(~board.sideToMove()), board.sideToMove()))
        invalidFen();
    for (const auto& move : puzzle.moves)
        board.makeMove(legalMove(board, move));
}

// Small TSV fixtures remain useful to core tests and catalog building, not runtime browsing.
inline std::vector<Puzzle> loadPuzzles(const std::string& path) {
    std::ifstream input(path);
    if (!input)
        throw std::runtime_error("Cannot open puzzle pack: " + path);
    std::vector<Puzzle> puzzles;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        std::istringstream row(line);
        Puzzle p;
        std::string moves;
        if (!std::getline(row, p.id, '\t') || !std::getline(row, p.fen, '\t') || !std::getline(row, moves, '\t') ||
            !std::getline(row, p.rating, '\t') || !std::getline(row, p.themes))
            throw std::runtime_error("Invalid pack row");
        std::istringstream stream(moves);
        for (std::string move; stream >> move;)
            p.moves.push_back(move);
        validatePuzzle(p);
        puzzles.push_back(std::move(p));
    }
    if (puzzles.empty())
        throw std::runtime_error("Empty puzzle pack");
    return puzzles;
}

class Session {
  public:
    Puzzle puzzle;
    chess::Board board;
    size_t ply = 1;
    bool solved = false;
    explicit Session(const Puzzle& p) : puzzle(p), board(p.fen) { board.makeMove(legalMove(board, p.moves.at(0))); }
    bool play(const std::string& uci) {
        if (solved)
            return false;
        chess::Movelist moves;
        chess::movegen::legalmoves(moves, board);
        for (auto move : moves) {
            if (chess::uci::moveToUci(move) != uci)
                continue;
            auto candidate = board;
            candidate.makeMove(move);
            const bool mate = candidate.isGameOver().first == chess::GameResultReason::CHECKMATE;
            if (uci != puzzle.moves.at(ply) && !mate)
                return false;
            board = candidate;
            ++ply;
            if (mate || ply == puzzle.moves.size()) {
                solved = true;
                return true;
            }
            board.makeMove(legalMove(board, puzzle.moves.at(ply++)));
            solved = ply == puzzle.moves.size();
            return true;
        }
        return false;
    }
};
} // namespace pocket

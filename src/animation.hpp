#pragma once
#include "puzzle.hpp"
#include <algorithm>
#include <deque>
#include <optional>

namespace pocket {
struct MovingPiece {
    chess::Piece piece;
    int from, to;
};

struct MoveAnimation {
    chess::Board before, after;
    std::string uci;
    std::vector<MovingPiece> pieces;
    double elapsed = 0;
    static constexpr double duration = 220;
    static constexpr double pause = 90;

    MoveAnimation(const chess::Board& board, const std::string& move) : before(board), after(board), uci(move) {
        const auto legal = legalMove(board, move);
        const int from = chess::Square(move.substr(0, 2)).index();
        const int to = chess::Square(move.substr(2, 2)).index();
        pieces.push_back({board.at(chess::Square(from)), from, to});
        if (legal.typeOf() == chess::Move::CASTLING) {
            // Standard chess UCI names the king destination, not the rook square.
            const int rank = from / 8 * 8;
            const bool kingside = to > from;
            const int rookFrom = rank + (kingside ? 7 : 0);
            pieces.push_back({board.at(chess::Square(rookFrom)), rookFrom, rank + (kingside ? 5 : 3)});
        }
        after.makeMove(legal);
    }
    bool moving() const { return elapsed < duration; }
    double progress() const {
        const double t = std::clamp(elapsed / duration, 0.0, 1.0);
        return t * t * (3 - 2 * t); // smoothstep, no overshoot
    }
    bool hides(int square) const {
        return moving() &&
               std::any_of(pieces.begin(), pieces.end(), [square](const auto& piece) { return piece.from == square; });
    }
    const chess::Board& board() const { return moving() ? before : after; }
};

struct RejectedMove {
    std::string uci;
    std::vector<MovingPiece> pieces;
    std::vector<int> hidden;
    double remaining = 0;
    std::optional<chess::Board> after;
    bool awaitExplanation = false, explanationReady = false, explanationPresented = false;
    double explanationRemaining = 0;
    static constexpr double explanationDuration = 1500;
    static constexpr double duration = MoveAnimation::duration * 2;
    bool active() const { return remaining > 0; }
    void start(const chess::Board& board, const std::string& move, bool explain = false) {
        clear();
        uci = move;
        remaining = duration;
        awaitExplanation = explain;
        const int from = chess::Square(move.substr(0, 2)).index();
        const int to = chess::Square(move.substr(2, 2)).index();
        pieces.push_back({board.at(chess::Square(from)), from, to});
        hidden = {from, to};
        // Game calls this only for a validated legal destination. Keeping the
        // fallback visual-only makes malformed direct use safe, but explanation
        // mode requires the legal match below to produce `after`.
        chess::Movelist legal;
        chess::movegen::legalmoves(legal, board);
        for (auto candidate : legal) {
            if (chess::uci::moveToUci(candidate) != move)
                continue;
            if (explain) {
                after = board;
                after->makeMove(candidate);
            }
            if (candidate.typeOf() == chess::Move::CASTLING) {
                const int rank = from / 8 * 8;
                const int rookFrom = rank + (to > from ? 7 : 0);
                const int rookTo = rank + (to > from ? 5 : 3);
                pieces.push_back({board.at(chess::Square(rookFrom)), rookFrom, rookTo});
                hidden.push_back(rookFrom);
                hidden.push_back(rookTo);
            } else if (candidate.typeOf() == chess::Move::ENPASSANT)
                hidden.push_back(from / 8 * 8 + to % 8);
            break;
        }
    }
    void clear() {
        uci.clear();
        pieces.clear();
        hidden.clear();
        remaining = 0;
        after.reset();
        awaitExplanation = explanationReady = explanationPresented = false;
        explanationRemaining = 0;
    }
    bool waiting() const { return active() && awaitExplanation && remaining <= MoveAnimation::duration; }
    bool advance(double milliseconds) {
        const auto previous = remaining;
        const bool wasWaiting = waiting();
        if (awaitExplanation) {
            if (remaining > MoveAnimation::duration) {
                remaining = std::max(MoveAnimation::duration, remaining - milliseconds);
            } else if (explanationPresented) {
                const double used = std::min(explanationRemaining, milliseconds);
                explanationRemaining -= used;
                if (explanationRemaining <= 0) {
                    awaitExplanation = false;
                    remaining = std::max(0.0, remaining - (milliseconds - used));
                }
            }
        } else
            remaining = std::max(0.0, remaining - milliseconds);
        return previous != remaining || wasWaiting != waiting();
    }
    bool returning() const { return active() && !waiting() && remaining <= MoveAnimation::duration; }
    double progress() const {
        const double elapsed = duration - remaining;
        const double t = std::clamp(std::min(elapsed, remaining) / MoveAnimation::duration, 0.0, 1.0);
        return t * t * (3 - 2 * t);
    }
    bool hides(int square) const { return active() && std::find(hidden.begin(), hidden.end(), square) != hidden.end(); }
    bool highlights(int square) const {
        return active() &&
               (square == chess::Square(uci.substr(0, 2)).index() || square == chess::Square(uci.substr(2, 2)).index());
    }
};

class Animations {
    std::deque<MoveAnimation> queue;
    std::string last;

  public:
    void reset(const std::string& setup) {
        queue.clear();
        last = setup;
    }
    void startPuzzle(const Puzzle& puzzle) {
        reset(puzzle.moves.at(0));
        add(chess::Board(puzzle.fen), puzzle.moves.at(0));
        // Let the player see the position before showing the opponent's move.
        queue.front().elapsed = -300;
    }
    bool active() const { return !queue.empty(); }
    const MoveAnimation* current() const { return active() ? &queue.front() : nullptr; }
    const std::string& lastMove() const { return active() ? queue.front().uci : last; }
    const chess::Board& board(const chess::Board& finalBoard) const {
        return active() ? queue.front().board() : finalBoard;
    }
    void add(const chess::Board& before, const std::string& uci) { queue.emplace_back(before, uci); }
    bool advance(double milliseconds, unsigned* landings = nullptr) {
        const bool wasActive = active();
        const auto previousMove = wasActive ? queue.front().uci : std::string{};
        const double previousElapsed = wasActive ? queue.front().elapsed : 0;
        while (active()) {
            const double length = MoveAnimation::duration + (queue.size() > 1 ? MoveAnimation::pause : 0);
            const double remaining = length - queue.front().elapsed;
            if (landings && queue.front().elapsed < MoveAnimation::duration &&
                queue.front().elapsed + milliseconds >= MoveAnimation::duration)
                ++*landings;
            if (milliseconds < remaining) {
                queue.front().elapsed += milliseconds;
                break;
            }
            milliseconds -= remaining;
            last = queue.front().uci;
            queue.pop_front();
        }
        if (wasActive != active())
            return true;
        if (!active())
            return false;
        const auto& now = queue.front();
        if (previousMove != now.uci)
            return true;
        // Holds and reply pauses have identical pixels until their boundary.
        return std::clamp(previousElapsed, 0.0, MoveAnimation::duration) !=
                   std::clamp(now.elapsed, 0.0, MoveAnimation::duration) ||
               (previousElapsed < 0 && now.elapsed >= 0);
    }
};
} // namespace pocket

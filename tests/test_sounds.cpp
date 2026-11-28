#include "game.hpp"
#include "sound_settings.hpp"
#include <iostream>

using namespace pocket;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
const Puzzle fixture{"sound", "7k/8/8/8/8/8/R7/K7 b - - 0 1", "1500", "",
                     {"h8h7", "a2b2", "h7h8", "b2c2"}};
struct Player {
    Game game;
    unsigned moves = 0, solutions = 0;
    explicit Player(const Puzzle& puzzle = fixture) : game(puzzle) {}
    UpdateResult update(Action action = Action::None, double dt = 0) {
        auto result = game.update(action, dt);
        moves += result.movesLanded; solutions += result.cleanSolveLanded;
        return result;
    }
    void settle() { for (int i = 0; game.busy() && i < 500; ++i) update(Action::None, 16); }
    void go(const std::string& square) {
        if (!game.state().cursorVisible) update(Action::Left);
        const int file = square[0]-'a', rank = square[1]-'1';
        const int x = game.state().white ? file : 7-file, y = game.state().white ? 7-rank : rank;
        while (game.state().x != x) update(game.state().x < x ? Action::Right : Action::Left);
        while (game.state().y != y) update(game.state().y < y ? Action::Down : Action::Up);
    }
    void move(const std::string& uci) {
        go(uci.substr(0,2)); update(Action::Confirm);
        go(uci.substr(2,2)); update(Action::Confirm);
    }
    void solve() { move("a2b2"); settle(); move("b2c2"); settle(); }
};
int main() {
    try {
        for (bool moves : {false, true}) for (auto solution : {SolutionSound::Off, SolutionSound::StreakOnly, SolutionSound::AnyPuzzle}) {
            const SoundSettings settings{moves,solution};
            for (bool streak : {false,true}) {
                check(soundEffect(settings,0,false,streak) == SoundEffect::None, "No sound on idle or input alone");
                check(soundEffect(settings,1,false,streak) == (moves ? SoundEffect::Move : SoundEffect::None), "Move sound follows toggle");
                const bool celebrate = solution == SolutionSound::AnyPuzzle || (solution == SolutionSound::StreakOnly && streak);
                check(soundEffect(settings,1,true,streak) == (celebrate ? SoundEffect::Solution : moves ? SoundEffect::Move : SoundEffect::None),
                      "Solution policy and final-move precedence");
                const bool failureSound = streak && solution != SolutionSound::Off;
                check(soundEffect(settings,1,false,streak,true) == (failureSound ? SoundEffect::StreakFailure :
                      moves ? SoundEffect::Move : SoundEffect::None), "Only enabled Puzzle Streak failures replace move sounds");
                check(soundEffect(settings,0,false,streak,true) == (failureSound ? SoundEffect::StreakFailure : SoundEffect::None),
                      "Streak failure sound does not require the move-sound preference");
            }
        }
        {
            Player p;
            p.update(Action::None,519);
            check(p.moves == 0, "Setup hold/travel are silent before landing");
            p.update(Action::None,1);
            check(p.moves == 1 && p.solutions == 0, "Setup landing emits one move");
            p.update(Action::Cancel); p.settle();
            check(p.moves == 2, "Setup replay emits its one landing");
            p.move("a2b2");
            check(p.moves == 2, "Submitting starts travel without playing sound early");
            p.update(Action::None,220);
            check(p.moves == 3 && p.solutions == 0, "Player move lands once");
            p.update(Action::None,89);
            check(p.moves == 3, "Reply pause has no extra sound");
            p.update(Action::None,221);
            check(p.moves == 4, "Opponent reply has its own landing");
            p.move("b2c2"); p.update(Action::None,219);
            check(p.solutions == 0, "Solution does not sound before final landing");
            auto result = p.update(Action::None,1);
            check(result.movesLanded == 1 && result.cleanSolveLanded && p.solutions == 1, "Final landing emits clean solution once");
            for (int i=0; i<10; ++i) p.update(Action::None,1000);
            check(p.moves == 5 && p.solutions == 1, "Idle updates never replay sounds");
        }
        {
            Player p; p.settle(); p.move("a2b2");
            const auto result = p.update(Action::None,1000);
            check(result.movesLanded == 2, "Large elapsed delta counts both queued landings, not the pause");
        }
        {
            Player p; p.settle(); p.move("a2c3");
            check(p.game.state().status == "Illegal move" && p.moves == 1, "Illegal destination has no sound");
            p.update(Action::Cancel);
            p.solve();
            check(p.solutions == 1, "Illegal input does not disqualify a clean solution");
        }
        {
            Player p; p.settle(); p.move("a2a3"); p.update(Action::None,220);
            check(p.moves == 2 && p.game.state().mistaken, "Legal rejected move sounds at destination");
            p.update(Action::None,220);
            check(p.moves == 2, "Take-back leg does not emit a second move");
            p.solve();
            check(p.game.state().session.solved && p.solutions == 0, "Solving after a wrong move never celebrates");
        }
        for (bool showSolution : {false,true}) {
            Player p; p.settle(); p.update(Action::ShowSolution); p.update(Action::Right);
            if (showSolution) p.update(Action::Right);
            p.update(Action::Confirm);
            if (showSolution) {
                p.settle();
                while (!p.game.state().session.solved) { p.update(Action::Confirm); p.settle(); }
                p.update(Action::Left); p.settle();
                while (!p.game.state().session.solved) { p.update(Action::Confirm); p.settle(); }
            } else p.solve();
            check(p.solutions == 0, "Hint/solution assistance and demo rewind never celebrate");
        }
        {
            Player p; p.settle(); p.update(Action::ShowSolution); p.update(Action::Cancel); p.solve();
            check(p.solutions == 1, "Cancelling assistance still allows a clean solve sound");
        }
        {
            Player p; p.settle(); p.move("a2b2"); p.settle(); p.move("b2c2"); p.update(Action::Next);
            check(p.solutions == 0, "Next cancels pending final landing without celebrating");
        }
        {
            Player p({"promotion", "7k/P7/8/8/8/8/8/6K1 b - - 0 1", "1500", "", {"h8h7","a7a8q"}});
            p.settle(); p.move("a7a8");
            check(p.game.state().choosing && p.moves == 1, "Promotion preview is silent");
            auto result = p.update(Action::Confirm);
            check(result.movesLanded == 1 && result.cleanSolveLanded, "Confirmed promotion emits one immediate landing and solution");
            p.settle(); check(p.solutions == 1 && p.moves == 2, "Promotion does not sound twice");
        }
        std::cout << "Sound policy and landing tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

#pragma once
#include <string>
#include "rating.hpp"

namespace pocket {
constexpr const char* optionsControlLabel(bool handheld, bool menuOpensOptions) {
    return handheld ? (menuOpensOptions ? "MENU" : "SELECT") : "Tab";
}
inline std::string sidebarControls(bool handheld, bool demonstration, bool complete) {
    if (demonstration) {
        if (handheld)
            return std::string(complete ? "A: next puzzle\n" : "A/Right: next move\n") +
                   "Left: beginning\nR: next puzzle\nL: restart";
        return std::string(complete ? "Enter: next puzzle\n" : "Enter/Right:\n  next move\n") +
               "Left: beginning\nN: next puzzle\nR: restart";
    }
    if (complete)
        return handheld ? "R: next puzzle\nL: restart" : "N: next puzzle\nR: restart";
    return handheld
               ? "D-pad: cursor\nA: select / move\nB: cancel\nY: Hint/Solution\nR: next puzzle\nL: restart"
               : "Arrows: cursor\nEnter: select/move\nBackspace: cancel\nH: Hint/Solution\nN: next puzzle\nR: restart";
}
inline std::string completionControl(bool handheld) {
    return handheld ? "A: next puzzle" : "Enter: next puzzle";
}
inline std::string promotionControls(bool handheld) {
    return handheld ? "Left/Right: piece\nA: confirm" : "Left/Right: piece\nEnter: confirm";
}
inline std::string difficultyHint(bool handheld, Difficulty difficulty) {
    return std::string(handheld ? "X" : "D") + ": difficulty " + difficultyLabel(difficulty);
}
inline std::string puzzleSelectionHint(bool handheld, Difficulty difficulty, SelectionMode mode, bool reviewing) {
    if (reviewing)
        return "Reviewing mistakes";
    return mode == SelectionMode::Random ? "Selection: Random" : difficultyHint(handheld, difficulty);
}
} // namespace pocket

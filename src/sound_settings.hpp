#pragma once

namespace pocket {
enum class SolutionSound { Off, StreakOnly, AnyPuzzle };
struct SoundSettings {
    bool moves = false;
    SolutionSound solution = SolutionSound::StreakOnly;
    bool operator==(const SoundSettings& other) const { return moves == other.moves && solution == other.solution; }
    bool operator!=(const SoundSettings& other) const { return !(*this == other); }
};
inline const char* solutionSoundLabel(SolutionSound value) {
    switch (value) {
    case SolutionSound::Off:
        return "Off";
    case SolutionSound::StreakOnly:
        return "Puzzle streak only";
    case SolutionSound::AnyPuzzle:
        return "Any puzzle solution";
    }
    return "Off";
}
enum class SoundEffect { None, Move, Solution, StreakFailure };
// A clean solution replaces the final move sound rather than playing both.
inline SoundEffect soundEffect(const SoundSettings& settings, unsigned movesLanded, bool cleanSolveLanded, bool streak,
                               bool streakMistakeLanded = false) {
    // Failure replaces the rejected move sound, using the existing solution
    // preference but never applying to ordinary puzzles or assistance.
    if (streak && streakMistakeLanded && settings.solution != SolutionSound::Off)
        return SoundEffect::StreakFailure;
    if (cleanSolveLanded &&
        (settings.solution == SolutionSound::AnyPuzzle || (settings.solution == SolutionSound::StreakOnly && streak)))
        return SoundEffect::Solution;
    return settings.moves && movesLanded ? SoundEffect::Move : SoundEffect::None;
}
} // namespace pocket

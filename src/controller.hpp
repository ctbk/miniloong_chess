#pragma once
#include "database.hpp"
#include "game.hpp"
#include <functional>
#include <memory>
#include <variant>

namespace pocket {
// SDL-free visit/navigation/history coordinator. Borrowed stores make regression
// tests use the real SQLite code with :memory: history, without mocks or SDL.
class PuzzleController {
  public:
    PuzzleController(ProgressStore& progress, PuzzleStore& catalog);
    PuzzleController(const std::string& catalog,
                     const std::string& history = ":memory:", const PuzzleFilter& filter = {});
    const Game& game() const { return *game_; }
    const PlayerRating& playerRating() const { return rating_; }
    std::string playerRatingLabel() const;
    int64_t hotStreak() const { return streakLength_; }
    bool streakSolvedToday() const { return streakSolvedToday_; }
    Difficulty difficulty() const { return difficulty_; }
    SelectionMode selectionMode() const { return selectionMode_; }
    PracticeMode practiceMode() const { return practiceMode_; }
    ReviewHorizon reviewHorizon() const { return reviewHorizon_; }
    size_t reviewCount() const { return reviewCount_; }
    size_t reviewPeriodCount() const { return reviewPeriods_.size(); }
    void refreshReviewOptions();
    bool reviewing() const { return activePracticeMode_ == PracticeMode::Review; }
    bool streaking() const { return activePracticeMode_ == PracticeMode::Streak; }
    bool streakActive() const { return streaking() && streakRunActive(); }
    size_t puzzleStreakScore() const { return streakDisplayScore_; }
    bool streakResultVisible() const { return std::holds_alternative<StreakResultChoice>(modal_); }
    NextPuzzleDialog nextPuzzleDialog() const {
        const auto* choice = std::get_if<NextPuzzleDialog>(&modal_);
        return choice ? *choice : NextPuzzleDialog::Closed;
    }
    bool attemptPending() const {
        return !encounterFinalized_ && !game().state().attempted && !game().state().session.solved;
    }
    StreakResultChoice streakResultChoice() const {
        const auto* choice = std::get_if<StreakResultChoice>(&modal_);
        return choice ? *choice : StreakResultChoice::Dismiss;
    }
    StreakOutcome streakResultOutcome() const { return streakResultOutcome_; }
    StreakRecord streakRecord() const { return streakRecord_; }
    StreakRecord streakBestPeriod() const { return streakBestPeriod_; }
    bool deferStreakEvaluation() const { return streakPhase_ == StreakPhase::ResultPending || streakResultVisible(); }
    std::optional<size_t> streakPreviousBest() const { return streakPreviousBest_; }
    std::optional<size_t> streakStandingBest() const { return streakStandingBest_; }
    UpdateResult update(Action action, double dt);
    UpdateResult receiveEngineFeedback(EngineFeedback feedback);
    UpdateResult receiveOpponentMove(const std::string& fen, const std::string& move) {
        return game_->receiveOpponentMove(fen, move);
    }
    bool presented();
    void finish();
    const std::string& status() const { return notice_.empty() ? game().state().status : notice_; }
    std::string sidebarFeedback() const {
        return notice_.empty() && game().state().statusInHeadline ? std::string{} : status();
    }
    const std::string& catalogWarning() const { return catalogWarning_; }
    const std::string& historyWarning() const { return historyWarning_; }
    const std::string& warning() const { return historyWarning_.empty() ? catalogWarning_ : historyWarning_; }
    std::vector<std::string> queryPlan() const { return catalog_->queryPlan({}, selectionMode_); }
    const PuzzleFilter& selection() const { return catalog_->selection(); }
    std::vector<std::string> availableThemes() const { return catalog_->availableThemes(); }
    PuzzleDatabaseStats databaseStatistics(bool includeNearby = true) const {
        return catalog_->statistics(includeNearby ? std::optional<double>{rating_.rating} : std::nullopt);
    }
    int64_t databaseAvailableNearby() const { return catalog_->availableNearby(rating_.rating); }
    void setThemes(const std::vector<std::string>& themes);
    void setRatingRange(int minimum, int maximum);
    const SoundSettings& soundSettings() const { return sounds_; }
    void setSoundSettings(SoundSettings settings);
    bool leaveOptions();
    ActivityCalendar activity() const { return progress_->activity(); }
    PuzzlePerformance performance() const { return progress_->performance(); }
    std::vector<PuzzleAttempt> recentAttempts() const { return progress_->recentAttempts(); }
    std::optional<double> nextVisualDelay(double sinceUpdate, double sinceDraw) const;

  private:
    // Only controller-owned dialogs live here. Game owns the solution chooser;
    // MoreScreen owns the end-streak confirmation and App routes it separately.
    enum class Modal { None, NextPuzzle, StreakResult, Solution };
    Modal activeModal() const;
    std::optional<UpdateResult> updateNextConfirmation(Action action);
    UpdateResult updateStreakResult(Action action, double dt);
    UpdateResult updateGame(Action action, double dt, Modal modal);
    void initialize();
    std::optional<PuzzleRecord> selectRegular(std::optional<PuzzleCursor> after = {});
    bool exhaustionWarned_ = false;
    void saveProgress(int64_t timestamp, int64_t today);
    void refreshReviewOptions(int64_t timestamp);
    void persistSelection();
    bool visitRatingEligible_ = true;
    std::optional<std::string> visitSelectionKey_;
    bool refreshStreak(int64_t today);
    bool statistics(const char* operation, const std::function<void()>& write);
    bool startReview();
    size_t reviewCount_ = 0;
    std::vector<ReviewHorizon> reviewPeriods_;
    std::array<size_t, 6> reviewCounts_{};
    bool loadReview(size_t index);
    bool resumeRegular();
    // Visible results belong to modal_; Inactive also covers their dismissed board.
    enum class StreakPhase { Inactive, Playing, WaitingNext, ResultPending };
    bool streakRunActive() const {
        return streakPhase_ == StreakPhase::Playing || streakPhase_ == StreakPhase::WaitingNext;
    }
    bool startStreak();
    bool loadStreakPuzzle();
    void finishActiveStreak(StreakOutcome outcome);
    void openStreakResultWhenReady();
    void setStreakRecord(const std::optional<ProgressStore::StreakRecords>& previous, size_t score);
    struct SuspendedRegular {
        Puzzle puzzle;
        PuzzleCursor cursor;
        bool ratingEligible = true;
        std::optional<std::string> selectionKey;
        bool pickedRandom = false;
    };
    std::unique_ptr<ProgressStore> ownedProgress_;
    std::unique_ptr<PuzzleStore> ownedCatalog_;
    ProgressStore* progress_ = nullptr;
    PuzzleStore* catalog_ = nullptr;
    std::optional<Game> game_;
    PuzzleCursor cursor_;
    PlayerRating rating_;
    Difficulty difficulty_ = Difficulty::Normal;
    SoundSettings sounds_;
    bool solutionSoundFailed_ = false; // A restart cannot turn a failed visit into a sound-worthy solve.
    std::variant<std::monostate, NextPuzzleDialog, StreakResultChoice> modal_;
    bool streakFailureSoundPending_ = false;
    SelectionMode selectionMode_ = SelectionMode::AutoAdjust;
    // Selected Options mode vs. ownership of the displayed board. Streak board
    // ownership survives run completion/abandonment; streakPhase_ tracks liveness.
    PracticeMode practiceMode_ = PracticeMode::Regular, activePracticeMode_ = PracticeMode::Regular;
    ReviewHorizon reviewHorizon_ = ReviewHorizon::Week;
    std::vector<std::string> reviewPlaylist_;
    size_t reviewIndex_ = 0;
    std::optional<SuspendedRegular> suspendedRegular_;
    std::vector<std::string> streakPuzzles_;
    size_t streakPosition_ = 0, streakScore_ = 0, streakDisplayScore_ = 0;
    double streakAdvanceElapsed_ = 0;
    StreakPhase streakPhase_ = StreakPhase::Inactive;
    StreakRecord streakRecord_ = StreakRecord::None;
    StreakRecord streakBestPeriod_ = StreakRecord::None;
    std::optional<size_t> streakPreviousBest_;
    std::optional<size_t> streakStandingBest_;
    StreakOutcome streakResultOutcome_ = StreakOutcome::Mistake;
    inline static constexpr double streakAdvanceDelay = 1000;
    int64_t streakLength_ = 0;
    bool streakSolvedToday_ = false;
    std::optional<long> ratingDelta_;
    bool recorded_ = false, pendingSeen_ = true, statisticsEnabled_ = true;
    bool encounterFinalized_ = false; // Retry preserves either outcome for this encounter.
    std::string notice_, catalogWarning_, historyWarning_;
};
} // namespace pocket

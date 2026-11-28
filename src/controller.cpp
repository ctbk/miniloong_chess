#include "controller.hpp"
#include <filesystem>
#include <iostream>
#include <utility>

namespace pocket {
PuzzleController::PuzzleController(ProgressStore& progress, PuzzleStore& catalog)
    : progress_(&progress), catalog_(&catalog) {
    initialize();
}

PuzzleController::PuzzleController(const std::string& catalog, const std::string& history, const PuzzleFilter& filter) {
    try {
        if (history != ":memory:" && !std::filesystem::path(history).parent_path().empty())
            std::filesystem::create_directories(std::filesystem::path(history).parent_path());
        ownedProgress_ = std::make_unique<ProgressStore>(history);
    } catch (const SchemaError&) {
        throw;
    } catch (const std::runtime_error& error) {
        std::cerr << "History unavailable; using session-only statistics: " << error.what() << '\n';
        historyWarning_ = "History not saved";
        ownedProgress_ = std::make_unique<ProgressStore>(":memory:");
    }
    progress_ = ownedProgress_.get();
    ownedCatalog_ = std::make_unique<PuzzleStore>(*progress_, catalog, filter);
    catalog_ = ownedCatalog_.get();
    initialize();
}

void PuzzleController::initialize() {
    refreshStreak(localDay(progress_->now()));
    rating_ = progress_->playerRating();
    difficulty_ = progress_->difficulty();
    selectionMode_ = progress_->selectionMode();
    practiceMode_ = progress_->practiceMode();
    reviewHorizon_ = progress_->reviewHorizon();
    sounds_ = progress_->soundSettings();
    refreshReviewOptions();
    if (practiceMode_ == PracticeMode::Streak && startStreak())
        return;
    if (practiceMode_ == PracticeMode::Review && startReview())
        return;
    auto first = catalog_->restore();
    const bool skippedActive = catalog_->skippedLastSelection() != 0;
    if (!first)
        first = selectRegular();
    if (!first)
        throw std::runtime_error(catalog_->skippedLastSelection()
                                     ? "No valid puzzles match the selected filters; check the log"
                                     : "No puzzles match the selected filters");
    cursor_ = first->cursor;
    game_.emplace(first->puzzle, progress_->wrongMoveMode(),
                  catalog_->selection().adaptive && selectionMode_ == SelectionMode::Random);
    visitRatingEligible_ = !catalog_->selection().themeFiltered();
    visitSelectionKey_ = catalog_->selectionKey();
    persistSelection();
    catalogWarning_ = skippedActive || catalog_->skippedLastSelection() ? "Skipped bad puzzle" : "";
}

bool PuzzleController::loadStreakPuzzle() {
    streakFailureSoundPending_ = false;
    while (streakPosition_ < streakPuzzles_.size()) {
        if (auto record = catalog_->find(streakPuzzles_[streakPosition_])) {
            cursor_ = record->cursor;
            if (game_)
                game_->load(record->puzzle);
            else
                game_.emplace(record->puzzle, progress_->wrongMoveMode());
            activePracticeMode_ = PracticeMode::Streak;
            visitRatingEligible_ = false;
            visitSelectionKey_.reset();
            recorded_ = false;
            pendingSeen_ = true;
            ratingDelta_.reset();
            streakPhase_ = StreakPhase::Playing;
            streakAdvanceElapsed_ = 0;
            solutionSoundFailed_ = false;
            encounterFinalized_ = false;
            return true;
        }
        ++streakPosition_; // Invalid/missing entries are skipped without replacement.
        statistics("skip Puzzle Streak puzzle", [&] { progress_->skipStreakPuzzle(); });
    }
    return false;
}

bool PuzzleController::startStreak() {
    streakFailureSoundPending_ = false;
    if (game_ && activePracticeMode_ == PracticeMode::Regular && !game().state().attempted)
        suspendedRegular_ = SuspendedRegular{game().puzzle(), cursor_, visitRatingEligible_, visitSelectionKey_,
                                             game().state().pickedRandom};
    modal_ = std::monostate{};
    streakPhase_ = StreakPhase::Inactive;
    streakRecord_ = StreakRecord::None;
    streakBestPeriod_ = StreakRecord::None;
    streakPreviousBest_.reset();
    streakStandingBest_.reset();
    streakResultOutcome_ = StreakOutcome::Mistake;
    streakPuzzles_.clear();
    streakPosition_ = streakScore_ = streakDisplayScore_ = 0;
    const auto active = statisticsEnabled_ ? progress_->activeStreak() : std::optional<ProgressStore::ActiveStreak>{};
    if (active) {
        streakPuzzles_ = active->puzzles;
        streakPosition_ = active->position;
        streakScore_ = streakDisplayScore_ = active->score;
    } else {
        auto records = catalog_->selectStreak();
        if (records.empty()) {
            notice_ = "No puzzles available\nfor Puzzle Streak";
            return false;
        }
        for (const auto& record : records)
            streakPuzzles_.push_back(record.puzzle.id);
        statistics("start Puzzle Streak", [&] { progress_->startStreak(streakPuzzles_); });
    }
    streakPhase_ = StreakPhase::Playing;
    if (loadStreakPuzzle()) {
        notice_.clear();
        return true;
    }
    finishActiveStreak(StreakOutcome::Completed);
    notice_ = "No playable puzzles\nin Puzzle Streak";
    return false;
}

void PuzzleController::finishActiveStreak(StreakOutcome outcome) {
    if (!streakRunActive())
        return;
    std::optional<ProgressStore::StreakRecords> previous;
    const bool saved = statistics("finish Puzzle Streak", [&] {
        const auto timestamp = progress_->now();
        const auto today = localDay(timestamp);
        previous = progress_->streakRecords(today);
        progress_->finishStreak(today, outcome, timestamp);
    });
    setStreakRecord(saved ? previous : std::nullopt, streakScore_);
    streakPhase_ = StreakPhase::Inactive;
    streakDisplayScore_ = streakScore_;
}

void PuzzleController::setStreakRecord(const std::optional<ProgressStore::StreakRecords>& previous, size_t score) {
    streakRecord_ = StreakRecord::None;
    streakBestPeriod_ = StreakRecord::None;
    streakPreviousBest_.reset();
    streakStandingBest_.reset();
    // The first finished run establishes baselines; it is not a meaningful record.
    if (!previous || !previous->hasRuns)
        return;
    if (score > previous->allTime) {
        streakRecord_ = StreakRecord::AllTime;
        streakPreviousBest_ = previous->allTime;
    } else if (previous->year > 0 && score > previous->year) {
        streakRecord_ = StreakRecord::Year;
        streakPreviousBest_ = previous->year;
    } else if (previous->month > 0 && score > previous->month) {
        streakRecord_ = StreakRecord::Month;
        streakPreviousBest_ = previous->month;
    } else if (previous->week > 0 && score > previous->week) {
        streakRecord_ = StreakRecord::Week;
        streakPreviousBest_ = previous->week;
    } else if (previous->day > 0 && score > previous->day) {
        streakRecord_ = StreakRecord::Day;
        streakPreviousBest_ = previous->day;
    }
    // Find the nearest still-standing record independently of congratulations.
    // Visit broadest first so equal scores retain the broadest applicable label.
    for (const auto& best :
         {std::make_pair(StreakRecord::AllTime, previous->allTime), std::make_pair(StreakRecord::Year, previous->year),
          std::make_pair(StreakRecord::Month, previous->month), std::make_pair(StreakRecord::Week, previous->week),
          std::make_pair(StreakRecord::Day, previous->day)}) {
        if (best.second > 0 && best.second >= score && (!streakStandingBest_ || best.second < *streakStandingBest_)) {
            streakBestPeriod_ = best.first;
            streakStandingBest_ = best.second;
        }
    }
    if (streakRecord_ == StreakRecord::None)
        streakPreviousBest_ = streakStandingBest_;
}

void PuzzleController::openStreakResultWhenReady() {
    if (streakPhase_ != StreakPhase::ResultPending || streakResultVisible())
        return;
    const auto& playOn = game().state().playOn;
    const bool feedbackPending =
        streakResultOutcome_ == StreakOutcome::Mistake
            ? (playOn ? playOn->animations.active() : game().state().rejected.remaining > MoveAnimation::duration)
            : game().busy();
    // Assistance opens results in the confirming update, even during its demo.
    if (!game().state().assisted && feedbackPending)
        return;
    // The wrong move has landed. Defer evaluation until the player chooses
    // to stay, and suspend any isolated opponent turn while the modal is open.
    game_->update(Action::SuspendPlayOn, 0);
    streakPhase_ = StreakPhase::Inactive;
    modal_ = StreakResultChoice::Dismiss;
}

UpdateResult PuzzleController::receiveEngineFeedback(EngineFeedback feedback) {
    auto result = game_->receiveEngineFeedback(std::move(feedback));
    const bool before = streakResultVisible();
    openStreakResultWhenReady();
    result.redraw = result.redraw || before != streakResultVisible();
    return result;
}

std::optional<PuzzleRecord> PuzzleController::selectRegular(std::optional<PuzzleCursor> after) {
    auto result = catalog_->selectRegular(after, rating_.targetRating(difficulty_), selectionMode_);
    if (catalog_->exhausted() && !exhaustionWarned_) {
        notice_ = "Pool exhausted.\nRandom picks now\ninclude attempted\npuzzles.";
        exhaustionWarned_ = true;
    }
    return result;
}

void PuzzleController::persistSelection() {
    const auto& filter = catalog_->selection();
    statistics("puzzle selection",
               [&] { progress_->setPuzzleSelection({filter.minimum, filter.maximum, filter.themes}); });
}

void PuzzleController::setThemes(const std::vector<std::string>& themes) {
    if (themes != catalog_->selection().themes)
        exhaustionWarned_ = false;
    catalog_->setThemes(themes);
    persistSelection();
}

void PuzzleController::setRatingRange(int minimum, int maximum) {
    if (minimum != catalog_->selection().minimum || maximum != catalog_->selection().maximum)
        exhaustionWarned_ = false;
    catalog_->setRatingRange(minimum, maximum);
    persistSelection();
}

void PuzzleController::setSoundSettings(SoundSettings settings) {
    if (settings == sounds_)
        return;
    sounds_ = settings;
    statistics("sound preferences", [&] { progress_->setSoundSettings(settings); });
}

bool PuzzleController::loadReview(size_t index) {
    while (!reviewPlaylist_.empty()) {
        index %= reviewPlaylist_.size();
        if (auto record = catalog_->find(reviewPlaylist_[index])) {
            reviewIndex_ = index;
            cursor_ = record->cursor;
            if (game_)
                game_->load(record->puzzle);
            else
                game_.emplace(record->puzzle, progress_->wrongMoveMode());
            visitRatingEligible_ = false;
            visitSelectionKey_.reset();
            recorded_ = false;
            pendingSeen_ = true;
            ratingDelta_.reset();
            activePracticeMode_ = PracticeMode::Review;
            solutionSoundFailed_ = false;
            encounterFinalized_ = false;
            return true;
        }
        reviewPlaylist_.erase(reviewPlaylist_.begin() + static_cast<std::ptrdiff_t>(index));
    }
    return false;
}

void PuzzleController::refreshReviewOptions() {
    refreshReviewOptions(progress_->now());
}

void PuzzleController::refreshReviewOptions(int64_t timestamp) {
    reviewCounts_ = progress_->failedPuzzleCounts(timestamp);
    const auto& counts = reviewCounts_;
    reviewPeriods_.clear();
    size_t previous = 0;
    auto selected = reviewHorizon_;
    for (size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] > previous) {
            reviewPeriods_.push_back(static_cast<ReviewHorizon>(i));
            previous = counts[i];
        }
        if (i == static_cast<size_t>(reviewHorizon_) && counts[i] > 0)
            selected = reviewPeriods_.back();
    }
    if (!reviewPeriods_.empty() && !counts[static_cast<size_t>(reviewHorizon_)])
        selected = reviewPeriods_.front();
    if (selected != reviewHorizon_) {
        reviewHorizon_ = selected;
        statistics("review horizon", [&] { progress_->setReviewHorizon(reviewHorizon_); });
    }
    reviewCount_ = counts[static_cast<size_t>(reviewHorizon_)];
    if (reviewPeriods_.empty() && practiceMode_ == PracticeMode::Review) {
        practiceMode_ = PracticeMode::Regular;
        statistics("practice mode", [&] { progress_->setPracticeMode(practiceMode_); });
    }
}

bool PuzzleController::startReview() {
    const auto timestamp = progress_->now();
    refreshReviewOptions(timestamp);
    auto playlist = progress_->failedPuzzles(reviewHorizon_, timestamp);
    reviewCount_ = playlist.size();
    if (playlist.empty()) {
        practiceMode_ = PracticeMode::Regular;
        statistics("practice mode", [&] { progress_->setPracticeMode(practiceMode_); });
        resumeRegular();
        notice_ = "No failed puzzles.\nReturned to\nRegular practice";
        return false;
    }
    if (game_ && activePracticeMode_ == PracticeMode::Regular && !game().state().attempted)
        suspendedRegular_ = SuspendedRegular{game().puzzle(), cursor_, visitRatingEligible_, visitSelectionKey_,
                                             game().state().pickedRandom};
    reviewPlaylist_ = std::move(playlist);
    reviewIndex_ = 0;
    if (!loadReview(0)) {
        practiceMode_ = PracticeMode::Regular;
        statistics("practice mode", [&] { progress_->setPracticeMode(practiceMode_); });
        resumeRegular();
        notice_ = "No failed puzzles.\nReturned to\nRegular practice";
        return false;
    }
    notice_.clear();
    return true;
}

bool PuzzleController::resumeRegular() {
    if (activePracticeMode_ == PracticeMode::Regular)
        return false;
    if (suspendedRegular_) {
        cursor_ = suspendedRegular_->cursor;
        visitRatingEligible_ = suspendedRegular_->ratingEligible;
        visitSelectionKey_ = suspendedRegular_->selectionKey;
        game_->load(suspendedRegular_->puzzle, suspendedRegular_->pickedRandom);
        suspendedRegular_.reset();
    } else {
        auto next = catalog_->restore();
        if (!next)
            next = selectRegular();
        if (!next) {
            notice_ = "No matching puzzles";
            return false;
        }
        cursor_ = next->cursor;
        visitRatingEligible_ = !catalog_->selection().themeFiltered();
        visitSelectionKey_ = catalog_->selectionKey();
        game_->load(next->puzzle, catalog_->selection().adaptive && selectionMode_ == SelectionMode::Random);
    }
    activePracticeMode_ = PracticeMode::Regular;
    solutionSoundFailed_ = false;
    encounterFinalized_ = false;
    reviewPlaylist_.clear();
    recorded_ = false;
    pendingSeen_ = true;
    ratingDelta_.reset();
    return true;
}

bool PuzzleController::leaveOptions() {
    // The displayed board can still belong to an abandoned/finished streak.
    // Only a live run may be resumed without starting a replacement ladder.
    if (practiceMode_ == PracticeMode::Streak && streakActive())
        return false;
    return practiceMode_ == PracticeMode::Streak   ? startStreak()
           : practiceMode_ == PracticeMode::Review ? startReview()
                                                   : resumeRegular();
}

bool PuzzleController::statistics(const char* operation, const std::function<void()>& write) {
    if (!statisticsEnabled_)
        return false;
    try {
        write();
        return true;
    } catch (const std::runtime_error& error) {
        std::cerr << "Statistics disabled after " << operation << " for " << (game_ ? game().puzzle().id : "startup")
                  << ": " << error.what() << '\n';
        historyWarning_ = "History not saved";
        statisticsEnabled_ = false; // No per-frame retries or SD log/write storm.
        return false;
    }
}

void PuzzleController::saveProgress(int64_t timestamp, int64_t today) {
    if (!game().state().attempted)
        return;
    encounterFinalized_ = true;
    if (activePracticeMode_ == PracticeMode::Streak) {
        if (!streakRunActive() || recorded_)
            return;
        const bool solved = game().successfulAttempt();
        const bool finish = !solved || streakPosition_ + 1 >= streakPuzzles_.size();
        if (!solved && game().state().mistaken && !game().state().assisted)
            streakFailureSoundPending_ = true;
        std::optional<ProgressStore::StreakRecords> previous;
        const bool saved = statistics("record Puzzle Streak puzzle", [&] {
            if (finish)
                previous = progress_->streakRecords(today);
            progress_->recordStreakPuzzle(game().puzzle().id, solved, today, finish,
                                          solved ? StreakOutcome::Completed : StreakOutcome::Mistake, timestamp);
        });
        if (finish)
            setStreakRecord(saved ? previous : std::nullopt, streakScore_ + (solved ? 1 : 0));
        recorded_ = true;
        if (solved) {
            ++streakPosition_;
            ++streakScore_;
            streakDisplayScore_ = streakScore_;
            if (finish) {
                streakPhase_ = StreakPhase::ResultPending;
                streakResultOutcome_ = StreakOutcome::Completed;
            } else {
                streakPhase_ = StreakPhase::WaitingNext;
                streakAdvanceElapsed_ = 0;
            }
        } else {
            streakPhase_ = StreakPhase::ResultPending;
            streakDisplayScore_ = streakScore_;
            streakResultOutcome_ = StreakOutcome::Mistake;
        }
        return;
    }
    if (!statisticsEnabled_)
        return;
    if (!recorded_) {
        if (statistics("record", [&] {
                progress_->recordRated(game().puzzle().id, game().successfulAttempt(),
                                       std::stod(game().puzzle().rating), today, visitRatingEligible_, timestamp);
                const auto updated = progress_->playerRating();
                if (updated.rating != rating_.rating)
                    ratingDelta_ = std::lround(updated.rating) - std::lround(rating_.rating);
                rating_ = updated;
            })) {
            recorded_ = true;
        }
    }
}

bool PuzzleController::refreshStreak(int64_t today) {
    const auto length = progress_->hotStreak().current(today);
    const bool solvedToday = length > 0 && progress_->hotStreak().lastSolvedDay == today;
    const bool changed = length != streakLength_ || solvedToday != streakSolvedToday_;
    streakLength_ = length;
    streakSolvedToday_ = solvedToday;
    return changed;
}

std::string PuzzleController::playerRatingLabel() const {
    if (rating_.calibrating)
        return "calibrating";
    auto label = rating_.label();
    if (ratingDelta_)
        label += " (" + std::string(*ratingDelta_ >= 0 ? "+" : "") + std::to_string(*ratingDelta_) + ")";
    return label;
}

PuzzleController::Modal PuzzleController::activeModal() const {
    // Controller overlays pause the board, whose chooser remains owned by Game.
    if (std::holds_alternative<NextPuzzleDialog>(modal_))
        return Modal::NextPuzzle;
    if (streakResultVisible())
        return Modal::StreakResult;
    if (game().state().solutionDialog != SolutionDialog::Closed)
        return Modal::Solution;
    return Modal::None;
}

std::optional<UpdateResult> PuzzleController::updateNextConfirmation(Action action) {
    if (action == Action::Cancel || action == Action::FocusLost || action == Action::Quit) {
        modal_ = std::monostate{};
        if (action == Action::Quit)
            return game_->update(action, 0);
        return UpdateResult{true};
    }
    if (action == Action::Left || action == Action::Right) {
        const auto choice = action == Action::Left ? NextPuzzleDialog::KeepSolving : NextPuzzleDialog::NextPuzzle;
        const bool changed = nextPuzzleDialog() != choice;
        modal_ = choice;
        return UpdateResult{changed};
    }
    if (action == Action::Confirm && nextPuzzleDialog() == NextPuzzleDialog::KeepSolving) {
        modal_ = std::monostate{};
        return UpdateResult{true};
    }
    if (action != Action::Next && action != Action::Confirm)
        return UpdateResult{};
    modal_ = std::monostate{};
    return std::nullopt; // Continue through ordinary navigation, with the board clock paused.
}

UpdateResult PuzzleController::updateStreakResult(Action action, double dt) {
    if (action == Action::Retry || action == Action::Next || action == Action::Quit ||
        action == Action::CyclePracticeMode || action == Action::PreviousPracticeMode)
        streakFailureSoundPending_ = false;
    refreshStreak(localDay(progress_->now()));
    if (action == Action::Quit) {
        modal_ = std::monostate{};
        return game_->update(action, dt);
    }
    if (action == Action::Left || action == Action::Right) {
        const auto choice = action == Action::Left ? StreakResultChoice::Dismiss : StreakResultChoice::NewStreak;
        const bool changed = choice != streakResultChoice();
        modal_ = choice;
        return {changed};
    }
    if (action == Action::Cancel) {
        modal_ = std::monostate{};
        game_->update(Action::ResumePlayOn, 0);
        return {true};
    }
    if (action == Action::Confirm) {
        if (streakResultChoice() == StreakResultChoice::NewStreak) {
            const bool started = startStreak();
            if (!started)
                game_->update(Action::ResumePlayOn, 0);
            return {true, started ? Action::Next : Action::None};
        }
        modal_ = std::monostate{};
        game_->update(Action::ResumePlayOn, 0);
        return {true};
    }
    return {};
}

UpdateResult PuzzleController::update(Action action, double dt) {
    const auto modal = activeModal();
    switch (modal) {
    case Modal::NextPuzzle:
        if (auto handled = updateNextConfirmation(action))
            return *handled;
        // Confirmed Next uses the same save/navigation path without reopening
        // the warning or advancing the paused board clock.
        return updateGame(Action::Next, 0, Modal::None);
    case Modal::StreakResult:
        return updateStreakResult(action, dt);
    case Modal::Solution:
        // Game handles chooser input; assistance still needs the shared history,
        // sound and streak bookkeeping below. Controller shortcuts stay disabled.
        return updateGame(action, dt, modal);
    case Modal::None:
        // A skip that needs confirmation must be requested on a settled board.
        // Other Next paths retain their existing behavior during animations.
        if (action == Action::Next && !streaking() && attemptPending()) {
            if (game().busy())
                return {};
            modal_ = NextPuzzleDialog::KeepSolving;
            return {true};
        }
        return updateGame(action, dt, modal);
    }
    return {};
}

UpdateResult PuzzleController::updateGame(Action action, double dt, Modal modal) {
    if (action == Action::Retry || action == Action::Next || action == Action::Quit ||
        action == Action::CyclePracticeMode || action == Action::PreviousPracticeMode)
        streakFailureSoundPending_ = false;
    const auto timestamp = progress_->now();
    const auto today = localDay(timestamp);
    const bool streakChanged = refreshStreak(today);
    if (activePracticeMode_ == PracticeMode::Streak) {
        if (streakRunActive() && action == Action::Next)
            return {};
        if (streakPhase_ == StreakPhase::WaitingNext && action == Action::Retry)
            return {};
        // An ended run never resumes through solving/restarting its final board.
        // Ask before replacing that board with a new run.
        if (!streakRunActive() && game().finalMoveLanded() && action == Action::Confirm) {
            modal_ = StreakResultChoice::Dismiss;
            return {true};
        }
        if (!streakRunActive() && action == Action::Next) {
            const bool started = startStreak();
            return {true, started ? Action::Next : Action::None};
        }
        // Completed streak puzzles advance on the one-second model deadline,
        // never through the ordinary solved-puzzle Confirm shortcut.
        if (streakRunActive() && game().state().session.solved && action == Action::Confirm)
            action = Action::None;
    }
    const bool cycleDifficulty =
        modal == Modal::None && activePracticeMode_ == PracticeMode::Regular && action == Action::CycleDifficulty;
    // Options preferences follow the selected mode, even before leaving Options
    // replaces the board from the previous practice mode.
    const bool cycleMode = modal == Modal::None && practiceMode_ == PracticeMode::Regular &&
                           (action == Action::CycleSelectionMode || action == Action::PreviousSelectionMode);
    const bool cyclePractice =
        modal == Modal::None && (action == Action::CyclePracticeMode || action == Action::PreviousPracticeMode);
    const bool cycleHorizon =
        modal == Modal::None && (action == Action::CycleReviewHorizon || action == Action::PreviousReviewHorizon);
    const auto previousWrongMoveMode = game().state().wrongMoveMode;
    auto result =
        game_->update(cycleDifficulty || cycleMode || cyclePractice || cycleHorizon ? Action::None : action, dt);
    solutionSoundFailed_ = solutionSoundFailed_ || game().state().mistaken || game().state().assisted;
    result.cleanSolveLanded = result.cleanSolveLanded && !solutionSoundFailed_;
    if (game().state().wrongMoveMode != previousWrongMoveMode)
        statistics("wrong move mode", [&] { progress_->setWrongMoveMode(game().state().wrongMoveMode); });
    if (cycleMode) {
        exhaustionWarned_ = false;
        if (action == Action::PreviousSelectionMode) {
            if (selectionMode_ == SelectionMode::Random) {
                selectionMode_ = SelectionMode::AutoAdjust;
                difficulty_ = Difficulty::Easiest;
            } else if (difficulty_ == Difficulty::Normal) {
                selectionMode_ = SelectionMode::Random;
            } else {
                difficulty_ = difficulty_ == Difficulty::Hard       ? Difficulty::Normal
                              : difficulty_ == Difficulty::VeryHard ? Difficulty::Hard
                              : difficulty_ == Difficulty::Easy     ? Difficulty::VeryHard
                                                                    : Difficulty::Easy;
            }
        } else if (selectionMode_ == SelectionMode::Random) {
            selectionMode_ = SelectionMode::AutoAdjust;
            difficulty_ = Difficulty::Normal;
        } else if (difficulty_ == Difficulty::Easiest) {
            selectionMode_ = SelectionMode::Random;
        } else {
            difficulty_ = difficulty_ == Difficulty::Normal     ? Difficulty::Hard
                          : difficulty_ == Difficulty::Hard     ? Difficulty::VeryHard
                          : difficulty_ == Difficulty::VeryHard ? Difficulty::Easy
                                                                : Difficulty::Easiest;
        }
        statistics("puzzle selection", [&] { progress_->setSelectionPreference(selectionMode_, difficulty_); });
        result.redraw = true;
    }
    if (cycleDifficulty && !reviewing() && selectionMode_ == SelectionMode::AutoAdjust) {
        exhaustionWarned_ = false;
        difficulty_ = nextDifficulty(difficulty_);
        statistics("difficulty", [&] { progress_->setDifficulty(difficulty_); });
        result.redraw = true;
    }
    if (cyclePractice) {
        refreshReviewOptions();
        if (practiceMode_ == PracticeMode::Streak && streakRunActive())
            finishActiveStreak(StreakOutcome::ModeChanged);
        if (action == Action::PreviousPracticeMode)
            practiceMode_ = practiceMode_ == PracticeMode::Regular ? PracticeMode::Streak
                            : practiceMode_ == PracticeMode::Streak
                                ? (reviewPeriods_.empty() ? PracticeMode::Regular : PracticeMode::Review)
                                : PracticeMode::Regular;
        else
            practiceMode_ = practiceMode_ == PracticeMode::Regular
                                ? (reviewPeriods_.empty() ? PracticeMode::Streak : PracticeMode::Review)
                            : practiceMode_ == PracticeMode::Review ? PracticeMode::Streak
                                                                    : PracticeMode::Regular;
        statistics("practice mode", [&] { progress_->setPracticeMode(practiceMode_); });
        result.redraw = true;
    }
    if (cycleHorizon) {
        refreshReviewOptions();
        const auto current = std::find(reviewPeriods_.begin(), reviewPeriods_.end(), reviewHorizon_);
        if (current != reviewPeriods_.end()) {
            if (action == Action::PreviousReviewHorizon)
                reviewHorizon_ = current == reviewPeriods_.begin() ? reviewPeriods_.back() : *std::prev(current);
            else
                reviewHorizon_ =
                    std::next(current) == reviewPeriods_.end() ? reviewPeriods_.front() : *std::next(current);
        }
        reviewCount_ = reviewCounts_[static_cast<size_t>(reviewHorizon_)];
        statistics("review horizon", [&] { progress_->setReviewHorizon(reviewHorizon_); });
        result.redraw = true;
    }
    if (action != Action::None && result.redraw)
        notice_.clear();
    saveProgress(timestamp, today);
    // Ending the run is recorded at submission, but audio belongs to the wrong
    // move's destination landing (immediate for an already-previewed promotion).
    // A setup/replay landing in the same update must not trigger it early.
    if (streakFailureSoundPending_ && result.movesLanded &&
        (game().state().playOn ? !game().state().playOn->animations.active()
                               : game().state().rejected.remaining <= MoveAnimation::duration)) {
        result.streakMistakeLanded = true;
        streakFailureSoundPending_ = false;
    }
    // An ended run's board remains playable/restartable, but solving it cannot
    // award another Puzzle Streak success or trigger its celebration.
    if (activePracticeMode_ == PracticeMode::Streak)
        result.cleanSolveLanded =
            result.cleanSolveLanded &&
            (streakPhase_ == StreakPhase::WaitingNext ||
             (streakPhase_ == StreakPhase::ResultPending && streakResultOutcome_ == StreakOutcome::Completed));
    openStreakResultWhenReady();
    if (activePracticeMode_ == PracticeMode::Streak && streakPhase_ == StreakPhase::WaitingNext &&
        game().finalMoveLanded()) {
        streakAdvanceElapsed_ += dt;
        if (streakAdvanceElapsed_ >= streakAdvanceDelay) {
            if (!loadStreakPuzzle()) {
                finishActiveStreak(StreakOutcome::Completed);
                streakResultOutcome_ = StreakOutcome::Completed;
                streakPhase_ = StreakPhase::ResultPending;
                openStreakResultWhenReady();
            }
            result.redraw = true;
        }
    }
    result.redraw = refreshStreak(today) || streakChanged || result.redraw;
    if (activePracticeMode_ == PracticeMode::Streak && result.navigation == Action::Next) {
        result.navigation = Action::None;
        return result;
    }
    if (result.navigation != Action::Next && result.navigation != Action::Retry)
        return result;
    if (result.navigation == Action::Next && activePracticeMode_ == PracticeMode::Review) {
        if (!loadReview(reviewIndex_ + 1))
            notice_ = "No failed puzzles in this review period";
    } else if (result.navigation == Action::Next) {
        auto next = selectRegular(cursor_);
        catalogWarning_ = catalog_->skippedLastSelection() ? "Skipped bad puzzle" : "";
        if (!next) {
            notice_ = catalog_->skippedLastSelection() ? "No valid puzzles" : "No matching puzzles";
            return result;
        }
        cursor_ = next->cursor;
        visitRatingEligible_ = !catalog_->selection().themeFiltered();
        visitSelectionKey_ = catalog_->selectionKey();
        game_->load(next->puzzle, catalog_->selection().adaptive && selectionMode_ == SelectionMode::Random);
        solutionSoundFailed_ = false;
        encounterFinalized_ = false;
    } else
        game_->load(game().puzzle(), game().state().pickedRandom);
    if (activePracticeMode_ != PracticeMode::Review || result.navigation == Action::Retry) {
        // Restart resets the board, not an outcome already finalized in this encounter.
        if (result.navigation != Action::Retry)
            recorded_ = false;
        pendingSeen_ = true;
        ratingDelta_.reset();
    }
    return result;
}

bool PuzzleController::presented() {
    // The explanation's reading interval begins only once the held destination
    // and result were actually presented, not while the engine/menu was busy.
    game_->update(Action::ExplanationPresented, 0);
    if (!pendingSeen_)
        return false;
    pendingSeen_ = false;
    const auto previousWarning = historyWarning_;
    statistics("markSeen", [&] { progress_->markSeen(game().puzzle().id, visitSelectionKey_); });
    return historyWarning_ != previousWarning;
}
std::optional<double> PuzzleController::nextVisualDelay(double sinceUpdate, double sinceDraw) const {
    switch (activeModal()) {
    case Modal::NextPuzzle:
    case Modal::StreakResult:
        return {};
    case Modal::Solution:
    case Modal::None:
        break; // Game owns the solution chooser's paused deadlines.
    }
    auto delay = game().nextVisualDelay(sinceUpdate, sinceDraw);
    if (activePracticeMode_ == PracticeMode::Streak && streakPhase_ == StreakPhase::WaitingNext &&
        game().finalMoveLanded()) {
        const auto streakDelay = std::max(0.0, streakAdvanceDelay - streakAdvanceElapsed_ - sinceUpdate);
        if (!delay || streakDelay < *delay)
            delay = streakDelay;
    }
    return delay;
}
// Closing suspends a clean unfinished puzzle, rather than abandoning its attempt.
// Mistakes, assistance, and completed solutions have already been finalized.
void PuzzleController::finish() {
    const auto timestamp = progress_->now();
    saveProgress(timestamp, localDay(timestamp));
}
} // namespace pocket

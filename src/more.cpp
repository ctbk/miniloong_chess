#include "more.hpp"
#include "controls.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace pocket {
std::string MoreScreen::ratingRowLabel(RatingField field) const {
    if (field == RatingField::Minimum)
        return "Minimum rating:  < " +
               std::to_string(std::clamp(databaseSelection_.minimum, minimumPickerRating, maximumPickerRating)) + " >";
    if (field == RatingField::Maximum)
        return "Maximum rating:  < " +
               std::to_string(std::clamp(databaseSelection_.maximum, minimumPickerRating, maximumPickerRating)) + " >";
    return std::string(databaseSelection_.minimum == 0 && databaseSelection_.maximum == 4000 ? "[x] " : "[ ] ") +
           "All ratings";
}

MoreScreen::MoreScreen() {
    configure(SelectionMode::AutoAdjust, Difficulty::Normal);
    refreshSounds({});
}

bool MoreScreen::inActivity() const {
    return std::any_of(activityTabs.begin(), activityTabs.end(),
                       [this](const ActivityTab& tab) { return tab.screen == activityTab(); });
}

Screen MoreScreen::activityTab() const {
    return state_.screen == Screen::PuzzleDetail ? Screen::History : state_.screen;
}

std::string MoreScreen::activityNavigationHints(bool handheld, bool menuOpensOptions) const {
    std::string hints = std::string(handheld ? "B: back  " : "Backspace: back  ") +
                        optionsControlLabel(handheld, menuOpensOptions) + ": puzzle" +
                        (handheld ? "  L/R: tabs" : "  PgUp/PgDn: tabs");
    if (state_.screen == Screen::PuzzleDetail)
        return hints + "  Up/Down: previous/next";
    switch (activityTab()) {
    case Screen::Calendar:
        hints += handheld ? "  D-pad: select day" : "  Arrows: select day";
        hints += state_.solvedOnly ? "  X: All activity" : "  X: Solved only";
        break;
    case Screen::Rating:
        hints += handheld ? "  D-pad Left/Right: select day" : "  Left/Right: select day";
        break;
    case Screen::Performance:
        hints += handheld ? "  D-pad Left/Right: change period" : "  Left/Right: change period";
        break;
    case Screen::History:
        hints += "  Up/Down: 1  Left/Right: " + std::to_string(historyVisibleRows);
        hints += handheld ? "  A: view" : "  Enter: view";
        break;
    default:
        break;
    }
    return hints;
}

std::string MoreScreen::soundsLabel() const {
    std::string value = sounds_.moves ? "Moves" : "";
    const char* solution = sounds_.solution == SolutionSound::AnyPuzzle    ? "All solutions"
                           : sounds_.solution == SolutionSound::StreakOnly ? "Streak solutions"
                                                                           : "";
    if (*solution) {
        if (!value.empty())
            value += " + ";
        value += solution;
    }
    return "Sounds: " + (value.empty() ? "None" : value);
}

void MoreScreen::refreshSounds(SoundSettings settings) {
    sounds_ = settings;
    soundRows_ = {
        {{SoundItem::Moves, std::string("After moves: ") + (sounds_.moves ? "On" : "Off")},
         {SoundItem::Solution, std::string("After puzzle solution: ") + solutionSoundLabel(sounds_.solution)}}};
    for (auto& row : rows_)
        if (row.item == MoreItem::Sounds)
            row.label = soundsLabel();
}

std::string MoreScreen::puzzleSelectionLabel() const {
    const auto& selection = databaseSelection_;
    const auto count = selection.themes.size();
    const std::string themes = !count ? "All themes" : std::to_string(count) + (count == 1 ? " theme" : " themes");
    const std::string ratings = selection.minimum == 0 && selection.maximum == 4000
                                    ? "All ratings"
                                    : std::to_string(selection.minimum) + "-" + std::to_string(selection.maximum);
    return "Puzzles: " + themes + ", " + ratings;
}

void MoreScreen::refreshSelection(PuzzleFilter selection) {
    databaseSelection_ = std::move(selection);
    auto& themes = databaseSelection_.themes;
    std::sort(themes.begin(), themes.end());
    themes.erase(std::unique(themes.begin(), themes.end()), themes.end());
    for (auto& row : rows_)
        if (row.item == MoreItem::Database)
            row.label = puzzleSelectionLabel();
}

void MoreScreen::refreshDatabase(PuzzleFilter selection, PuzzleDatabaseStats statistics) {
    refreshSelection(std::move(selection));
    databaseStatistics_ = statistics;
}

void MoreScreen::refreshThemes(std::vector<std::string> themes) {
    themes_ = std::move(themes);
    state_.themeSelection = std::min(state_.themeSelection, static_cast<int>(themes_.size()));
    keepThemeSelectionVisible();
}

const PuzzleAttempt* MoreScreen::selectedAttempt() const {
    return state_.historySelection < 0 ? nullptr : &history_.at(state_.historySelection);
}

void MoreScreen::refreshHistory(std::vector<PuzzleAttempt> attempts) {
    const int64_t selected = state_.historySelection < 0 ? -1 : history_[state_.historySelection].id;
    history_ = std::move(attempts);
    state_.historySelection = history_.empty() ? -1 : 0;
    for (size_t i = 0; i < history_.size(); ++i)
        if (history_[i].id == selected)
            state_.historySelection = static_cast<int>(i);
    keepHistorySelectionVisible();
}

void MoreScreen::refreshPerformance(PuzzlePerformance performance) {
    int days = performance_.periods.empty() ? 1 : performance_.periods[state_.performancePeriod].days;
    performance_ = std::move(performance);
    state_.performancePeriod = 0;
    for (size_t i = 0; i < performance_.periods.size(); ++i)
        if (performance_.periods[i].days <= days)
            state_.performancePeriod = static_cast<int>(i);
}

const ActivityDay* MoreScreen::selectedDay() const {
    return state_.selectedDay < 0 ? nullptr : &activity_.days.at(state_.selectedDay);
}

void MoreScreen::configure(SelectionMode mode, Difficulty difficulty, WrongMoveMode wrongMove, PracticeMode practice,
                           ReviewHorizon horizon, size_t reviewCount, bool activeStreak, bool multipleReviewPeriods) {
    if (!rows_.empty() && mode == mode_ && difficulty == difficulty_ && wrongMove == wrongMove_ &&
        practice == practice_ && horizon == horizon_ && reviewCount == reviewCount_ && activeStreak == activeStreak_ &&
        multipleReviewPeriods == multipleReviewPeriods_)
        return;
    const auto selected = rows_.empty() ? MoreItem::PracticeMode : selectedRow().item;
    mode_ = mode;
    difficulty_ = difficulty;
    wrongMove_ = wrongMove;
    practice_ = practice;
    horizon_ = horizon;
    reviewCount_ = reviewCount;
    activeStreak_ = activeStreak;
    multipleReviewPeriods_ = multipleReviewPeriods;
    rows_ = {{MoreItem::PracticeMode, std::string("Practice mode: ") + practiceModeLabel(practice),
              practice == PracticeMode::Regular
                  ? "Solve unseen puzzles, with choices that can take your skill into account."
              : practice == PracticeMode::Review
                  ? "Replay puzzles you failed during the selected time period."
                  : "Solve progressively harder puzzles and build a win streak. One wrong move, and it's game over!",
              Action::CyclePracticeMode}};
    if (practice == PracticeMode::Review)
        rows_.push_back({MoreItem::ReviewHorizon,
                         std::string("Review period: ") + reviewHorizonLabel(horizon) + " (" +
                             std::to_string(reviewCount) + " puzzles)",
                         "Include puzzles failed at least once during this rolling period.", Action::CycleReviewHorizon,
                         Screen::More, multipleReviewPeriods});
    if (practice == PracticeMode::Regular)
        rows_.push_back({MoreItem::Database, puzzleSelectionLabel(),
                         "Choose the themes and difficulty for upcoming puzzles. Puzzles filtered by theme won't "
                         "affect your rating.",
                         Action::None, Screen::Database});
    if (practice == PracticeMode::Regular)
        rows_.push_back(
            {MoreItem::SelectionMode,
             "Next puzzle selection: " + (mode == SelectionMode::Random
                                              ? std::string("Random")
                                              : "Adjust (" + difficultyLabel(difficulty) + ")"),
             mode == SelectionMode::Random
                 ? "Random picks from all eligible unattempted puzzles, regardless of their rating."
                 : "Adjust matches puzzles to your rating.\n" + difficultyLabel(difficulty) + " targets about " +
                       std::to_string(int(std::lround(successProbability(difficulty) * 100))) + "% success.",
             Action::CycleSelectionMode});
    rows_.push_back({MoreItem::WrongMove, std::string("On a wrong move: ") + wrongMoveLabel(wrongMove),
                     wrongMove == WrongMoveMode::TakeBack
                         ? "Take back immediately so you can try again. No engine evaluation."
                     : wrongMove == WrongMoveMode::PlayOn
                         ? "Show your move's evaluation and the solution's, then play against Stockfish to see why "
                           "your move was wrong."
                         : "Show your move's evaluation and the solution's, then take back to try again",
                     Action::CycleWrongMove, Screen::More, true, true});
    rows_.push_back({MoreItem::Sounds, soundsLabel(), "Choose when to play sounds for moves and puzzle results.",
                     Action::None, Screen::Sounds, true, true});
    rows_.push_back({MoreItem::Calendar, "Activity", "Review your calendar, rating and theme performance.",
                     Action::None, Screen::Calendar, true, true});
    rows_.push_back({MoreItem::Credits, "Credits",
                     "Credits and licenses for the puzzles, piece set and Stockfish engine.", Action::None,
                     Screen::Credits, true, true});
    for (auto& row : rows_) {
        if (row.action == Action::CyclePracticeMode)
            row.previousAction = Action::PreviousPracticeMode;
        if (row.action == Action::CycleReviewHorizon)
            row.previousAction = Action::PreviousReviewHorizon;
        if (row.action == Action::CycleSelectionMode)
            row.previousAction = Action::PreviousSelectionMode;
        if (row.action == Action::CycleWrongMove)
            row.previousAction = Action::PreviousWrongMove;
    }
    // Preserve the selected item when preference labels change.
    state_.selection = 0;
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].item == selected)
            state_.selection = static_cast<int>(i);
}

void MoreScreen::refreshActivity(ActivityCalendar activity) {
    const auto* day = selectedDay();
    const auto date = day ? day->date : "";
    activity_ = std::move(activity);
    state_.selectedTrendDay = static_cast<int>(activity_.ratingTrend.size()) - 1;
    state_.selectedDay = activity_.move(-1, 0, 0);
    for (size_t i = 0; i < activity_.days.size(); ++i)
        if (activity_.days[i].date == date)
            state_.selectedDay = static_cast<int>(i);
}

MoreUpdate MoreScreen::update(Action action) {
    if (action == Action::Quit)
        return {}; // Exit always reaches gameplay.
    if (state_.confirmEndStreak) {
        MoreUpdate result{true};
        if (action == Action::Cancel) {
            state_.confirmEndStreak = false;
            result.redraw = result.clearDirections = true;
        } else if (action == Action::Left || action == Action::Right) {
            const int choice = action == Action::Right ? 1 : 0;
            result.redraw = choice != state_.endStreakChoice;
            state_.endStreakChoice = choice;
        } else if (action == Action::Confirm) {
            if (state_.endStreakChoice == 1)
                result.puzzleAction = state_.endStreakAction;
            state_.confirmEndStreak = false;
            result.redraw = result.clearDirections = true;
        }
        return result;
    }
    if (inActivity() && (action == Action::Next || action == Action::Retry || action == Action::NextActivityTab ||
                         action == Action::PreviousActivityTab)) {
        const bool next = action == Action::Next || action == Action::NextActivityTab;
        const auto current = std::find_if(activityTabs.begin(), activityTabs.end(),
                                          [this](const ActivityTab& tab) { return tab.screen == activityTab(); });
        const auto index = static_cast<size_t>(current - activityTabs.begin());
        const auto tab = (index + (next ? 1 : activityTabs.size() - 1)) % activityTabs.size();
        state_.screen = activityTabs[tab].screen;
        MoreUpdate result{true, true, true};
        result.refreshPerformance = state_.screen == Screen::Performance;
        result.refreshHistory = state_.screen == Screen::History;
        return result;
    }
    if (action == Action::CycleActivity) {
        const bool calendar = state_.screen == Screen::Calendar;
        if (calendar)
            state_.solvedOnly = !state_.solvedOnly;
        return {true, calendar};
    }
    if (action == Action::More) {
        const bool opening = state_.screen == Screen::Puzzle;
        state_.screen = opening ? Screen::More : Screen::Puzzle;
        MoreUpdate result{true, true, true};
        result.exitedOptions = !opening;
        return result;
    }
    if (state_.screen == Screen::Puzzle)
        return {};
    MoreUpdate result{true, false,
                      state_.screen != Screen::Calendar && state_.screen != Screen::Rating &&
                          state_.screen != Screen::Themes && state_.screen != Screen::Ratings &&
                          state_.screen != Screen::History && state_.screen != Screen::PuzzleDetail};
    if (action == Action::Cancel) {
        result.exitedOptions = state_.screen == Screen::More;
        state_.screen = state_.screen == Screen::PuzzleDetail                                   ? Screen::History
                        : (state_.screen == Screen::Themes || state_.screen == Screen::Ratings) ? Screen::Database
                        : state_.screen == Screen::More                                         ? Screen::Puzzle
                                                                                                : Screen::More;
        if (state_.screen == Screen::Database)
            result.refreshNearby = std::exchange(nearbyStale_, false);
        result.redraw = result.clearDirections = true;
    } else if (state_.screen == Screen::More) {
        if (action == Action::Up || action == Action::Down) {
            const int count = static_cast<int>(rows_.size());
            state_.selection = (state_.selection + count + (action == Action::Up ? -1 : 1)) % count;
            result.redraw = true;
        } else if (action == Action::Confirm || action == Action::Right ||
                   (action == Action::Left && selectedRow().action != Action::None)) {
            const auto& row = selectedRow();
            if (!row.enabled)
                return result;
            if (row.item == MoreItem::PracticeMode && practice_ == PracticeMode::Streak && activeStreak_) {
                state_.confirmEndStreak = true;
                state_.endStreakChoice = 0;
                state_.endStreakAction = action == Action::Left ? row.previousAction : row.action;
                result.redraw = result.clearDirections = true;
                return result;
            }
            result.puzzleAction = action == Action::Left ? row.previousAction : row.action;
            state_.screen = row.destination;
            result.refreshActivity = row.destination == Screen::Calendar;
            if (result.refreshActivity)
                state_.solvedOnly = true;
            result.refreshDatabase = row.destination == Screen::Database;
            if (row.destination == Screen::Sounds)
                state_.soundSelection = 0;
            if (result.refreshDatabase) {
                state_.databaseRow = 0;
                nearbyStale_ = false;
            }
            result.redraw = true;
        }
    } else if (state_.screen == Screen::Sounds) {
        const int before = state_.soundSelection;
        if (action == Action::Up)
            state_.soundSelection = std::max(0, before - 1);
        if (action == Action::Down)
            state_.soundSelection = std::min(static_cast<int>(soundRows_.size()) - 1, before + 1);
        result.redraw = before != state_.soundSelection;
        if (action == Action::Left || action == Action::Right || action == Action::Confirm) {
            auto settings = sounds_;
            if (soundRows_[state_.soundSelection].item == SoundItem::Moves)
                settings.moves = !settings.moves;
            else
                settings.solution = static_cast<SolutionSound>(
                    (static_cast<int>(settings.solution) + (action == Action::Left ? 2 : 1)) % 3);
            refreshSounds(settings);
            result.soundsChanged = result.redraw = true;
        }
    } else if (state_.screen == Screen::Database) {
        const int before = state_.databaseRow;
        if (action == Action::Up)
            state_.databaseRow = 0;
        if (action == Action::Down)
            state_.databaseRow = 1;
        result.redraw = state_.databaseRow != before;
        if (action == Action::Confirm || action == Action::Right) {
            state_.screen = state_.databaseRow ? Screen::Ratings : Screen::Themes;
            state_.themeSelection = state_.ratingSelection = 0;
            state_.themeFirstRow = 0;
            result.redraw = true;
        }
    } else if (state_.screen == Screen::Ratings) {
        const int before = state_.ratingSelection;
        if (action == Action::Up)
            state_.ratingSelection = std::max(0, before - 1);
        if (action == Action::Down)
            state_.ratingSelection = std::min(static_cast<int>(ratingRows.size()) - 1, before + 1);
        result.redraw = state_.ratingSelection != before;
        auto& minimum = databaseSelection_.minimum;
        auto& maximum = databaseSelection_.maximum;
        const int oldMinimum = minimum, oldMaximum = maximum;
        if (action == Action::Confirm && selectedRatingField() == RatingField::All) {
            minimum = 0;
            maximum = 4000;
        }
        if ((action == Action::Left || action == Action::Right) && selectedRatingField() != RatingField::All) {
            // All ratings stays unrestricted until a numeric limit is edited.
            // Normalize older/CLI ranges only on an explicit edit.
            minimum = std::clamp(minimum, minimumPickerRating, maximumPickerRating);
            maximum = std::clamp(maximum, minimumPickerRating, maximumPickerRating);
            const int change = action == Action::Right ? ratingStep : -ratingStep;
            if (selectedRatingField() == RatingField::Minimum)
                minimum = std::clamp(minimum + change, minimumPickerRating, maximum);
            if (selectedRatingField() == RatingField::Maximum)
                maximum = std::clamp(maximum + change, minimum, maximumPickerRating);
        }
        result.ratingsChanged = minimum != oldMinimum || maximum != oldMaximum;
        result.redraw = result.redraw || result.ratingsChanged;
        if (action == Action::Confirm)
            result.clearDirections = true;
    } else if (state_.screen == Screen::Themes) {
        const int before = state_.themeSelection;
        const int count = static_cast<int>(themes_.size());
        if (action == Action::Up)
            state_.themeSelection = std::max(0, before - themeColumns_);
        if (action == Action::Down && count) {
            if (!before)
                state_.themeSelection = 1;
            else if ((before - 1) / themeColumns_ < (count - 1) / themeColumns_)
                state_.themeSelection = std::min(count, before + themeColumns_);
        }
        if (action == Action::Left && before && (before - 1) % themeColumns_)
            --state_.themeSelection;
        if (action == Action::Right && before && (before - 1) % themeColumns_ < themeColumns_ - 1 && before < count)
            ++state_.themeSelection;
        keepThemeSelectionVisible();
        result.redraw = state_.themeSelection != before;
        if (action == Action::Confirm) {
            result.clearDirections = true;
            auto& selected = databaseSelection_.themes;
            if (!state_.themeSelection) {
                result.themesChanged = !selected.empty();
                selected.clear();
            } else {
                const auto& token = themes_[state_.themeSelection - 1];
                auto found = std::find(selected.begin(), selected.end(), token);
                if (found == selected.end())
                    selected.push_back(token);
                else
                    selected.erase(found);
                result.themesChanged = true;
            }
            result.redraw = result.themesChanged;
        }
    } else if (state_.screen == Screen::History || state_.screen == Screen::PuzzleDetail) {
        const bool detail = state_.screen == Screen::PuzzleDetail;
        const int before = state_.historySelection;
        const int step = action == Action::Up                 ? -1
                         : action == Action::Down             ? 1
                         : !detail && action == Action::Left  ? -historyVisibleRows
                         : !detail && action == Action::Right ? historyVisibleRows
                                                              : 0;
        if (before >= 0 && step) {
            state_.historySelection = std::clamp(before + step, 0, static_cast<int>(history_.size()) - 1);
            if (action == Action::Left || action == Action::Right)
                state_.historyFirstRow += step;
        }
        keepHistorySelectionVisible();
        result.redraw = before != state_.historySelection;
        if (!detail && action == Action::Confirm && selectedAttempt()) {
            state_.screen = Screen::PuzzleDetail;
            result.redraw = result.clearDirections = true;
        }
    } else if (state_.screen == Screen::Performance) {
        const int before = state_.performancePeriod;
        if (!performance_.periods.empty() && (action == Action::Left || action == Action::Right))
            state_.performancePeriod = std::clamp(before + (action == Action::Left ? -1 : 1), 0,
                                                  static_cast<int>(performance_.periods.size()) - 1);
        result.redraw = before != state_.performancePeriod;
    } else if (state_.screen == Screen::Rating) {
        const int before = state_.selectedTrendDay;
        if (before >= 0 && (action == Action::Left || action == Action::Right))
            state_.selectedTrendDay = std::clamp(before + (action == Action::Left ? -1 : 1), 0,
                                                 static_cast<int>(activity_.ratingTrend.size()) - 1);
        result.redraw = before != state_.selectedTrendDay;
    } else if (state_.screen == Screen::Calendar) {
        const auto step = actionDirection(action);
        const auto selected = activity_.move(state_.selectedDay, step.x, step.y);
        result.redraw = selected != state_.selectedDay;
        state_.selectedDay = selected;
    }
    nearbyStale_ = nearbyStale_ || result.themesChanged || result.ratingsChanged;
    return result;
}

void MoreScreen::keepHistorySelectionVisible() {
    auto& first = state_.historyFirstRow;
    first = std::clamp(first, 0, std::max(0, static_cast<int>(history_.size()) - historyVisibleRows));
    if (state_.historySelection < first)
        first = std::max(0, state_.historySelection);
    else if (state_.historySelection >= first + historyVisibleRows)
        first = state_.historySelection - historyVisibleRows + 1;
}

void MoreScreen::keepThemeSelectionVisible() {
    if (!state_.themeSelection) {
        state_.themeFirstRow = 0;
        return;
    }
    const int rows = (static_cast<int>(themes_.size()) + themeColumns_ - 1) / themeColumns_;
    auto& first = state_.themeFirstRow;
    first = std::clamp(first, 0, std::max(0, rows - themeVisibleRows));
    const int selectedRow = (state_.themeSelection - 1) / themeColumns_;
    if (selectedRow < first)
        first = selectedRow;
    else if (selectedRow >= first + themeVisibleRows)
        first = selectedRow - themeVisibleRows + 1;
}
} // namespace pocket

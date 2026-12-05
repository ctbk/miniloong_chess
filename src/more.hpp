#pragma once
#include "activity.hpp"
#include "database.hpp"
#include "game.hpp"
#include "rating.hpp"
#include <array>
#include <string>
#include <vector>

namespace pocket {
enum class Screen {
    Puzzle,
    More,
    Calendar,
    Rating,
    Credits,
    Database,
    Themes,
    Ratings,
    Sounds,
    Performance,
    History,
    PuzzleDetail
};
struct ActivityTab {
    Screen screen;
    const char* label;
};
enum class SoundItem { Moves, Solution };
struct SoundRow {
    SoundItem item;
    std::string label;
};
enum class RatingField { All, Minimum, Maximum };
enum class MoreItem { PracticeMode, ReviewHorizon, Calendar, SelectionMode, WrongMove, Database, Credits, Sounds };
struct MoreRow {
    MoreItem item;
    std::string label, help;
    Action action = Action::None;
    Screen destination = Screen::More;
    bool enabled = true;
    bool bottomAnchored = false;
    Action previousAction = Action::None;
};
struct MoreState {
    Screen screen = Screen::Puzzle;
    int selection = 0, selectedDay = -1;
    bool solvedOnly = true;
    int selectedTrendDay = -1;
    bool confirmEndStreak = false;
    int endStreakChoice = 0; // Keep playing, End streak.
    Action endStreakAction = Action::CyclePracticeMode;
    int themeSelection = 0, databaseRow = 0, ratingSelection = 0;
    int themeFirstRow = 0;
    int soundSelection = 0;
    int performancePeriod = 0;
    int historySelection = -1, historyFirstRow = 0;
};
struct MoreUpdate {
    bool handled = false, redraw = false, clearDirections = false, refreshActivity = false;
    Action puzzleAction = Action::None;
    bool refreshDatabase = false, refreshNearby = false, themesChanged = false, ratingsChanged = false;
    bool exitedOptions = false;
    bool soundsChanged = false;
    bool refreshPerformance = false;
    bool refreshHistory = false;
};

// SDL/storage-free navigation. Rows are the single source for both activation
// and presentation. The adapter executes effects, then synchronizes preferences.
class MoreScreen {
  public:
    static constexpr int minimumPickerRating = 450, maximumPickerRating = 2800, ratingStep = 50;
    inline static constexpr std::array<RatingField, 3> ratingRows{
        {RatingField::All, RatingField::Minimum, RatingField::Maximum}};
    RatingField selectedRatingField() const { return ratingRows.at(state_.ratingSelection); }
    std::string ratingRowLabel(RatingField field) const;
    static constexpr int themeVisibleRows = 9;
    int themeColumns() const { return themeColumns_; }
    int firstThemeRow() const { return state_.themeFirstRow; }
    MoreScreen();
    const MoreState& state() const { return state_; }
    inline static constexpr std::array<ActivityTab, 4> activityTabs{{{Screen::Calendar, "Calendar"},
                                                                     {Screen::Rating, "Rating"},
                                                                     {Screen::Performance, "By Theme"},
                                                                     {Screen::History, "History"}}};
    bool inActivity() const;
    Screen activityTab() const;
    std::string activityNavigationHints(bool handheld, bool menuOpensOptions = false) const;
    const std::vector<MoreRow>& rows() const { return rows_; }
    const std::array<SoundRow, 2>& soundRows() const { return soundRows_; }
    const SoundSettings& soundSettings() const { return sounds_; }
    std::string soundsLabel() const;
    void refreshSounds(SoundSettings settings);
    const PuzzleFilter& databaseSelection() const { return databaseSelection_; }
    const PuzzleDatabaseStats& databaseStatistics() const { return databaseStatistics_; }
    const std::vector<std::string>& themes() const { return themes_; }
    std::string puzzleSelectionLabel() const;
    void refreshSelection(PuzzleFilter selection);
    void refreshDatabase(PuzzleFilter selection, PuzzleDatabaseStats statistics);
    void refreshNearby(int64_t count) { databaseStatistics_.availableNearby = count; }
    void refreshThemes(std::vector<std::string> themes);
    const ActivityCalendar& activity() const { return activity_; }
    const PuzzlePerformance& performance() const { return performance_; }
    static constexpr int historyVisibleRows = 12;
    const std::vector<PuzzleAttempt>& history() const { return history_; }
    const PuzzleAttempt* selectedAttempt() const;
    void refreshHistory(std::vector<PuzzleAttempt> attempts);
    void refreshPerformance(PuzzlePerformance performance);
    const MoreRow& selectedRow() const { return rows_.at(state_.selection); }
    const ActivityDay* selectedDay() const;
    void configure(SelectionMode mode, Difficulty difficulty, WrongMoveMode wrongMove = WrongMoveMode::TakeBack,
                   PracticeMode practice = PracticeMode::Regular, ReviewHorizon horizon = ReviewHorizon::Week,
                   size_t reviewCount = 0, bool activeStreak = false, bool multipleReviewPeriods = true);
    void refreshActivity(ActivityCalendar activity);
    MoreUpdate update(Action action);

  private:
    void keepHistorySelectionVisible();
    void keepThemeSelectionVisible();
    static constexpr int themeColumns_ = 3;
    MoreState state_;
    std::vector<MoreRow> rows_;
    ActivityCalendar activity_;
    PuzzlePerformance performance_;
    std::vector<PuzzleAttempt> history_;
    PuzzleFilter databaseSelection_;
    PuzzleDatabaseStats databaseStatistics_;
    bool nearbyStale_ = false;
    std::vector<std::string> themes_;
    SelectionMode mode_ = SelectionMode::AutoAdjust;
    Difficulty difficulty_ = Difficulty::Normal;
    WrongMoveMode wrongMove_ = WrongMoveMode::TakeBack;
    size_t reviewCount_ = 0;
    PracticeMode practice_ = PracticeMode::Regular;
    ReviewHorizon horizon_ = ReviewHorizon::Week;
    bool activeStreak_ = false;
    bool multipleReviewPeriods_ = true;
    SoundSettings sounds_;
    std::array<SoundRow, 2> soundRows_;
};
} // namespace pocket

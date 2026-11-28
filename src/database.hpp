#pragma once
#include "puzzle.hpp"
#include "rating.hpp"
#include "streak.hpp"
#include "activity.hpp"
#include "performance.hpp"
#include "game.hpp"
#include "sound_settings.hpp"
#include <sqlite3.h>
#include <cstdint>
#include <ctime>
#include <optional>
#include <stdexcept>
#include <array>
#include <memory>
#include <initializer_list>
#include <functional>

namespace pocket {
class SchemaError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};
class Database {
  public:
    Database(const std::string& path, int flags);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&& other) noexcept;
    Database& operator=(Database&& other) noexcept;
    void exec(const std::string& sql);
    int integer(const std::string& sql) const;
    sqlite3* handle() const { return db; }

  private:
    sqlite3* db = nullptr;
};

struct SavedPuzzleSelection {
    int minimum = 0, maximum = 4000;
    std::vector<std::string> themes;
};

enum class PracticeMode { Regular, Review, Streak };
enum class ReviewHorizon { Week, Month, ThreeMonths, SixMonths, Year, All };
inline const char* practiceModeLabel(PracticeMode mode) {
    return mode == PracticeMode::Regular  ? "Regular practice"
           : mode == PracticeMode::Review ? "Review your mistakes"
                                          : "Puzzle Streak";
}
inline const char* reviewHorizonLabel(ReviewHorizon horizon) {
    switch (horizon) {
    case ReviewHorizon::Week:
        return "7 days";
    case ReviewHorizon::Month:
        return "30 days";
    case ReviewHorizon::ThreeMonths:
        return "90 days";
    case ReviewHorizon::SixMonths:
        return "180 days";
    case ReviewHorizon::Year:
        return "1 year";
    case ReviewHorizon::All:
        return "all";
    }
    return "all";
}

struct PuzzleAttempt {
    int64_t id = 0;
    std::string date, puzzleId;
    bool solved = false;
    std::optional<int> puzzleRating;
    std::optional<bool> rated;
    std::string themes;
    std::optional<chess::Board> startingBoard; // Solver's initial position, with setup applied.
    std::string setupMove;                     // Validated UCI move for the preview's last-move markers.
    std::string lichessUrl() const {
        // Encode custom-pack IDs as one URL path segment; real Lichess IDs stay unchanged.
        constexpr char hex[] = "0123456789ABCDEF";
        std::string url = "https://lichess.org/training/";
        for (const unsigned char c : puzzleId) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                c == '.' || c == '~')
                url += c;
            else {
                url += '%';
                url += hex[c >> 4];
                url += hex[c & 15];
            }
        }
        return url;
    }
};
inline constexpr int recentAttemptLimit = 100;

class ProgressStore {
  public:
    explicit ProgressStore(const std::string& path, std::function<int64_t()> clock = wallTime);
    int64_t now() const { return clock_(); }
    void markSeen(const std::string& puzzleId, std::optional<std::string> selection = {});
    void recordRated(const std::string& puzzleId, bool solved, double puzzleRating, std::optional<int64_t> day = {},
                     bool ratingEligible = true, std::optional<int64_t> timestamp = {});
    PlayerRating playerRating() const;
    const SavedPuzzleSelection& puzzleSelection() const { return preferences.selection; }
    void setPuzzleSelection(SavedPuzzleSelection selection);
    const HotStreak& hotStreak() const { return streak; }
    Difficulty difficulty() const { return preferences.difficulty; }
    void setDifficulty(Difficulty difficulty);
    SelectionMode selectionMode() const { return preferences.selectionMode; }
    void setSelectionMode(SelectionMode mode);
    void setSelectionPreference(SelectionMode mode, Difficulty difficulty);
    WrongMoveMode wrongMoveMode() const { return preferences.wrongMoveMode; }
    void setWrongMoveMode(WrongMoveMode mode);
    const SoundSettings& soundSettings() const { return preferences.sounds; }
    void setSoundSettings(SoundSettings settings);
    PracticeMode practiceMode() const { return preferences.practiceMode; }
    ReviewHorizon reviewHorizon() const { return preferences.reviewHorizon; }
    void setPracticeMode(PracticeMode mode);
    void setReviewHorizon(ReviewHorizon horizon);
    std::vector<std::string> failedPuzzles(ReviewHorizon horizon, int64_t now) const;
    std::array<size_t, 6> failedPuzzleCounts(int64_t now) const;
    ActivityCalendar activity() const { return activity(localDay(now())); }
    ActivityCalendar activity(int64_t today) const;
    PuzzlePerformance performance() const { return performance(now()); }
    PuzzlePerformance performance(int64_t now) const;
    std::vector<PuzzleAttempt> recentAttempts() const;
    struct StreakRecords {
        size_t day = 0, week = 0, month = 0, year = 0, allTime = 0;
        bool hasRuns = false;
    };
    StreakRecords streakRecords() const { return streakRecords(localDay(now())); }
    StreakRecords streakRecords(int64_t today) const;
    struct ActiveStreak {
        int64_t startedAt = 0;
        size_t position = 0, score = 0;
        std::vector<std::string> puzzles;
    };
    std::optional<ActiveStreak> activeStreak() const;
    void startStreak(const std::vector<std::string>& puzzles);
    void recordStreakPuzzle(const std::string& puzzleId, bool solved, int64_t today, bool finish,
                            StreakOutcome outcome = StreakOutcome::Mistake, std::optional<int64_t> timestamp = {});
    void skipStreakPuzzle();
    void finishStreak(int64_t today, StreakOutcome outcome, std::optional<int64_t> timestamp = {});
    // Stable read-only disk query handle; memory-only stores have no SD writer.
    sqlite3* handle() const { return db.handle(); }

  private:
    void record(sqlite3* writer, const std::string& puzzleId, bool solved, int64_t timestamp);
    std::unique_ptr<Database> openWriter();
    void writePreferences(const char* sql, std::initializer_list<int> values, const char* missingRow);
    std::function<int64_t()> clock_;
    Database db;
    std::string historyPath_;
    bool writesAllowed_ = true;
    struct Preferences {
        SavedPuzzleSelection selection;
        Difficulty difficulty = Difficulty::Normal;
        SelectionMode selectionMode = SelectionMode::AutoAdjust;
        WrongMoveMode wrongMoveMode = WrongMoveMode::TakeBack;
        SoundSettings sounds;
        PracticeMode practiceMode = PracticeMode::Regular;
        ReviewHorizon reviewHorizon = ReviewHorizon::Week;
    };
    static Preferences readPreferences(sqlite3* db);
    Preferences preferences;
    HotStreak streak;
};

enum class AttemptFilter { All, Attempted, Unattempted };
enum class SeenFilter { All, Seen, Unseen };
enum class PuzzleOrder { Catalog, Id };
struct PuzzleFilter {
    // Raw catalog access retains the unrestricted legacy mode; AppOptions
    // supplies normal play's unattempted/randomized nearest-15 selection policy.
    int minimum = 0, maximum = 4000;
    std::vector<std::string> themes; // Match any selected token; empty means all themes.
    AttemptFilter attempted = AttemptFilter::All;
    SeenFilter seen = SeenFilter::All;
    PuzzleOrder order = PuzzleOrder::Catalog;
    bool adaptive = false;
    bool explicitRatingRange = false, explicitThemes = false; // CLI overrides, including clearing saved filters.
    bool themeFiltered() const { return !themes.empty(); }
    bool filtered() const { return minimum != 0 || maximum != 4000 || themeFiltered(); }
};
struct PuzzleDatabaseStats {
    int64_t total = 0, attempted = 0, availableNearby = 0, themeSelected = 0, ratingSelected = 0;
    double attemptedPercent() const { return total ? 100.0 * attempted / total : 0; }
};

// Preserve SQLite's actual ordering value even when skipping fractional bad rows.
struct PuzzleCursor {
    int64_t key = 0;
    double rating = 0;
    std::string id;
};
struct PuzzleRecord {
    PuzzleCursor cursor;
    Puzzle puzzle;
};

class PuzzleStore {
  public:
    PuzzleStore(ProgressStore& progress, const std::string& catalog, const PuzzleFilter& filter = {});
    ~PuzzleStore();
    PuzzleStore(const PuzzleStore&) = delete;
    PuzzleStore& operator=(const PuzzleStore&) = delete;
    std::optional<PuzzleRecord> next(std::optional<PuzzleCursor> after = {}, bool wrap = true);
    std::optional<PuzzleRecord> select(std::optional<PuzzleCursor> after, double target,
                                       SelectionMode mode = SelectionMode::AutoAdjust);
    std::optional<PuzzleRecord> selectRegular(std::optional<PuzzleCursor> after, double target, SelectionMode mode);
    bool exhausted() const { return exhausted_; }
    std::optional<PuzzleRecord> restore();
    std::optional<PuzzleRecord> find(const std::string& id);
    std::vector<PuzzleRecord> selectStreak();
    std::optional<std::string> selectionKey() const;
    int64_t validateAll();
    const PuzzleFilter& selection() const { return filter; }
    void setThemes(std::vector<std::string> themes);
    void setRatingRange(int minimum, int maximum);
    std::vector<std::string> availableThemes() const;
    // Picker footers omit the nearby count; only the overview displays it.
    PuzzleDatabaseStats statistics(std::optional<double> nearbyRating = std::nullopt) const;
    int64_t availableNearby(double userRating) const;
    std::vector<std::string> queryPlan(std::optional<PuzzleCursor> after = {},
                                       SelectionMode mode = SelectionMode::AutoAdjust) const;
    size_t skippedLastSelection() const { return skipped; }

  private:
    std::string selectionSql(std::optional<PuzzleCursor> after) const;
    std::optional<PuzzleRecord> random(std::optional<PuzzleCursor> after);
    sqlite3* db;
    PuzzleFilter filter;
    std::string catalogIdentity;
    struct PickerIndex;
    PickerIndex& pickerIndex() const;
    mutable std::unique_ptr<PickerIndex> pickerIndex_;
    size_t skipped = 0;
    bool exhausted_ = false;
};

std::string defaultProgressPath();
} // namespace pocket

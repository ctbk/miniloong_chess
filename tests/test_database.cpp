#include "database.hpp"
#include "options.hpp"
#include "streak_bands.hpp"
#include <iostream>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>
#include <map>
#include <set>

void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int setting(sqlite3* db, const char* sql) {
    sqlite3_stmt* statement = nullptr;
    check(sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) == SQLITE_OK, "Prepare setting query");
    const bool row = sqlite3_step(statement) == SQLITE_ROW;
    const int value = sqlite3_column_int(statement, 0);
    sqlite3_finalize(statement);
    check(row, "Missing SQLite setting");
    return value;
}

void populateStreakBands(pocket::Database& db) {
    std::string sql = "UPDATE puzzles SET streak_band=CASE ";
#define STREAK_BAND(low, high, count) sql += "WHEN rating>=" #low " AND rating<" #high " THEN " + std::to_string(band++) + " ";
    int band = 0;
#include "streak_bands.def"
#undef STREAK_BAND
    db.exec(sql + "ELSE -1 END");
}

struct SelectionCatalog {
    std::filesystem::path path;
    SelectionCatalog(const std::string& source, int count) {
        pocket::ProgressStore history(":memory:");
        pocket::PuzzleStore original(history, source);
        const auto puzzle = original.next()->puzzle;
        std::string moves;
        for (const auto& move : puzzle.moves) moves += move + " ";
        path = std::filesystem::path(source).parent_path() /
            ("selection-fixture-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sqlite3");
        pocket::Database db(path.string(), SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        std::string sql = "PRAGMA application_id=0x5043505A; PRAGMA user_version=4; BEGIN; "
            "CREATE TABLE picker_ratings(rating INTEGER PRIMARY KEY,puzzle_count INTEGER); "
            "CREATE TABLE picker_themes(theme TEXT PRIMARY KEY,bits BLOB); "
            "CREATE TABLE puzzles(puzzle_key INTEGER PRIMARY KEY,id TEXT UNIQUE,fen TEXT,moves TEXT,rating INTEGER,themes TEXT,random_order INTEGER,streak_band INTEGER DEFAULT -1); "
            "CREATE INDEX puzzles_rating ON puzzles(rating,puzzle_key); "
            "CREATE INDEX puzzles_random ON puzzles(random_order,puzzle_key); "
            "CREATE INDEX puzzles_streak_band ON puzzles(streak_band,random_order,puzzle_key); "
            "CREATE TABLE puzzle_themes(theme TEXT,rating INTEGER,puzzle_key INTEGER, "
            "PRIMARY KEY(theme,rating,puzzle_key)) WITHOUT ROWID; ";
        for (int i = 0; i < count; ++i) {
            const auto key = std::to_string(i + 1), rating = std::to_string(1400 + i);
            const std::string theme = i % 2 ? "other" : "short";
            sql += "INSERT INTO puzzles(puzzle_key,id,fen,moves,rating,themes,random_order) VALUES(" + key + ",'candidate-" + key + "','" + puzzle.fen + "','" + moves +
                "'," + rating + ",'" + theme + "'," + std::to_string((i+1)*10) + "); INSERT INTO puzzle_themes VALUES('" + theme + "'," + rating + "," + key + "); ";
        }
        db.exec(sql + "COMMIT");
        populateStreakBands(db);
    }
    ~SelectionCatalog() { std::error_code ignored; std::filesystem::remove(path, ignored); }
};

// Small synthetic fixtures may edit ratings and memberships after creation.
void populatePickerIndex(pocket::Database& db) {
    auto visit = [&](const char* sql, auto&& visitRow) {
        sqlite3_stmt* row = nullptr;
        check(sqlite3_prepare_v2(db.handle(), sql, -1, &row, nullptr) == SQLITE_OK, "Prepare fixture picker query");
        while (sqlite3_step(row) == SQLITE_ROW)
            visitRow(row);
        check(sqlite3_finalize(row) == SQLITE_OK, "Read fixture picker rows");
    };
    db.exec("DELETE FROM picker_ratings; DELETE FROM picker_themes; "
            "INSERT INTO picker_ratings SELECT rating,count(*) FROM puzzles GROUP BY rating");
    std::map<int64_t, size_t> positions;
    visit("SELECT puzzle_key FROM puzzles ORDER BY rating,puzzle_key", [&](sqlite3_stmt* row) {
        const auto position = positions.size();
        positions.emplace(sqlite3_column_int64(row, 0), position);
    });
    std::map<std::string, std::vector<unsigned char>> bitmaps;
    visit("SELECT theme,puzzle_key FROM puzzle_themes", [&](sqlite3_stmt* row) {
        auto& bitmap = bitmaps[reinterpret_cast<const char*>(sqlite3_column_text(row, 0))];
        bitmap.resize((positions.size() + 7) / 8);
        const auto position = positions.at(sqlite3_column_int64(row, 1));
        bitmap[position / 8] |= 1u << (position % 8);
    });
    sqlite3_stmt* insert = nullptr;
    check(sqlite3_prepare_v2(db.handle(), "INSERT INTO picker_themes VALUES(?,?)", -1, &insert, nullptr) == SQLITE_OK,
          "Prepare fixture bitmap insert");
    for (const auto& [theme, bits] : bitmaps) {
        sqlite3_bind_text(insert, 1, theme.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(insert, 2, bits.data(), int(bits.size()), SQLITE_TRANSIENT);
        check(sqlite3_step(insert) == SQLITE_DONE, "Insert fixture bitmap");
        sqlite3_reset(insert);
    }
    sqlite3_finalize(insert);
}

struct SelectionCounters { int randomCalls = 0, distanceCalls = 0, chosenSlot = 0; };
struct RandomPivot { int64_t value = 0; int calls = 0; };
void randomPivot(pocket::ProgressStore& history, RandomPivot& pivot) {
    check(sqlite3_create_function(history.handle(), "random", 0, SQLITE_UTF8, &pivot,
        [](sqlite3_context* context, int, sqlite3_value**) {
            auto& p = *static_cast<RandomPivot*>(sqlite3_user_data(context));
            ++p.calls;
            sqlite3_result_int64(context, p.value);
        }, nullptr, nullptr) == SQLITE_OK, "Control the single random pivot per draw");
}
void selectionFunctions(pocket::ProgressStore& history, SelectionCounters& counters) {
    // Control only SQLite's randomness, never the production selection logic.
    // Make each slot the minimum random sort key in turn: deterministic coverage
    // of every candidate, with no probabilistic/flaky diversity assertions.
    check(sqlite3_create_function(history.handle(), "random", 0, SQLITE_UTF8, &counters,
        [](sqlite3_context* context, int, sqlite3_value**) {
            auto& c = *static_cast<SelectionCounters*>(sqlite3_user_data(context));
            const int slot = c.randomCalls++;
            sqlite3_result_int(context, slot == c.chosenSlot ? -1 : slot + 1);
        }, nullptr, nullptr) == SQLITE_OK, "Override SQL random source for deterministic coverage");
    check(sqlite3_create_function(history.handle(), "abs", 1, SQLITE_UTF8, &counters,
        [](sqlite3_context* context, int, sqlite3_value** values) {
            auto& c = *static_cast<SelectionCounters*>(sqlite3_user_data(context));
            ++c.distanceCalls;
            sqlite3_result_double(context, std::abs(sqlite3_value_double(values[0])));
        }, nullptr, nullptr) == SQLITE_OK, "Count distance-sort work");
}

void checkPool(pocket::PuzzleStore& puzzles, SelectionCounters& counters, double target,
               std::vector<int> keys, std::optional<pocket::PuzzleCursor> after = {}) {
    std::sort(keys.begin(), keys.end(), [=](int a, int b) {
        const double da = std::abs(1399 + a - target), db = std::abs(1399 + b - target);
        if (da != db) return da < db;
        if (a != b) return a > b; // Distinct ratings: higher-rating distance ties first.
        return false;
    });
    if (keys.size() > 15) keys.resize(15);
    const std::set<int> expected(keys.begin(), keys.end());
    std::set<int> drawn;
    for (size_t slot = 0; slot < std::max(size_t(1), keys.size()); ++slot) {
        counters = {0, 0, int(slot)};
        const auto chosen = puzzles.select(after, target);
        if (expected.empty()) { check(!chosen, "Empty pool must return no puzzle"); continue; }
        check(chosen && expected.count(int(chosen->cursor.key)), "Draw must be among the 15 closest eligible puzzles");
        drawn.insert(int(chosen->cursor.key));
        check(counters.randomCalls == int(expected.size()), "SQL random sort must be bounded to actual pool size");
        check(counters.distanceCalls <= 30, "Distance sort must examine at most two 15-row indexed seeks");
    }
    check(drawn == expected, "Every candidate in the pool must be selectable");
}

void checkRating(const pocket::PlayerRating& actual, const pocket::PlayerRating& expected, const char* message) {
    check(actual.rating == expected.rating && actual.rd == expected.rd && actual.volatility == expected.volatility &&
          actual.calibrating == expected.calibrating, message);
}

void testRecentAttempts(const std::string& source) {
    SelectionCatalog fixture(source, 1);
    pocket::ProgressStore history(":memory:");
    pocket::PuzzleStore puzzles(history, fixture.path.string());
    check(history.recentAttempts().empty(), "Empty history has no recent attempts");
    const auto puzzle = puzzles.next()->puzzle;
    const auto expectedBoard = pocket::Session(puzzle).board;
    history.markSeen("seen-only");
    for (int i = 0; i < 105; ++i)
        history.recordRated("candidate-1", i % 2 == 0, 1400, 1, true, 1000000-i);
    history.recordRated("missing", false, 1500, 1, false, 1000000);
    check(sqlite3_exec(history.handle(), "UPDATE activity SET rated=NULL WHERE puzzle_id='missing'",
                       nullptr, nullptr, nullptr) == SQLITE_OK, "Fixture legacy unknown rating eligibility");
    const auto attempts = history.recentAttempts();
    check(attempts.size() == 100 && attempts.front().id == 106 && attempts.back().id == 7,
          "Recent attempts are bounded to 100 in reverse recording order despite clock rollback");
    check(attempts.front().puzzleId == "missing" && !attempts.front().puzzleRating && !attempts.front().rated &&
          !attempts.front().solved && attempts.front().date.size() == 10 && attempts.front().themes.empty() &&
          !attempts.front().startingBoard && attempts.front().setupMove.empty(),
          "Missing catalog IDs retain events with unknown rating and legacy rated status");
    check(attempts[1].puzzleId == "candidate-1" && attempts[1].puzzleRating == 1400 &&
          attempts[1].rated == false && attempts[1].solved && !attempts[2].solved && attempts[1].themes == "short",
          "Repeated visits retain individual outcomes, catalog rating and explicit unrated flag");
    check(attempts[1].setupMove == puzzle.moves.front(), "History caches the setup move for both green markers");
    check(attempts[1].startingBoard && attempts[1].startingBoard->getFen() == expectedBoard.getFen() &&
          attempts[1].startingBoard->sideToMove() != chess::Board(puzzle.fen).sideToMove(),
          "History caches the solver's initial board with setup applied exactly once");
    {
        pocket::Database writable(fixture.path.string(), SQLITE_OPEN_READWRITE);
        writable.exec("UPDATE puzzles SET fen='invalid' WHERE id='candidate-1'");
        check(!history.recentAttempts()[1].startingBoard, "Malformed FEN leaves a safe empty history preview");
        writable.exec("UPDATE puzzles SET fen='" + puzzle.fen + "',moves='a1a1 a1a1' WHERE id='candidate-1'");
        const auto invalid = history.recentAttempts()[1];
        check(!invalid.startingBoard && invalid.setupMove.empty(), "Illegal setup leaves an empty preview without markers");
        for (const bool whiteSolver : {true, false}) {
            const std::string fen = whiteSolver ? "k7/8/8/8/8/8/r7/4K3 b - - 0 1" :
                "4k3/R7/8/8/8/8/8/K7 w - - 0 1";
            const std::string line = whiteSolver ? "a2e2 e1d1" : "a7e7 e8d8";
            writable.exec("UPDATE puzzles SET fen='" + fen + "',moves='" + line + "' WHERE id='candidate-1'");
            const auto checked = history.recentAttempts()[1].startingBoard;
            check(checked && checked->inCheck() && checked->kingSq(checked->sideToMove()).index() ==
                  (whiteSolver ? 4 : 60), "Detail position identifies the checked king for either solver color");
        }
        std::string moves;
        for (const auto& move : puzzle.moves) moves += move + " ";
        writable.exec("UPDATE puzzles SET fen='" + puzzle.fen + "',moves='" + moves + "' WHERE id='candidate-1'");
    }
    check(sqlite3_exec(history.handle(), "DELETE FROM activity WHERE id>1", nullptr, nullptr, nullptr) == SQLITE_OK,
          "Trim fixture for rated first event");
    check(history.recentAttempts().front().rated == true, "Rated attempts preserve explicit eligibility");
    pocket::PuzzleAttempt link;
    link.puzzleId = "mGo73";
    check(link.lichessUrl() == "https://lichess.org/training/mGo73", "Lichess link preserves case");
    link.puzzleId = "00008";
    check(link.lichessUrl() == "https://lichess.org/training/00008", "Lichess link preserves leading zeros");
    link.puzzleId = "custom/id ?#";
    check(link.lichessUrl() == "https://lichess.org/training/custom%2Fid%20%3F%23", "Custom IDs stay in one URL path segment");
    sqlite3_stmt* plan = nullptr;
    check(sqlite3_prepare_v2(history.handle(), "EXPLAIN QUERY PLAN SELECT a.id,p.rating FROM activity a "
        "LEFT JOIN catalog.puzzles p ON p.id=a.puzzle_id ORDER BY a.id DESC LIMIT 100", -1, &plan, nullptr) == SQLITE_OK,
        "Prepare recent history plan");
    bool indexedJoin = false;
    while (sqlite3_step(plan) == SQLITE_ROW) {
        const std::string detail = reinterpret_cast<const char*>(sqlite3_column_text(plan, 3));
        check(detail.find("TEMP B-TREE") == std::string::npos, "Recent history needs no sorting");
        indexedJoin = indexedJoin || detail.find("SEARCH p USING") != std::string::npos;
    }
    sqlite3_finalize(plan);
    check(indexedJoin, "Recent history joins catalog by indexed ID");
}

void testPerformance(const std::string& source) {
    SelectionCatalog fixture(source, 16);
    {
        pocket::Database catalog(fixture.path.string(), SQLITE_OPEN_READWRITE);
        catalog.exec("UPDATE puzzles SET themes='fork pin short checkFirst',rating=1800; "
                     "UPDATE puzzles SET themes='mate mateIn2',rating=2000 WHERE puzzle_key=3;");
    }
    pocket::ProgressStore history(":memory:");
    pocket::PuzzleStore puzzles(history, fixture.path.string());
    const int64_t now = 10000000, day = 86400;
    check(history.performance(now).periods.empty(), "Empty history has no performance periods");
    history.recordRated("candidate-1", true, 1800, 1, true, now-100);
    history.recordRated("candidate-2", false, 1800, 1, true, now-day); // Strict boundary: two days.
    history.recordRated("candidate-2", true, 1800, 1, true, now-50); // Retry cannot rewrite failure.
    history.recordRated("candidate-3", true, 2000, 1, true, now-4*day);
    history.recordRated("candidate-4", true, 1800, 1, true, now-90*day); // Outside all windows.
    history.recordRated("candidate-5", true, 1800, 1, true, now+1); // Future excluded.
    history.recordRated("absent-from-pack", true, 1800, 1, true, now-100);
    history.recordRated("candidate-6", true, 1800, 1, false, now-100); // Theme-filtered.
    history.startStreak({"candidate-7"});
    history.recordStreakPuzzle("candidate-7", true, 1, true, pocket::StreakOutcome::Completed);
    // Move the streak into this deterministic test window; it must remain unrated.
    check(sqlite3_exec(history.handle(), "UPDATE activity SET attempted_at=9999900 WHERE puzzle_id='candidate-7'",
                       nullptr, nullptr, nullptr) == SQLITE_OK, "Set deterministic streak timestamp");
    sqlite3_stmt* plan = nullptr;
    check(sqlite3_prepare_v2(history.handle(), "EXPLAIN QUERY PLAN SELECT a.attempted_at,a.solved,p.rating,p.themes "
        "FROM activity a JOIN catalog.puzzles p ON p.id=a.puzzle_id "
        "WHERE a.rated=1 AND a.attempted_at>1 AND a.attempted_at<=10000000", -1, &plan, nullptr) == SQLITE_OK,
        "Prepare rated performance query plan");
    std::string details;
    while (sqlite3_step(plan) == SQLITE_ROW) details += reinterpret_cast<const char*>(sqlite3_column_text(plan, 3));
    sqlite3_finalize(plan);
    check(details.find("activity_rated_at") != std::string::npos && details.find("SCAN") == std::string::npos,
          "Performance uses bounded rated timestamp and catalog ID index seeks");
    const auto result = history.performance(now);
    check(result.periods.size() == 3 && result.periods[0].days == 1 && result.periods[1].days == 2 &&
          result.periods[2].days == 7, "Only shortest nonempty and puzzle-adding periods appear");
    check(result.periods[0].count == 1 && result.periods[1].count == 2 && result.periods[2].count == 3,
          "Only rated attempts, excluding theme filters, streaks, retries, missing IDs, future and expired events");
    check(result.periods[1].overall.count == 2 && result.periods[1].overall.solved == 1 &&
          result.periods[1].overall.performance() == 1800 && result.periods[2].overall.count == 3 &&
          result.periods[2].overall.solved == 2 && result.periods[2].overall.performance() == 2033,
          "Overall performance counts each eligible puzzle once, not once per theme");
    const auto& themes = result.periods[1].themes;
    check(themes.size() == 2 && themes[0].theme == "fork" && themes[1].theme == "pin",
          "Multi-tag puzzles contribute to each eligible theme, excluding length and hidden tags");
    check(themes[0].count == 2 && themes[0].solved == 1 && themes[0].performance() == 1800 &&
          result.periods[0].themes[0].performance() == 2300, "Performance combines difficulty and original solve rate");
    check(result.periods[2].themes[1].theme == "mate", "General mate theme remains eligible; mateInN does not");
    pocket::PerformancePeriod axes;
    for (int i = 0; i < 12; ++i) axes.themes.push_back({"theme" + std::to_string(i), i+1, 0, 1500});
    axes.selectAxes();
    check(axes.themes.size() == 9 && std::all_of(axes.themes.begin(), axes.themes.end(),
          [](const auto& theme) { return theme.count >= 4; }), "Graph selects nine most-played themes");
    {
        pocket::ProgressStore allHistory(":memory:");
        pocket::PuzzleStore allPuzzles(allHistory, fixture.path.string());
        for (size_t i = 0; i < pocket::performanceDays.size(); ++i)
            allHistory.recordRated("candidate-" + std::to_string(i+1), i % 2 == 0, 1800, 1, true,
                                   now - pocket::performanceDays[i]*day + 1);
        const auto all = allHistory.performance(now);
        check(all.periods.size() == pocket::performanceDays.size(), "All ten intervals can be offered");
        for (size_t i = 0; i < all.periods.size(); ++i)
            check(all.periods[i].days == pocket::performanceDays[i] && all.periods[i].count == static_cast<int>(i+1),
                  "Each rolling interval includes its additional puzzle");
    }
    {
        pocket::Database catalog(fixture.path.string(), SQLITE_OPEN_READWRITE);
        catalog.exec("UPDATE puzzles SET themes='short mateIn2' WHERE puzzle_key=8");
        pocket::ProgressStore ungraphed(":memory:");
        pocket::PuzzleStore ungraphedPuzzles(ungraphed, fixture.path.string());
        ungraphed.recordRated("candidate-8", true, 1800, 1, true, now-100);
        const auto summary = ungraphed.performance(now);
        check(summary.periods.size() == 1 && summary.periods[0].themes.empty() &&
              summary.periods[0].overall.count == 1 && summary.periods[0].overall.solved == 1 &&
              summary.periods[0].overall.performance() == 2300,
              "Overall stats include rated attempts even when all their graph themes are excluded");
    }
    check(pocket::ThemePerformance{"fork", 3, 1, 1800.9}.performance() == 1633,
          "Average rating truncation and fractional solve-rate rounding");
    for (const auto* tag : {"oneMove","short","long","veryLong","mateIn1","mateIn2","mateIn3","mateIn4","mateIn5",
                            "equality","advantage","crushing","master","masterVsMaster","checkFirst"})
        check(!pocket::performanceTheme(tag), "Lichess dashboard exclusion list");
}

void testRatingInactivity() {
    using pocket::PlayerRating;
    PlayerRating prior;
    prior.rd = 100; prior.calibrating = false;
    check(PlayerRating::activePeriod == 0.1 && PlayerRating::ratingPeriodSeconds == 86400,
          "Each puzzle adds 0.1 period and each elapsed day adds one period (ten puzzle allowances)");
    checkRating(prior.aged(0), prior, "Zero inactivity preserves the entire prior state");
    checkRating(prior.aged(-1), prior, "Negative inactivity is clamped to zero");
    double previousRD = prior.rd;
    for (int64_t seconds : {int64_t(1), int64_t(3600), int64_t(86400), int64_t(365 * 86400), PlayerRating::maxInactivitySeconds}) {
        const auto aged = prior.aged(seconds);
        check(aged.rd > previousRD && aged.rating == prior.rating && aged.volatility == prior.volatility &&
              !aged.calibrating, "Inactivity grows uncertainty monotonically without changing strength, volatility or calibration");
        const double expectedVariance = prior.rd * prior.rd + double(seconds) / PlayerRating::ratingPeriodSeconds *
            std::pow(PlayerRating::scale * prior.volatility, 2);
        check(std::abs(aged.rd * aged.rd - expectedVariance) < 1e-9, "Aging uses fractional rating periods");
        checkRating(prior.aged(seconds), aged, "Repeated aging queries use the same immutable baseline");
        previousRD = aged.rd;
    }
    checkRating(prior.aged(std::numeric_limits<int64_t>::max()), prior.aged(PlayerRating::maxInactivitySeconds),
                "Inactivity is capped at exactly three 365-day years");
    check(PlayerRating::maxInactivitySeconds == 94608000, "Three-year cap is a fixed duration in seconds");
    const auto low = std::numeric_limits<int64_t>::min(), high = std::numeric_limits<int64_t>::max();
    check(PlayerRating::inactivitySeconds(100, 100) == 0 && PlayerRating::inactivitySeconds(100, 99) == 0 &&
          PlayerRating::inactivitySeconds(100, 101) == 1 && PlayerRating::inactivitySeconds(low, high) == 94608000 &&
          PlayerRating::inactivitySeconds(high, low) == 0 && PlayerRating::inactivitySeconds(low, low + 1) == 1 &&
          PlayerRating::inactivitySeconds(high - 1, high) == 1,
          "Clock subtraction clamps rollback and extreme forward jumps without overflow");
    const int64_t gap = 365 * 86400;
    for (bool success : {false, true}) {
        const auto recent = prior.updated(1500, success), returning = prior.updated(1500, success, gap);
        check(std::abs(returning.rating - prior.rating) > std::abs(recent.rating - prior.rating),
              "Returning players receive larger positive and negative adjustments");
        checkRating(prior.updated(1500, success, 0), recent, "Zero elapsed time preserves normal per-attempt inflation");
        checkRating(returning, prior.aged(gap).updated(1500, success),
                    "Elapsed aging is applied once, before the unchanged active-period update and volatility solver");
        const double preVariance = std::pow(prior.aged(gap).rd / PlayerRating::scale, 2) +
            PlayerRating::activePeriod * returning.volatility * returning.volatility;
        const double expectedRD = PlayerRating::scale / std::sqrt(1 / preVariance + 0.25);
        check(std::abs(returning.rd - expectedRD) < 1e-10 && !returning.calibrating,
              "Result uncertainty includes exactly one inactivity allowance and a fractional active period");
        const auto capped = prior.updated(1500, success, high);
        check(std::isfinite(capped.rating) && std::isfinite(capped.rd) && std::isfinite(capped.volatility) && capped.rd > 0,
              "Extreme absence produces finite rating state");
    }
    PlayerRating established{2000, 34.2, 0.06, false};
    for (const auto& sample : {std::pair<int, double>{0, 3.364857}, {7, 5.498199},
                               {14, 7.605250}, {30, 12.325209}}) {
        const auto win = established.updated(2000, true, sample.first * int64_t(86400));
        const auto loss = established.updated(2000, false, sample.first * int64_t(86400));
        check(std::abs(win.rating - 2000 - sample.second) < 1e-6 &&
              std::abs(loss.rating - 2000 + sample.second) < 1e-6 && win.rd == loss.rd,
              "Established equal-rated results match fractional-period references after elapsed days");
    }
    // A highly unexpected failure exercises the positive volatility bracket.
    const auto upset = established.updated(1200, false);
    check(std::abs(upset.rating - 1993.274331682) < 1e-6 &&
          std::abs(upset.volatility - 0.060001309228) < 1e-10,
          "Unexpected failure keeps volatility in full-period units in the fractional solver");
    PlayerRating consistent{1500, 64.3, 0.06, false};
    int attempts = 0;
    for (const auto& sample : {std::pair<int, double>{0, 11.535159}, {40, 5.600152},
                               {100, 3.880093}, {200, 3.363899}}) {
        while (attempts < sample.first) {
            consistent = consistent.updated(consistent.rating, attempts % 2 == 0);
            ++attempts;
        }
        // Allow accumulated rounding from the production volatility solver's 1e-6 stopping tolerance.
        check(std::abs(consistent.updated(consistent.rating, true).rating - consistent.rating - sample.second) < 1e-4,
              "Consistent fifty-percent results build confidence toward smaller adjustments");
    }
    const auto uncertain = prior.aged(PlayerRating::maxInactivitySeconds);
    check(uncertain.rd > PlayerRating::calibrationEnd && !uncertain.updated(1500, true).calibrating,
          "Calibration never restarts after inactivity raises RD above its ending threshold");
}

void testRatingTimestamp() {
    using namespace pocket;
    ProgressStore history(":memory:");
    const int64_t day = calendarDay(2026, 10, 27), start = 1700000000, gap = 365 * 86400;
    check(setting(history.handle(), "SELECT last_rated_at IS NULL FROM player_state") == 1,
          "New rating has no invented inactivity baseline");
    history.recordRated("filtered-first", true, 1500, day, false, start - gap);
    check(setting(history.handle(), "SELECT last_rated_at IS NULL FROM player_state") == 1,
          "Unrated first result leaves the missing baseline untouched");
    const auto first = PlayerRating{}.updated(1500, false);
    history.recordRated("rated-failure", false, 1500, day, true, start);
    checkRating(history.playerRating(), first, "First rated update preserves existing initialization");
    check(setting(history.handle(), "SELECT last_rated_at FROM player_state") == start &&
          setting(history.handle(), "SELECT attempted_at FROM activity WHERE puzzle_id='rated-failure'") == start,
          "Rated failure and activity share the captured wall-clock timestamp");
    history.recordRated("rated-failure", true, 1500, day, true, start + gap / 2);
    history.recordRated("filtered", false, 1500, day, false, start + gap / 2);
    history.markSeen("shown-only");
    history.startStreak({"streak-unrated"});
    history.recordStreakPuzzle("streak-unrated", true, day, true, StreakOutcome::Completed);
    checkRating(history.playerRating(), first, "Retries, filters and Puzzle Streak leave rating uncertainty unchanged");
    check(setting(history.handle(), "SELECT last_rated_at FROM player_state") == start,
          "Unrated events and presentation do not reset the inactivity clock");
    for (int i = 0; i < 3; ++i) checkRating(history.playerRating(), first, "Rating reads do not consume or accumulate aging");
    history.recordRated("return", true, 1500, day, true, start + gap);
    const auto returning = first.updated(1500, true, gap);
    checkRating(history.playerRating(), returning, "Next rated result consumes the full gap since the last rated result");
    const auto rollback = returning.updated(1500, false);
    history.recordRated("rollback-clock", false, 1500, day, true, start);
    checkRating(history.playerRating(), rollback, "Clock rollback adds no inactivity but retains the normal rated update");
    check(setting(history.handle(), "SELECT last_rated_at FROM player_state") == start,
          "Successful rollback-clock update rebases to the current timestamp");
    history.recordRated("forward-clock", true, 1500, day, true, start + 2 * PlayerRating::maxInactivitySeconds);
    const auto forward = rollback.updated(1500, true, PlayerRating::maxInactivitySeconds);
    checkRating(history.playerRating(), forward, "Excessive forward gap is clamped to three years");
    history.recordRated("same-clock", false, 1500, day, true, start + 2 * PlayerRating::maxInactivitySeconds);
    const auto sameClock = forward.updated(1500, false);
    checkRating(history.playerRating(), sameClock, "Capped forward interval is not applied again on the next result");
    check(sqlite3_exec(history.handle(), "CREATE TRIGGER fail_rating_activity BEFORE INSERT ON activity "
        "BEGIN SELECT RAISE(ABORT,'activity failure'); END", nullptr, nullptr, nullptr) == SQLITE_OK,
        "Install post-rating transaction failure");
    bool failed = false;
    try { history.recordRated("failed-save", true, 1500, day, true, start); }
    catch (const std::runtime_error&) { failed = true; }
    check(failed && setting(history.handle(), "SELECT last_rated_at FROM player_state") == start + 2 * PlayerRating::maxInactivitySeconds &&
          setting(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='failed-save'") == 0,
          "Failed save rolls back rating timestamp and attempt together");
    checkRating(history.playerRating(), sameClock, "Failed save rolls back rating, RD, volatility and calibration");
}

void testPickerStatistics(const std::string& source) {
    using namespace pocket;
    SelectionCatalog fixture(source, 1200);
    {
        Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
        edit.exec("UPDATE puzzles SET rating=1502 WHERE puzzle_key=104; "
                  "UPDATE puzzle_themes SET rating=1502 WHERE puzzle_key=104; "
                  "INSERT INTO puzzle_themes SELECT 'rare',rating,puzzle_key FROM puzzles "
                  "WHERE puzzle_key IN (101,103,901); "
                  "INSERT INTO puzzle_themes SELECT 'another',rating,puzzle_key FROM puzzles "
                  "WHERE puzzle_key IN (102,103,104); "
                  "INSERT INTO puzzle_themes SELECT 'also',rating,puzzle_key FROM puzzles "
                  "WHERE puzzle_key IN (101,104,1001)");
        populatePickerIndex(edit);
    }
    ProgressStore history(":memory:");
    history.recordRated("candidate-101", false, 1500, 1, false);
    history.recordRated("candidate-101", true, 1500, 1, false);
    history.recordRated("candidate-102", true, 1501, 1, false);
    history.recordRated("missing-from-catalog", true, 1500, 1, false);
    history.markSeen("candidate-103");
    PuzzleStore puzzles(history, fixture.path.string());
    auto measuredStats = [&](double rating, int budget, const char* message) {
        int steps = 0;
        sqlite3_progress_handler(history.handle(), 1, [](void* value) -> int {
            ++*static_cast<int*>(value);
            return 0;
        }, &steps);
        const auto counts = puzzles.statistics(rating);
        sqlite3_progress_handler(history.handle(), 0, nullptr, nullptr);
        check(steps < budget, message);
        return counts;
    };
    (void)puzzles.statistics(); // Load rating offsets before measuring repeated picker work.
    auto counts = measuredStats(1500, 1000, "Unfiltered statistics reuse rating offsets without a catalog scan");
    check(counts.total == 1200 && counts.themeSelected == 1200 && counts.ratingSelected == 1200 &&
              counts.attempted == 2 && counts.availableNearby == 99,
          "Picker counts attempts once, excludes missing IDs and leaves seen-only puzzles available");
    puzzles.setThemes({"rare"});
    puzzles.setRatingRange(1450, 1550);
    counts = measuredStats(1500, 1000, "Singleton theme counts seek matching index entries, not every rating row");
    check(counts.total == 2 && counts.themeSelected == 3 && counts.ratingSelected == 101 && counts.attempted == 1 &&
              counts.availableNearby == 1,
          "Singleton theme counts respect both filter dimensions and nearby attempts");
    check(puzzles.statistics(1552.5).availableNearby == 0 && puzzles.statistics(3000).availableNearby == 0,
          "Nearby counts preserve fractional bounds and handle a nonoverlapping rating range");

    puzzles.setThemes({"rare", "another", "also"});
    counts = measuredStats(1500, 1000, "Multi-theme counts use the bitmap union instead of scanning the catalog");
    check(counts.total == 4 && counts.themeSelected == 6 && counts.ratingSelected == 101 &&
              counts.attempted == 2 && counts.availableNearby == 2,
          "Bitmap union counts overlaps once and distinguishes puzzles with the same rating");
    puzzles.setThemes({"rare", "another"});
    counts = puzzles.statistics(1500);
    check(counts.total == 4 && counts.themeSelected == 5 && counts.attempted == 2 && counts.availableNearby == 2,
          "Removing a theme preserves overlapping bits in the remaining themes");
    puzzles.setThemes({"rare", "another", "unknown"});
    counts = puzzles.statistics(1500);
    check(counts.total == 4 && counts.themeSelected == 5 && counts.availableNearby == 2,
          "Unknown themes do not change a union");

    std::vector<std::string> statements;
    sqlite3_trace_v2(history.handle(), SQLITE_TRACE_STMT, [](unsigned, void* context, void* statement, void*) -> int {
        static_cast<std::vector<std::string>*>(context)->emplace_back(sqlite3_sql(static_cast<sqlite3_stmt*>(statement)));
        return 0;
    }, &statements);
    puzzles.setRatingRange(1500, 1500);
    counts = puzzles.statistics();
    check(statements.size() == 1 && statements[0].find("main.progress") != std::string::npos &&
              counts.total == 1 && counts.attempted == 1 && counts.themeSelected == 5 && counts.ratingSelected == 1 &&
              counts.availableNearby == 0,
          "Rating edits reuse the loaded union and query only attempts, not nearby");
    statements.clear();
    puzzles.setRatingRange(1450, 1550);
    check(puzzles.availableNearby(1500) == 2 && statements.size() == 1,
          "Returning to the overview gets just the nearby count");
    sqlite3_trace_v2(history.handle(), 0, nullptr, nullptr);

    puzzles.setThemes({"short", "other"});
    puzzles.setRatingRange(1407, 1481);
    counts = puzzles.statistics();
    check(counts.total == 75 && counts.themeSelected == 1200 && counts.ratingSelected == 75,
          "Rating slices count across partial bytes and full words");

    ProgressStore seenHistory(":memory:");
    PuzzleFilter seenFilter;
    seenFilter.seen = SeenFilter::Seen;
    seenFilter.themes = {"rare"};
    PuzzleStore seen(seenHistory, fixture.path.string(), seenFilter);
    check(seen.statistics(1500).total == 0, "Seen counts do not use unconditional bitmap totals");
    seenHistory.markSeen("candidate-103");
    const auto seenCounts = seen.statistics(1500);
    check(seenCounts.total == 1 && seenCounts.themeSelected == 1 && seenCounts.ratingSelected == 1 &&
              seenCounts.attempted == 0 && seenCounts.availableNearby == 1,
          "Seen picker counts reflect live progress even with an unchanged filter");
}

void testPickerIndexDamage(const std::string& source) {
    using namespace pocket;
    for (const auto& [sql, validateOnly] : {
         std::pair{"DELETE FROM picker_themes WHERE theme='short'", false},
         std::pair{"UPDATE picker_themes SET bits=X'0100' WHERE theme='short'", false},
         std::pair{"UPDATE picker_themes SET bits=X'81' WHERE theme='short'", false},
         std::pair{"UPDATE picker_themes SET bits=X'03' WHERE theme='short'", true}}) {
        SelectionCatalog fixture(source, 3);
        {
            Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
            populatePickerIndex(edit);
            edit.exec(sql);
        }
        ProgressStore history(":memory:");
        PuzzleStore puzzles(history, fixture.path.string());
        puzzles.setThemes({"short"});
        bool failed = false;
        try {
            if (validateOnly)
                puzzles.validateAll();
            else
                puzzles.statistics();
        } catch (const std::runtime_error&) { failed = true; }
        check(failed, "Malformed required bitmap is fatal; offline validation also checks exact membership");
    }
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("Usage: test-database CATALOG");
        testPerformance(argv[1]);
        testRecentAttempts(argv[1]);
        testRatingInactivity();
        testRatingTimestamp();
        testPickerStatistics(argv[1]);
        testPickerIndexDamage(argv[1]);
        {
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, argv[1]);
            int shuffleScans = 0;
            sqlite3_trace_v2(history.handle(), SQLITE_TRACE_STMT,
                [](unsigned, void* context, void* statement, void*) -> int {
                    const std::string query = sqlite3_sql(static_cast<sqlite3_stmt*>(statement));
                    if (query.find("INDEXED BY puzzles_random") != std::string::npos) ++*static_cast<int*>(context);
                    return 0;
                }, &shuffleScans);
            const auto ladder = puzzles.selectStreak();
            sqlite3_trace_v2(history.handle(), 0, nullptr, nullptr);
            check(shuffleScans == 0, "A short first band never uses the global shuffle index");
            check(ladder.size() == 2 && ladder[0].cursor.rating >= 1000 && ladder[1].cursor.rating < 1100 &&
                  ladder[0].cursor.rating <= ladder[1].cursor.rating,
                  "Small catalogs keep the stocked rating-ordered prefix and stop at the first shortage");
        }
        {
            SelectionCatalog fixture(argv[1], 300);
            pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
            edit.exec("DELETE FROM puzzle_themes; UPDATE puzzles SET rating=CASE WHEN puzzle_key<=2 THEN 1000 ELSE 2500 END");
            populateStreakBands(edit);
            populatePickerIndex(edit);
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            int steps = 0;
            sqlite3_progress_handler(history.handle(), 1, [](void* value) -> int { ++*static_cast<int*>(value); return 0; }, &steps);
            const auto ladder = puzzles.selectStreak();
            sqlite3_progress_handler(history.handle(), 0, nullptr, nullptr);
            check(ladder.size() == 2 && steps < 1000,
                  "Unreachable later bands do not make a narrow catalog scan all 300 rows");
            int queries = 0;
            sqlite3_trace_v2(history.handle(), SQLITE_TRACE_STMT,
                [](unsigned, void* value, void*, void*) -> int { ++*static_cast<int*>(value); return 0; }, &queries);
            const auto counts = puzzles.statistics(1000);
            sqlite3_trace_v2(history.handle(), 0, nullptr, nullptr);
            check(queries == 3 && counts.total == 300 && counts.themeSelected == 300 && counts.ratingSelected == 300 &&
                  counts.availableNearby == 2, "Unfiltered statistics reuse identical picker counts");
        }
        {
            SelectionCatalog fixture(argv[1], 6);
            pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
            edit.exec("BEGIN; DELETE FROM puzzle_themes; "
                "UPDATE puzzles SET rating=CASE puzzle_key WHEN 1 THEN 1000 WHEN 2 THEN 1001 WHEN 3 THEN 1002 "
                "WHEN 4 THEN 1003 WHEN 5 THEN 1100 ELSE 1270 END, themes=CASE WHEN puzzle_key=1 THEN 'equality' ELSE 'short' END; "
                "INSERT INTO puzzle_themes SELECT themes,rating,puzzle_key FROM puzzles; COMMIT");
            populateStreakBands(edit);
            pocket::ProgressStore history(":memory:");
            RandomPivot pivot{0};
            randomPivot(history, pivot);
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            const auto ladder = puzzles.selectStreak();
            check(ladder.size() == 4 && ladder[0].puzzle.id == "candidate-1" &&
                  ladder.back().cursor.rating == 1100 && pivot.calls == 1,
                   "Puzzle Streak includes equality and stops after taking an understocked started band");
        }
        {
            SelectionCatalog fixture(argv[1], 6);
            pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
            edit.exec("DELETE FROM puzzle_themes; UPDATE puzzles SET rating=CASE WHEN puzzle_key=1 THEN 1000 ELSE 1100 END; "
                      "UPDATE puzzles SET fen='invalid' WHERE puzzle_key=1");
            populateStreakBands(edit);
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            const auto ladder = puzzles.selectStreak();
            check(ladder.size() == 4 && std::all_of(ladder.begin(), ladder.end(),
                  [](const auto& candidate) { return candidate.cursor.rating == 1100; }),
                  "An invalid-only leading band is skipped, and the first started empty band stops the prefix");
        }
        {
            SelectionCatalog fixture(argv[1], 149);
            pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
            edit.exec("DELETE FROM puzzle_themes");
            const std::pair<int,int> bands[]{{1000,3},{1100,4},{1270,5},{1410,6},{1550,7},{1690,8},
                {1830,10},{2000,13},{2100,15},{2200,17},{2350,19},{2500,21},{2650,21}};
            int first = 1;
            for (const auto& band : bands) {
                edit.exec("UPDATE puzzles SET rating=" + std::to_string(band.first) + " WHERE puzzle_key BETWEEN " +
                          std::to_string(first) + " AND " + std::to_string(first+band.second-1));
                first += band.second;
            }
            populateStreakBands(edit);
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            const auto ladder = puzzles.selectStreak();
            std::set<std::string> ids;
            for (const auto& candidate : ladder) ids.insert(candidate.puzzle.id);
            check(ladder.size() == 149 && ids.size() == 149 && std::is_sorted(ladder.begin(), ladder.end(),
                  [](const auto& a, const auto& b) { return a.cursor.rating < b.cursor.rating; }),
                  "A fully stocked ladder still includes all 149 distinct puzzles in nondecreasing rating order");
        }
        {
            // Thousands of entries in an already-full easy band must not be
            // traversed to reach the sparse harder bands at the end of shuffle.
            SelectionCatalog fixture(argv[1], 4000);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("DELETE FROM puzzle_themes; UPDATE puzzles SET rating=1000");
                int first = 4000 - (149 - 3) + 1;
                for (size_t band = 1; band < std::size(pocket::streakBands); ++band) {
                    const auto& b = pocket::streakBands[band];
                    edit.exec("UPDATE puzzles SET rating=" + std::to_string(b.low) + " WHERE puzzle_key BETWEEN " +
                              std::to_string(first) + " AND " + std::to_string(first + int(b.count) - 1));
                    first += int(b.count);
                }
                populateStreakBands(edit);
            }
            pocket::ProgressStore history(":memory:");
            RandomPivot pivot;
            randomPivot(history, pivot);
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            for (bool tied : {false, true}) {
                if (tied) {
                    pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                    edit.exec("UPDATE puzzles SET random_order=10");
                }
                for (int64_t value : {int64_t(0), int64_t(10), int64_t(15), int64_t(39990), std::numeric_limits<int64_t>::max()}) {
                    pivot.value = value; pivot.calls = 0;
                    struct Work { int rows = 0, queries = 0, steps = 0, sorts = 0; bool otherIndex = false; } work;
                    sqlite3_trace_v2(history.handle(), SQLITE_TRACE_STMT | SQLITE_TRACE_ROW | SQLITE_TRACE_PROFILE,
                        [](unsigned event, void* state, void* query, void*) -> int {
                            auto& w = *static_cast<Work*>(state);
                            auto* stmt = static_cast<sqlite3_stmt*>(query);
                            const std::string sql = sqlite3_sql(stmt);
                            if (event == SQLITE_TRACE_PROFILE) {
                                w.steps += sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_VM_STEP, 0);
                                w.sorts += sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_SORT, 0);
                            } else if (sql.find("FROM catalog.puzzles") != std::string::npos) {
                                if (sql.find("INDEXED BY puzzles_streak_band") == std::string::npos) w.otherIndex = true;
                                if (event == SQLITE_TRACE_ROW) ++w.rows;
                                else ++w.queries;
                            }
                            return 0;
                        }, &work);
                    const auto ladder = puzzles.selectStreak();
                    sqlite3_trace_v2(history.handle(), 0, nullptr, nullptr);
                    check(ladder.size() == 149 && work.rows == 149 && !work.otherIndex &&
                          work.queries >= 13 && work.queries <= 26 && work.steps < 10000 && work.sorts == 0 && pivot.calls == 1,
                          "Band seeks read only retained candidates, wrap once, and never scan full bands or sort the catalog");
                    const int firstKey = !tied && value == 15 ? 2 : !tied && value == 10 ? 2 : 1;
                    check(ladder[0].cursor.key == firstKey && ladder[1].cursor.key == firstKey + 1 &&
                          ladder[2].cursor.key == firstKey + 2,
                          "Strict pivot and key tie ordering are preserved within each band");
                }
            }
        }
        {
            SelectionCatalog fixture(argv[1], 9);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET rating=CASE WHEN puzzle_key<=5 THEN 1000 ELSE 1100 END; "
                          "UPDATE puzzles SET fen='invalid' WHERE puzzle_key IN (1,4)");
                populateStreakBands(edit);
            }
            pocket::ProgressStore history(":memory:");
            RandomPivot pivot;
            randomPivot(history, pivot);
            pocket::PuzzleStore puzzles(history, fixture.path.string());
            for (int64_t value : {0, 35, 60}) {
                pivot.value = value;
                const auto ladder = puzzles.selectStreak();
                check(ladder.size() == 7 && puzzles.skippedLastSelection() == 2,
                      "Invalid band entries are skipped once, including after wrapping, without borrowing later ratings");
                std::set<int64_t> keys;
                for (const auto& entry : ladder) keys.insert(entry.cursor.key);
                check(keys == std::set<int64_t>{2,3,5,6,7,8,9}, "Band selection retains every reachable valid puzzle exactly once");
            }
        }
        {
            SelectionCatalog fixture(argv[1], 40);
            pocket::ProgressStore history(":memory:");
            auto filter = pocket::AppOptions().filter;
            pocket::PuzzleStore puzzles(history, fixture.path.string(), filter);
            SelectionCounters counters;
            selectionFunctions(history, counters);
            RandomPivot pivot;
            randomPivot(history, pivot);
            bool randomIndex = false;
            for (const auto& detail : puzzles.queryPlan({}, pocket::SelectionMode::Random))
            {
                check(detail.find("TEMP B-TREE") == std::string::npos && detail.find("SCAN p") == std::string::npos,
                      "Random seeks by indexed shuffle key without sorting the catalog");
                randomIndex = randomIndex || detail.find("puzzles_random") != std::string::npos;
            }
            check(randomIndex, "Random must use the shuffle index");
            for (int slot = 0; slot < 40; ++slot) {
                pivot = {slot*10, 0};
                const auto chosen = puzzles.select({}, -10000, pocket::SelectionMode::Random);
                check(chosen && chosen->cursor.key == slot + 1, "Random can select every rating, not just nearest 15");
                check(pivot.calls == 1 && counters.distanceCalls == 0,
                      "Random draws one pivot, with no per-row randomness or rating-distance work");
            }
            for (int64_t start : {int64_t(400), INT64_MAX, int64_t(-1)}) {
                pivot = {start, 0};
                check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 1 && pivot.calls == 1,
                      "Random wraps after the maximum stored value or maximum pivot");
            }
            history.recordRated("candidate-1", false, 1500);
            history.markSeen("candidate-2");
            pivot = {0, 0};
            const auto chosen = puzzles.select(pocket::PuzzleCursor{2,1401,"candidate-2"}, 1500, pocket::SelectionMode::Random);
            check(chosen && chosen->cursor.key == 3 && pivot.calls == 1,
                  "Random excludes attempts and current puzzle, but not merely seen puzzles");
            check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 2,
                  "Random keeps seen-only puzzles eligible");
        }
        {
            SelectionCatalog fixture(argv[1], 600);
            pocket::ProgressStore history(":memory:");
            auto filter = pocket::AppOptions().filter;
            filter.minimum = 1500; filter.maximum = 1950;
            filter.themes = {"short"}; filter.seen = pocket::SeenFilter::Seen;
            pocket::PuzzleStore puzzles(history, fixture.path.string(), filter);
            history.markSeen("candidate-101"); history.markSeen("candidate-551");
            RandomPivot pivot{1010, 0};
            randomPivot(history, pivot);
            const auto chosen = puzzles.select({}, 0, pocket::SelectionMode::Random);
            check(chosen && chosen->cursor.key == 551 && pivot.calls == 1,
                  "Random honors rating, theme and seen filters");
            pivot = {6000, 0};
            check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 101,
                  "Random wrap honors the same filters");
            history.recordRated("candidate-101", false, 1500); history.recordRated("candidate-551", true, 1500);
            check(!puzzles.select({}, 0, pocket::SelectionMode::Random), "Random exhausted pool is empty");
        }
        {
            SelectionCatalog fixture(argv[1], 600);
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            RandomPivot pivot{5990, 0};
            randomPivot(history, pivot);
            int steps = 0;
            sqlite3_progress_handler(history.handle(), 1, [](void* state) {
                ++*static_cast<int*>(state); return 0;
            }, &steps);
            check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 600 && pivot.calls == 1 && steps < 1000,
                  "Random seeks near the end without evaluating the preceding catalog rows");
            sqlite3_progress_handler(history.handle(), 0, nullptr, nullptr);
        }
        {
            SelectionCatalog fixture(argv[1], 4);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET fen='invalid' WHERE puzzle_key=1; DELETE FROM puzzles WHERE puzzle_key=2; "
                          "UPDATE puzzles SET puzzle_key=1000000 WHERE puzzle_key=4");
            }
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            RandomPivot pivot;
            randomPivot(history, pivot);
            const auto chosen = puzzles.select({}, 0, pocket::SelectionMode::Random);
            check(chosen && chosen->cursor.key == 3 && puzzles.skippedLastSelection() == 1 && pivot.calls == 1,
                  "Random skips invalid content with keyset advancement");
            pivot = {35, 0};
            check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 1000000,
                  "Random shuffle seeks are independent of insertion-key gaps");
            pivot = {40, 0};
            check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 3 && puzzles.skippedLastSelection() == 1,
                  "Random skips invalid content after wrapping");
        }
        {
            SelectionCatalog fixture(argv[1], 3);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET random_order=10; UPDATE puzzles SET fen='invalid' WHERE puzzle_key<3");
            }
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            RandomPivot pivot{9, 0};
            randomPivot(history, pivot);
            for (int64_t start : {int64_t(9), int64_t(10), int64_t(11)}) {
                pivot = {start, 0};
                check(puzzles.select({}, 0, pocket::SelectionMode::Random)->cursor.key == 3 &&
                      puzzles.skippedLastSelection() == 2 && pivot.calls == 1,
                      "Tied shuffle values advance by puzzle key on either side of the wrap");
            }
            check(!puzzles.select(pocket::PuzzleCursor{3,1402,"candidate-3"}, 0, pocket::SelectionMode::Random) &&
                  puzzles.skippedLastSelection() == 2, "All invalid candidates terminate without revisiting rows");
        }
        {
            SelectionCatalog fixture(argv[1], 0);
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            check(!puzzles.select({}, 0, pocket::SelectionMode::Random), "Random empty catalog terminates");
        }
        for (const std::string damage : {"PRAGMA user_version=1", "PRAGMA user_version=2", "PRAGMA user_version=3",
                                         "DROP INDEX puzzles_random", "DROP INDEX puzzles_streak_band",
                                         "DROP TABLE picker_themes", "UPDATE puzzles SET random_order=1.5",
                                         "UPDATE puzzles SET streak_band=0"}) {
            SelectionCatalog fixture(argv[1], 1);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec(damage);
            }
            pocket::ProgressStore history(":memory:");
            bool failed = false;
            try {
                pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
                RandomPivot pivot;
                randomPivot(history, pivot);
                puzzles.select({}, 0, pocket::SelectionMode::Random);
                puzzles.validateAll();
            } catch (const std::runtime_error&) { failed = true; }
            check(failed, "Old schemas, missing selection indexes and malformed shuffle keys/bands remain fatal");
        }
        {
            const auto path = std::filesystem::path(argv[1]).parent_path() /
                ("activity-history-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sqlite3");
            const auto day = pocket::calendarDay(2026, 10, 27);
            double savedRating;
            {
                pocket::ProgressStore history(path.string());
                check(setting(history.handle(), "PRAGMA user_version") == 15 &&
                       setting(history.handle(), "SELECT count(*) FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%'") == 7 &&
                       setting(history.handle(), "SELECT last_rated_at IS NULL FROM player_state") == 1 &&
                       setting(history.handle(), "SELECT count(*) FROM activity") == 0,
                      "New history creates all seven current tables with empty activity and no rating timestamp");
                history.recordRated("loss", false, 1500, day);
                check(setting(history.handle(), "SELECT count(*) FROM activity WHERE puzzle_id='loss' AND solved=0 "
                      "AND attempted_at>0 AND first_attempt=1 AND player_rating=(SELECT rating FROM player_state)") == 1,
                      "Failed attempt stores exact post-update rating");
                history.recordRated("loss", true, 1500, day+1);
                check(setting(history.handle(), "SELECT count(*) FROM activity WHERE player_rating=(SELECT rating FROM player_state)") == 2 &&
                      setting(history.handle(), "SELECT first_attempt FROM activity WHERE puzzle_id='loss' AND solved=1") == 0,
                      "Unrated retry records unchanged rating as another event");
                check(setting(history.handle(), "SELECT max(local_day)-min(local_day) FROM activity") == 1,
                      "Activity records supplied local calendar date");
                history.recordRated("win", true, 1500, day+1);
                check(setting(history.handle(), "SELECT count(*) FROM activity WHERE puzzle_id='win' AND solved=1 "
                      "AND first_attempt=1 AND player_rating=(SELECT rating FROM player_state)") == 1, "Success stores post-update rating");
                savedRating = history.playerRating().rating;
                const auto streak = history.hotStreak();
                { pocket::Database writer(path.string(), SQLITE_OPEN_READWRITE);
                  writer.exec("CREATE TRIGGER fail_activity BEFORE INSERT ON activity "
                      "BEGIN SELECT RAISE(ABORT,'activity write failed'); END"); }
                bool failed = false;
                try { history.recordRated("atomic", true, 1500, day+2); } catch (const std::runtime_error&) { failed = true; }
                check(failed && history.playerRating().rating == savedRating && history.hotStreak().lastSolvedDay == streak.lastSolvedDay &&
                      setting(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='atomic'") == 0 &&
                      setting(history.handle(), "SELECT count(*) FROM activity") == 3,
                      "Activity failure rolls back rating, attempt, and streak");
            }
            {
                pocket::ProgressStore history(path.string());
                check(setting(history.handle(), "SELECT count(*) FROM activity") == 3 && history.playerRating().rating == savedRating,
                       "Activity and resulting rating survive reopen");
                const auto calendar = history.activity(day+1);
                check(calendar.days.back().count == 2 && calendar.days.back().solved == 2 &&
                      calendar.days.back().maximumRating == savedRating,
                      "Calendar counts and rating range survive reopen");
            }
            std::filesystem::remove(path);
            std::filesystem::remove(path.string()+"-journal");
        }
        {
            using namespace pocket;
            ProgressStore history(":memory:");
            const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            history.recordRated("recent-failure", false, 1500, localDay(), false);
            history.recordRated("old-failure", false, 1500, localDay(), false);
            sqlite3_exec(history.handle(), ("UPDATE activity SET attempted_at=" + std::to_string(now-40*86400) +
                " WHERE puzzle_id='old-failure'").c_str(), nullptr, nullptr, nullptr);
            const auto recent = history.failedPuzzles(ReviewHorizon::Week, now);
            const auto all = history.failedPuzzles(ReviewHorizon::All, now);
            check(std::find(recent.begin(), recent.end(), "recent-failure") != recent.end() &&
                  std::find(recent.begin(), recent.end(), "old-failure") == recent.end() &&
                  std::find(all.begin(), all.end(), "old-failure") != all.end(),
                  "Review horizons use rolling failure timestamps and All includes older failures");
        }
        {
            using namespace pocket;
            check(calendarDay(2024, 3, 1) - calendarDay(2024, 2, 28) == 2, "Leap day ordinal");
            check(calendarDay(2025, 3, 1) - calendarDay(2025, 2, 28) == 1, "Non-leap ordinal");
            check(calendarDay(2027, 1, 1) - calendarDay(2026, 12, 31) == 1, "Year boundary ordinal");
            const auto today = calendarDay(2026, 10, 26);
            ProgressStore history(":memory:");
            struct StreakSql { int reads = 0, writes = 0; } queries;
            check(sqlite3_trace_v2(history.handle(), SQLITE_TRACE_STMT,
                [](unsigned, void* state, void*, void* statement) {
                    auto& counts = *static_cast<StreakSql*>(state);
                    const std::string sql = static_cast<const char*>(statement);
                    // Trigger substeps start with '--', not SELECT/UPDATE.
                    if (sql.find("SELECT") == 0 && sql.find("last_solved_day") != std::string::npos) ++counts.reads;
                    if (sql.find("UPDATE player_state SET last_solved_day") == 0) ++counts.writes;
                    return 0;
                }, &queries) == SQLITE_OK, "Trace streak SQL after initial cached read");
            history.recordRated("one", true, 1500, today);
            check(queries.reads == 0 && queries.writes == 1, "First daily success writes streak without rereading it");
            check(history.hotStreak().current(today) == 1 && history.hotStreak().current(today + 1) == 1 &&
                  history.hotStreak().current(today + 2) == 0, "Today and yesterday grace period");
            // If the first solve has already been saved today, there must be no
            // further streak UPDATE at all (not merely a no-op update).
            sqlite3_exec(history.handle(), "CREATE TRIGGER no_streak_write BEFORE UPDATE OF last_solved_day,length ON player_state "
                "BEGIN SELECT RAISE(ABORT,'unexpected streak write'); END", nullptr, nullptr, nullptr);
            history.recordRated("two", true, 1500, today);
            history.recordRated("failure", false, 1500, today + 1);
            check(queries.reads == 0 && queries.writes == 1, "Same-day successes and failures add no streak SQL");
            check(history.hotStreak().length == 1, "Same-day success and failure do not write streak");
            const auto rating = history.playerRating().rating;
            bool failed = false;
            try { history.recordRated("rollback-streak", true, 1500, today + 1); }
            catch (const std::runtime_error&) { failed = true; }
            check(failed && history.hotStreak().lastSolvedDay == today && history.playerRating().rating == rating &&
                  setting(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='rollback-streak'") == 0,
                  "Streak, rating, attempt, and cache must roll back together");
            history.recordRated("one", true, 1500, today + 1);
            history.recordRated("failure", true, 1500, today + 1);
            check(history.hotStreak().length == 1 && history.hotStreak().lastSolvedDay == today &&
                  history.playerRating().rating == rating && queries.writes == 2,
                  "Previously solved or failed puzzles never extend streak or update rating, even on a new day");
            sqlite3_exec(history.handle(), "DROP TRIGGER no_streak_write", nullptr, nullptr, nullptr);
            history.markSeen("fresh-seen");
            history.recordRated("fresh-seen", true, 1500, today + 1);
            check(history.hotStreak().length == 2 && history.hotStreak().lastSolvedDay == today + 1,
                  "Seen but unattempted first-ever clean success extends streak");
            history.recordRated("three", true, 1500, today + 3);
            check(history.hotStreak().length == 1, "Missed day resets streak on next success");
            check(history.hotStreak().current(today) == 0, "Future dates do not display an active streak");
            check(queries.reads == 0 && queries.writes == 4,
                  "Only new-day successes issue streak writes, including the rolled-back attempt");
            sqlite3_trace_v2(history.handle(), 0, nullptr, nullptr);
        }
        {
            SelectionCatalog fixture(argv[1], 1000);
            SelectionCounters counters;
            pocket::ProgressStore history(":memory:");
            selectionFunctions(history, counters);
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            std::vector<int> keys;
            for (int key = 1; key <= 1000; ++key) keys.push_back(key);
            pocket::PlayerRating rating; rating.rating = 1900;
            auto difficulty = pocket::Difficulty::VeryHard;
            for (int mode = 0; mode < 5; ++mode) {
                checkPool(puzzles, counters, rating.targetRating(difficulty), keys);
                difficulty = pocket::nextDifficulty(difficulty);
            }
        }
        {
            // Dense rating groups far from the target expose scans hidden by
            // EXPLAIN QUERY PLAN's otherwise reassuring rating-index SEARCH.
            SelectionCatalog fixture(argv[1], 4000);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET rating=CASE WHEN puzzle_key<=1000 THEN 500 "
                          "WHEN puzzle_key<=2000 THEN 1500 WHEN puzzle_key<=3000 THEN 2500 ELSE 3500 END; "
                          "UPDATE puzzle_themes SET rating=(SELECT rating FROM puzzles p WHERE p.puzzle_key=puzzle_themes.puzzle_key)");
            }
            for (int minimum : {0, 1500}) for (int maximum : {1500, 4000}) {
                pocket::ProgressStore history(":memory:");
                auto filter = pocket::AppOptions().filter;
                filter.minimum = minimum; filter.maximum = maximum;
                pocket::PuzzleStore puzzles(history, fixture.path.string(), filter);
                for (double target : {-100.0, 1500.0, 1500.25, 2500.0, 5000.0}) {
                    int steps = 0;
                    sqlite3_progress_handler(history.handle(), 1, [](void* state) {
                        ++*static_cast<int*>(state); return 0;
                    }, &steps);
                    const auto chosen = puzzles.select({}, target);
                    sqlite3_progress_handler(history.handle(), 0, nullptr, nullptr);
                    check(steps < 5000, "Adaptive seeks must not scan distant ratings or equal-target groups");
                    int expectedRating = 1500;
                    for (int rating : {500, 1500, 2500, 3500}) {
                        if (rating >= minimum && rating <= maximum &&
                            std::abs(rating-target) <= std::abs(expectedRating-target)) expectedRating = rating;
                    }
                    check(chosen && chosen->cursor.rating == expectedRating,
                          "Tight adaptive bounds preserve strict targets and inclusive filter endpoints");
                }
            }
        }
        for (int size : {0, 1, 7, 14, 15, 16, 300}) {
            SelectionCatalog fixture(argv[1], size);
            SelectionCounters counters;
            pocket::ProgressStore history(":memory:");
            selectionFunctions(history, counters);
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            std::vector<int> keys;
            for (int i = 1; i <= size; ++i) keys.push_back(i);
            for (double target : {0.0, 1500.0, 1500.25, 4000.0}) checkPool(puzzles, counters, target, keys);
            if (size == 300) {
                history.markSeen("candidate-1", puzzles.selectionKey());
                check(puzzles.restore()->puzzle.id == "candidate-1", "Resume unattempted shown puzzle even outside current nearest pool");
                history.recordRated("candidate-1", false, 1500);
                check(!puzzles.restore(), "Do not restore resolved puzzles");
            }
        }
        {
            SelectionCatalog fixture(argv[1], 300);
            SelectionCounters counters;
            pocket::ProgressStore history(":memory:");
            selectionFunctions(history, counters);
            auto filter = pocket::AppOptions().filter;
            filter.minimum = 1490; filter.maximum = 1510; filter.themes = {"short"};
            filter.seen = pocket::SeenFilter::Unseen;
            history.markSeen("candidate-91");
            history.recordRated("candidate-93", true, 1500);
            pocket::PuzzleStore puzzles(history, fixture.path.string(), filter);
            std::vector<int> eligible;
            for (int key = 97; key <= 111; key += 2) eligible.push_back(key);
            checkPool(puzzles, counters, 1500, eligible, pocket::PuzzleCursor{95, 1494, "candidate-95"});
        }
        for (bool allInvalid : {false, true}) {
            SelectionCatalog fixture(argv[1], allInvalid ? 32 : 300);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec(allInvalid ? "UPDATE puzzles SET fen='invalid'" :
                    "UPDATE puzzles SET fen='invalid' WHERE rating BETWEEN 1493 AND 1507");
            }
            SelectionCounters counters;
            pocket::ProgressStore history(":memory:");
            selectionFunctions(history, counters);
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            const auto chosen = puzzles.select({}, 1500.25);
            check(allInvalid ? !chosen : bool(chosen), "Invalid candidate windows must terminate or advance to valid content");
            check(puzzles.skippedLastSelection() == (allInvalid ? 32 : 15), "Do not redraw the same invalid candidates");
        }
        for (double target : {1500.0, 1500.25}) {
            SelectionCatalog fixture(argv[1], 40);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET rating=1500; UPDATE puzzle_themes SET rating=1500");
            }
            SelectionCounters counters;
            pocket::ProgressStore history(":memory:");
            selectionFunctions(history, counters);
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            std::set<int> drawn;
            for (int slot = 0; slot < 15; ++slot) {
                counters = {0, 0, slot};
                drawn.insert(int(puzzles.select({}, target)->cursor.key));
                check(counters.randomCalls == 15 && counters.distanceCalls <= 30, "Equal-rating groups must stay bounded");
            }
            std::set<int> expected;
            for (int i = 0; i < 15; ++i) expected.insert(target == 1500 ? i + 1 : 40 - i);
            check(drawn == expected, "Stable rating/key ties must still allow every pool member");
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec(target == 1500 ? "UPDATE puzzles SET fen='invalid' WHERE puzzle_key<=15" :
                                          "UPDATE puzzles SET fen='invalid' WHERE puzzle_key>=26");
            }
            counters = {};
            const auto chosen = puzzles.select({}, target);
            check(chosen && puzzles.skippedLastSelection() == 15 && !expected.count(int(chosen->cursor.key)),
                  "Invalid equal-rating windows must advance without skipping unexamined keys");
        }
        {
            SelectionCatalog fixture(argv[1], 1);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET rating=1500.5,fen='invalid'");
            }
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleStore puzzles(history, fixture.path.string(), pocket::AppOptions().filter);
            check(!puzzles.select({}, 1500.25) && puzzles.skippedLastSelection() == 1,
                  "Malformed fractional rating must not cause repeated invalid draws");
        }
        for (bool theme : {false, true}) {
            SelectionCatalog fixture(argv[1], 3);
            {
                pocket::Database edit(fixture.path.string(), SQLITE_OPEN_READWRITE);
                edit.exec("UPDATE puzzles SET rating=1400.5 WHERE puzzle_key=1; "
                          "UPDATE puzzles SET rating=1401.5,fen='invalid' WHERE puzzle_key=2; "
                          "UPDATE puzzle_themes SET rating=1400.5 WHERE puzzle_key=1; "
                          "UPDATE puzzle_themes SET rating=1401.5 WHERE puzzle_key=2; "
                          "UPDATE puzzle_themes SET theme='short'");
            }
            pocket::ProgressStore history(":memory:");
            pocket::PuzzleFilter filter; filter.minimum = 1; filter.attempted = pocket::AttemptFilter::Unattempted;
            if (theme) filter.themes = {"short"};
            pocket::PuzzleStore puzzles(history, fixture.path.string(), filter);
            // Bound a regression rather than letting a broken cursor hang tests.
            int steps = 0;
            sqlite3_progress_handler(history.handle(), 1, [](void* value) -> int {
                return ++*static_cast<int*>(value) > 10000;
            }, &steps);
            const auto chosen = puzzles.next();
            check(chosen && chosen->cursor.key == 3 && puzzles.skippedLastSelection() == 2,
                  "Rating/theme browsing must skip fractional rows once, including otherwise valid content");
            history.recordRated(chosen->puzzle.id, false, 1402);
            check(!puzzles.next(chosen->cursor) && puzzles.skippedLastSelection() == 2,
                  "Wrapped rating/theme traversal must terminate at its boundary");
            sqlite3_progress_handler(history.handle(), 0, nullptr, nullptr);
            bool invalid = false;
            try { puzzles.validateAll(); } catch (const std::runtime_error&) { invalid = true; }
            check(invalid, "Offline validation must reject fractional ratings rather than truncate them");
        }
        pocket::ProgressStore progress(":memory:");
        {
            pocket::ProgressStore history(":memory:");
            history.markSeen("original", std::string("selection"));
            check(sqlite3_exec(history.handle(), "CREATE TRIGGER fail_active BEFORE UPDATE OF selection,puzzle_id ON player_state "
                "BEGIN SELECT RAISE(ABORT,'selection write failed'); END", nullptr, nullptr, nullptr) == SQLITE_OK,
                "Create active-selection failure trigger");
            bool failed = false;
            try { history.markSeen("new", std::string("selection")); }
            catch (const std::runtime_error&) { failed = true; }
            check(failed && setting(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='new'") == 0 &&
                  setting(history.handle(), "SELECT count(*) FROM player_state WHERE puzzle_id='original'") == 1,
                  "Seen and active selection must commit or roll back together");
        }
        {
            const pocket::PlayerRating initial;
            using namespace pocket;
            check(initial.label() == "1500" && initial.targetRating(Difficulty::Hard) == 1500, "Initial calibration settings");
            auto difficulty = Difficulty::Easiest;
            for (double probability : {0.90, 0.85, 0.70, 0.50, 0.20}) {
                check(successProbability(difficulty) == probability, "Difficulty success percentages");
                check(!difficultyLabel(difficulty).empty() && difficultyLabel(difficulty).find('%') == std::string::npos,
                      "Displayed difficulty labels omit expected percentages");
                const double target = initial.targetRating(difficulty);
                const double expected = 1 / (1 + std::exp((target - initial.rating) / PlayerRating::scale));
                check(std::abs(expected - probability) < 0.000001, "Difficulty target must invert expected success");
                auto calibratedRating = initial; calibratedRating.calibrating = false;
                check(calibratedRating.targetRating(difficulty) == target, "Calibration must not override chosen difficulty");
                difficulty = nextDifficulty(difficulty);
            }
            check(difficulty == Difficulty::Easiest && initial.targetRating() == initial.targetRating(Difficulty::Normal),
                  "Difficulty wraps and defaults to Normal");
            const auto win = initial.updated(1500, true), loss = initial.updated(1500, false);
            // Fractional-period reference calculated with an independent bisection solver.
            check(std::abs(win.rating - 1675.002970596) < 1e-6 && std::abs(win.rd - 246.581147071) < 1e-6 &&
                  std::abs(win.volatility - 0.059999915630) < 1e-10,
                  "Equal-rated fixed-opponent fractional-period Glicko-2 reference");
            check(std::abs(win.rating + loss.rating - 3000) < 0.000001 && win.rd < initial.rd,
                  "Symmetric Glicko-2 outcomes");
            auto calibrated = initial;
            for (int i = 0; i < 100 && calibrated.calibrating; ++i)
                calibrated = calibrated.updated(calibrated.rating, i % 2 == 0);
            check(!calibrated.calibrating && calibrated.rd <= 150,
                  "Calibration must end at RD threshold");
            check(std::abs(calibrated.targetRating() - (calibrated.rating - 147.191)) < 0.01,
                  "Normal difficulty must target 70 percent");
            calibrated.rd = 200;
            check(!calibrated.updated(calibrated.rating, true).calibrating, "Calibration must not restart");
            pocket::ProgressStore history(":memory:");
            history.markSeen("new");
            history.recordRated("new", false, 1500);
            check(history.playerRating().rating == loss.rating, "Seen-only first attempt must rate");
            history.recordRated("new", true, 1500);
            check(history.playerRating().rating == loss.rating, "Repeat attempt must not rate");
            check(sqlite3_exec(history.handle(), "INSERT INTO progress VALUES('old',1,1,0,1)", nullptr, nullptr, nullptr) == SQLITE_OK,
                  "Seed a legacy summary without a rating event");
            history.recordRated("old", true, 1500);
            check(history.playerRating().rating == loss.rating, "Historical attempts must not rate");
            check(sqlite3_exec(history.handle(), "CREATE TRIGGER fail_attempt BEFORE INSERT ON progress "
                  "BEGIN SELECT RAISE(ABORT,'write failed'); END", nullptr, nullptr, nullptr) == SQLITE_OK,
                  "Create write failure trigger");
            bool failed = false;
            try { history.recordRated("rollback", true, 1500); } catch (const std::runtime_error&) { failed = true; }
            check(failed && history.playerRating().rating == loss.rating,
                  "Attempt and rating must roll back together");
        }
        check(setting(progress.handle(), "PRAGMA main.synchronous") == 2, "History must use FULL sync");
        check(setting(progress.handle(), "PRAGMA main.cache_size") == -1024, "History cache budget");
        check(setting(progress.handle(), "PRAGMA journal_size_limit") == 65536, "History journal size limit");
        check(setting(progress.handle(), "PRAGMA busy_timeout") == 0, "Runtime SQL must not wait/retry for locks on the event thread");
        {
            pocket::PuzzleStore puzzles(progress, argv[1]);
            check(puzzles.validateAll() == 10, "Validate sample catalog");
            auto first = puzzles.next();
            check(first && first->puzzle.id == "00sHx", "Insertion-order browsing");
            for (const auto& detail : puzzles.queryPlan())
                check(detail.find("TEMP B-TREE") == std::string::npos, "Default browse must not sort the catalog");
            auto record = first;
            for (int i = 0; i < 10; ++i) record = puzzles.next(record->cursor);
            check(record->puzzle.id == first->puzzle.id, "Catalog wraparound");
            check(sqlite3_db_readonly(progress.handle(), "catalog") == 1, "Catalog is writable");
            check(setting(progress.handle(), "PRAGMA catalog.cache_size") == -4096, "Catalog cache budget");
            check(setting(progress.handle(), "PRAGMA catalog.mmap_size") == 0, "Catalog mmap must stay disabled");
            check(sqlite3_exec(progress.handle(), "DELETE FROM catalog.puzzles", nullptr, nullptr, nullptr) == SQLITE_READONLY,
                  "Catalog write was not blocked");
        }
        progress.markSeen("00sHx");
        progress.markSeen("00sHx");
        pocket::PuzzleFilter filter;
        filter.seen = pocket::SeenFilter::Unseen;
        {
            pocket::PuzzleStore puzzles(progress, argv[1], filter);
            check(puzzles.next()->puzzle.id == "00sJ9", "Unseen must exclude viewed but unattempted puzzles");
            for (const auto& detail : puzzles.queryPlan())
                check(detail.find("TEMP B-TREE") == std::string::npos, "Unseen query must not sort the catalog");
        }
        filter = {};
        filter.attempted = pocket::AttemptFilter::Unattempted;
        {
            pocket::PuzzleStore puzzles(progress, argv[1], filter);
            check(puzzles.next()->puzzle.id == "00sHx", "Viewed is not attempted");
        }
        progress.recordRated("00sHx", false, 1500);
        check(setting(progress.handle(), "SELECT attempts FROM progress WHERE puzzle_id='00sHx'") == 1,
              "A finalized visit records one attempt");
        check(setting(progress.handle(), "SELECT successes FROM progress WHERE puzzle_id='00sHx'") == 0 &&
              setting(progress.handle(), "SELECT count(*) FROM activity WHERE puzzle_id='00sHx' AND solved=0 AND first_attempt=1") == 1,
              "A failure stays failed and has an auditable first-attempt event");
        filter.attempted = pocket::AttemptFilter::Attempted;
        {
            pocket::PuzzleStore puzzles(progress, argv[1], filter);
            check(puzzles.next()->puzzle.id == "00sHx", "Attempted filter");
            check(!puzzles.next(puzzles.next()->cursor, false), "Filtered end without wrap");
        }
        filter = {};
        filter.themes = {"mateIn1"}; filter.minimum = 1500; filter.maximum = 1600;
        {
            pocket::PuzzleStore puzzles(progress, argv[1], filter);
            check(puzzles.next()->puzzle.id == "0000H", "Exact theme and rating filter");
        }
        filter.themes = {"mateIn"}; // Exact token, not a substring match for mateIn1.
        {
            pocket::PuzzleStore puzzles(progress, argv[1], filter);
            check(!puzzles.next(), "Theme filter matched a substring");
        }
        {
            pocket::ProgressStore history(":memory:");
            pocket::AppOptions defaults;
            defaults.filter.adaptive = false; // Explicit ID browsing, not adaptive selection.
            check(defaults.filter.attempted == pocket::AttemptFilter::Unattempted &&
                  defaults.filter.order == pocket::PuzzleOrder::Id, "Play defaults must be unattempted, ID ordered");
            pocket::PuzzleStore puzzles(history, argv[1], defaults.filter);
            const auto first = puzzles.next();
            check(first && first->puzzle.id == "00008" && first->cursor.key == 4,
                  "Default play must start with the smallest Lichess ID, not the insertion key");
            auto record = first;
            for (int i = 1; i < 10; ++i) {
                const auto next = puzzles.next(record->cursor, false);
                check(next && next->puzzle.id > record->puzzle.id, "IDs must progress lexicographically");
                record = next;
            }
            check(!puzzles.next(record->cursor, false), "ID traversal did not end");
            check(puzzles.next(record->cursor)->puzzle.id == first->puzzle.id, "ID wraparound failed");
            history.markSeen("00008");
            history.recordRated("0000D", false, 1500);
            history.recordRated("0000H", true, 1500);
            check(puzzles.next()->puzzle.id == "00008", "Seen-only puzzles must remain eligible");
            check(puzzles.next(first->cursor)->puzzle.id == "0008Q", "Solved and failed puzzles must both be excluded");
            for (const auto& detail : puzzles.queryPlan(first->cursor))
                check(detail.find("TEMP B-TREE") == std::string::npos, "ID/history query must not sort the catalog");
        }
        for (bool themed : {false, true}) {
            pocket::ProgressStore history(":memory:");
            auto selection = pocket::AppOptions().filter;
            selection.adaptive = false;
            selection.minimum = 1000; selection.maximum = 2000;
            if (themed) selection.themes = {"short"};
            pocket::PuzzleStore puzzles(history, argv[1], selection);
            auto record = puzzles.next();
            check(bool(record), "ID/rating/theme selection unexpectedly empty");
            for (const auto& detail : puzzles.queryPlan(record->cursor))
                check(detail.find("TEMP B-TREE") == std::string::npos, "Filtered ID query must not sort the catalog");
            while (const auto next = puzzles.next(record->cursor, false)) {
                check(next->puzzle.id > record->puzzle.id, "Filters changed ID ordering");
                record = next;
            }
        }
        {
            pocket::ProgressStore history(":memory:");
            auto selection = pocket::AppOptions().filter;
            pocket::PuzzleStore puzzles(history, argv[1], selection);
            const auto closest = puzzles.select({}, 1500);
            check(bool(closest), "Adaptive pool must work with fewer than 15 candidates");
            bool ratingIndex = false;
            for (const auto& detail : puzzles.queryPlan(closest->cursor)) {
                ratingIndex |= detail.find("puzzles_rating") != std::string::npos;
            }
            check(ratingIndex, "Adaptive difficulty must seek rating index");
            history.recordRated(closest->puzzle.id, false, std::stoi(closest->puzzle.rating));
            const auto next = puzzles.select({}, 1500);
            check(next && next->puzzle.id != closest->puzzle.id, "Adaptive selection must exclude attempted puzzles");
        }
        {
            using namespace pocket;
            ProgressStore history(":memory:");
            PuzzleFilter selection;
            selection.attempted = AttemptFilter::Unattempted;
            PuzzleStore catalog(history, argv[1], selection);
            auto counts = catalog.statistics(1500);
            check(counts.total == 10 && counts.themeSelected == 10 && counts.attempted == 0 && counts.attemptedPercent() == 0,
                  "Database overview includes every selected puzzle, regardless of unattempted browsing policy");
            // Inclusive +/-50 boundaries and availability excluding attempted rows.
            check(catalog.statistics(1479).availableNearby == 1, "Upper nearby boundary includes rating 1529");
            check(catalog.statistics(1478).availableNearby == 0, "Outside upper nearby boundary is excluded");
            check(catalog.statistics(1604).availableNearby == 1, "Lower nearby boundary includes rating 1554");
            check(catalog.statistics(1605).availableNearby == 0, "Outside lower nearby boundary is excluded");
            auto first = catalog.next();
            history.markSeen(first->puzzle.id);
            check(catalog.statistics(1500).attempted == 0, "Seen does not count as attempted in database progress");
            history.recordRated(first->puzzle.id, false, std::stod(first->puzzle.rating));
            history.recordRated(first->puzzle.id, true, std::stod(first->puzzle.rating));
            check(catalog.statistics(1760).availableNearby == 0, "Attempted puzzles are unavailable near the player rating");
            counts = catalog.statistics(1500);
            check(counts.themeSelected == 10 && counts.total - counts.attempted == 9, "Attempted puzzles reduce only the final unattempted count");
            check(counts.total == 10 && counts.attempted == 1 && counts.attemptedPercent() == 10,
                  "Repeated visits count once in progress and never shrink the denominator");
            catalog.setThemes({"mate", "mateIn1", "mate"});
            check(catalog.selection().themes == std::vector<std::string>({"mate", "mateIn1"}), "Theme sets are canonical and deduplicated");
            const int expected = setting(history.handle(), "SELECT count(*) FROM catalog.puzzles p WHERE EXISTS (SELECT 1 FROM catalog.puzzle_themes t WHERE t.puzzle_key=p.puzzle_key AND t.theme IN ('mate','mateIn1'))");
            check(catalog.statistics(1500).total == expected && catalog.statistics(1500).themeSelected == expected,
                  "Theme-only counts form a union without double counting");
            auto row = catalog.next();
            for (int i = 0; i < 10 && row; ++i) {
                check(row->puzzle.themes.find("mate") != std::string::npos, "Catalog browsing respects the selected theme union");
                row = catalog.next(row->cursor, false);
            }
            const auto themes = catalog.availableThemes();
            check(std::is_sorted(themes.begin(), themes.end()) && std::find(themes.begin(), themes.end(), "mateIn1") != themes.end(),
                  "Picker offers distinct exact catalog tokens");
            catalog.setThemes({"mateIn1", "fork"});
            catalog.setRatingRange(1500, 1600);
            counts = catalog.statistics(1500);
            check(counts.total == 2 && counts.ratingSelected == 3 && counts.themeSelected > counts.total && counts.total - counts.attempted == 2,
                  "Footer counts narrow from themes to rating limits to unattempted puzzles");
            catalog.setRatingRange(0, 4000);
            catalog.setThemes({"mateIn"});
            check(catalog.statistics(1500).themeSelected == 0 && catalog.statistics(1500).ratingSelected == 10 && catalog.statistics(1500).total == 0 && !catalog.next(), "Unknown theme and empty selection are safe; tokens match exactly");
            catalog.setThemes({});
            check(catalog.statistics(1500).total == 10, "All themes removes filtering");
        }
        using namespace pocket;
        {
            ProgressStore history(":memory:");
            PuzzleFilter selection;
            selection.themes = {"short", "mate", "short"};
            selection.adaptive = true;
            PuzzleStore catalog(history, argv[1], selection);
            check(catalog.selection().themes == std::vector<std::string>({"mate", "short"}),
                  "Initial theme vectors are sorted and deduplicated");
            const auto key = catalog.selectionKey();
            catalog.setThemes({"mate", "short"});
            check(catalog.selectionKey() == key, "Equivalent initial and menu theme selections share resume identity");
            catalog.setThemes({"mate"});
            const auto singletonKey = catalog.selectionKey();
            catalog.setThemes({"mate", "mate"});
            check(catalog.selectionKey() == singletonKey, "Singleton and duplicate theme selections share resume identity");
        }
        {
            ProgressStore history(":memory:");
            PuzzleFilter selection;
            selection.themes = {"mate"};
            PuzzleStore catalog(history, argv[1], selection);
            auto record = catalog.next();
            check(record && record->puzzle.id == "001w5", "Singleton catalog browsing starts at the lowest theme rating");
            bool themeIndex = false;
            for (const auto& detail : catalog.queryPlan(record->cursor)) {
                themeIndex |= detail.find("SEARCH t USING PRIMARY KEY") != std::string::npos;
                check(detail.find("TEMP B-TREE") == std::string::npos, "Singleton theme browsing must not sort the catalog");
            }
            check(themeIndex, "Singleton theme browsing seeks the covering theme index");
            while (const auto next = catalog.next(record->cursor, false)) {
                check(std::tie(next->cursor.rating, next->cursor.key) > std::tie(record->cursor.rating, record->cursor.key),
                      "Singleton theme browsing advances by rating/key");
                record = next;
            }
            check(catalog.next(record->cursor)->puzzle.id == "001w5", "Singleton theme browsing wraps once");
        }
        for (auto mode : {SelectionMode::AutoAdjust, SelectionMode::Random}) {
            ProgressStore history(":memory:");
            PuzzleFilter selection;
            selection.adaptive = true;
            selection.attempted = AttemptFilter::Unattempted;
            PuzzleStore catalog(history, argv[1], selection);
            catalog.setThemes({"mateIn1", "fork"});
            const auto key = catalog.selectionKey();
            for (int i = 0; i < 12; ++i) {
                auto row = catalog.select({}, 1500, mode);
                check(bool(row), "Theme union has adaptive and random candidates");
                const std::string tags = " " + row->puzzle.themes + " ";
                check(tags.find(" mateIn1 ") != std::string::npos || tags.find(" fork ") != std::string::npos,
                      "Both selection modes honor any selected theme");
                history.markSeen(row->puzzle.id, key);
                check(catalog.restore()->puzzle.id == row->puzzle.id, "Filtered selection resumes its shown puzzle");
            }
            catalog.setThemes({});
            check(catalog.selectionKey() != key && !catalog.restore(), "Changing theme selection invalidates old resume identity");
        }
        std::cout << "Database tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

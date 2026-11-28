#include "database.hpp"
#include "streak_bands.hpp"
#include <cstdlib>
#include <algorithm>
#include <charconv>
#include <bitset>
#include <cstring>
#include <filesystem>
#include <list>
#include <string_view>
#include <iostream>
#include <tuple>
#include <map>
#include <sstream>
#include <utility>

namespace pocket {
namespace {
constexpr int catalogId = 0x5043505A, progressId = 0x50435052, schemaVersion = 4;
constexpr int progressSchemaVersion = 15;

class InvalidPuzzle : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

class Statement {
  public:
    Statement(sqlite3* db, const std::string& sql) : db(db) {
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &statement, nullptr) != SQLITE_OK)
            fail();
    }
    ~Statement() { sqlite3_finalize(statement); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    void text(int index, const std::string& value) {
        if (sqlite3_bind_text(statement, index, value.data(), int(value.size()), SQLITE_TRANSIENT) != SQLITE_OK)
            fail();
    }
    void number(int index, int64_t value) {
        if (sqlite3_bind_int64(statement, index, value) != SQLITE_OK)
            fail();
    }
    void real(int index, double value) {
        if (sqlite3_bind_double(statement, index, value) != SQLITE_OK)
            fail();
    }
    void reset() {
        if (sqlite3_reset(statement) != SQLITE_OK || sqlite3_clear_bindings(statement) != SQLITE_OK)
            fail();
    }
    bool row() {
        const int result = sqlite3_step(statement);
        if (result != SQLITE_ROW && result != SQLITE_DONE)
            fail();
        return result == SQLITE_ROW;
    }
    std::string text(int column) const {
        if (sqlite3_column_type(statement, column) == SQLITE_NULL)
            throw InvalidPuzzle("Unexpected NULL in puzzle database");
        const auto* value = sqlite3_column_text(statement, column);
        if (!value)
            fail(); // Allocation/SQLite errors are not invalid-content errors.
        return {reinterpret_cast<const char*>(value), size_t(sqlite3_column_bytes(statement, column))};
    }
    std::string_view blob(int column) const {
        if (sqlite3_column_type(statement, column) != SQLITE_BLOB)
            throw std::runtime_error("Expected a picker bitmap BLOB");
        const auto* value = static_cast<const char*>(sqlite3_column_blob(statement, column));
        const int size = sqlite3_column_bytes(statement, column);
        if (size != 0 && !value)
            fail();
        return value ? std::string_view(value, size_t(size)) : std::string_view{};
    }
    int64_t number(int column) const { return sqlite3_column_int64(statement, column); }
    bool isInteger(int column) const { return sqlite3_column_type(statement, column) == SQLITE_INTEGER; }
    bool isNull(int column) const { return sqlite3_column_type(statement, column) == SQLITE_NULL; }
    double real(int column) const {
        const int type = sqlite3_column_type(statement, column);
        if (type != SQLITE_FLOAT && type != SQLITE_INTEGER)
            throw std::runtime_error("Expected numeric rating state");
        return sqlite3_column_double(statement, column);
    }

  private:
    [[noreturn]] void fail() const { throw std::runtime_error("SQLite: " + std::string(sqlite3_errmsg(db))); }
    sqlite3* db;
    sqlite3_stmt* statement = nullptr;
};

const std::string playerStateSchema =
    "CREATE TABLE player_state (id INTEGER PRIMARY KEY CHECK(id=1), "
    "rating REAL NOT NULL, rd REAL NOT NULL CHECK(rd>0), volatility REAL NOT NULL CHECK(volatility>0), "
    "calibrating INTEGER NOT NULL CHECK(calibrating IN (0,1)), "
    "last_solved_day INTEGER NOT NULL CHECK(last_solved_day BETWEEN 0 AND 3652059), "
    "length INTEGER NOT NULL CHECK(length>=0 AND length<=last_solved_day), "
    "selection TEXT, puzzle_id TEXT, last_rated_at INTEGER, CHECK((last_solved_day=0)=(length=0)), "
    "CHECK((selection IS NULL)=(puzzle_id IS NULL))); ";

const std::string puzzleStreakSchema =
    "CREATE TABLE streak_runs (id INTEGER PRIMARY KEY, started_at INTEGER NOT NULL, "
    "ended_at INTEGER NOT NULL, ended_day INTEGER NOT NULL CHECK(ended_day>0), "
    "score INTEGER NOT NULL CHECK(score>0), outcome INTEGER NOT NULL CHECK(outcome BETWEEN 0 AND 2)); "
    "CREATE INDEX streak_runs_day ON streak_runs(ended_day,score); "
    "CREATE TABLE active_streak (id INTEGER PRIMARY KEY CHECK(id=1), started_at INTEGER NOT NULL, "
    "position INTEGER NOT NULL CHECK(position>=0), score INTEGER NOT NULL CHECK(score>=0 AND score<=position)); "
    "CREATE TABLE active_streak_puzzles (position INTEGER PRIMARY KEY CHECK(position>=0), "
    "puzzle_id TEXT NOT NULL) WITHOUT ROWID; ";

PlayerRating readPlayerRating(sqlite3* db) {
    Statement row(db, "SELECT rating,rd,volatility,calibrating FROM player_state WHERE id=1");
    if (!row.row())
        throw std::runtime_error("Missing player rating");
    const double calibrating = row.real(3);
    PlayerRating result{row.real(0), row.real(1), row.real(2), calibrating != 0};
    if (!std::isfinite(result.rating) || !std::isfinite(result.rd) || !std::isfinite(result.volatility) ||
        result.rd <= 0 || result.volatility <= 0 || (calibrating != 0 && calibrating != 1))
        throw std::runtime_error("Malformed player rating");
    return result;
}

std::optional<int64_t> readLastRatedAt(sqlite3* db) {
    Statement row(db, "SELECT last_rated_at FROM player_state WHERE id=1");
    if (!row.row())
        throw std::runtime_error("Missing player rating timestamp");
    if (row.isNull(0))
        return {};
    if (!row.isInteger(0))
        throw std::runtime_error("Malformed player rating timestamp");
    return row.number(0);
}

HotStreak readHotStreak(sqlite3* db) {
    Statement row(db, "SELECT last_solved_day,length FROM player_state WHERE id=1");
    if (!row.row())
        throw std::runtime_error("Missing hot streak");
    const double day = row.real(0), length = row.real(1);
    if (!std::isfinite(day) || !std::isfinite(length) || day < 0 || day > 3652059 || length < 0 || length > day ||
        std::floor(day) != day || std::floor(length) != length || ((day == 0) != (length == 0)))
        throw std::runtime_error("Malformed hot streak");
    return {int64_t(day), int64_t(length)};
}

bool isFirstAttempt(sqlite3* db, const std::string& puzzleId) {
    Statement row(db, "SELECT attempts FROM progress WHERE puzzle_id=?1");
    row.text(1, puzzleId);
    return !row.row() || row.number(0) == 0;
}

void appendActivity(sqlite3* db, const std::string& puzzleId, bool solved, int64_t today, double rating,
                    bool first, bool rated, int64_t attemptedAt) {
    Statement write(db, "INSERT INTO activity(puzzle_id,attempted_at,local_day,solved,player_rating,first_attempt,rated) "
                        "VALUES(?1,?2,?3,?4,?5,?6,?7)");
    write.text(1, puzzleId);
    write.number(2, attemptedAt);
    write.number(3, today);
    write.number(4, solved);
    write.real(5, rating);
    write.number(6, first);
    write.number(7, rated);
    write.row();
}

void writeDayStreakIfChanged(sqlite3* db, const HotStreak& current, const HotStreak& next) {
    if (next.lastSolvedDay == current.lastSolvedDay)
        return;
    Statement write(db, "UPDATE player_state SET last_solved_day=?1,length=?2 WHERE id=1");
    write.number(1, next.lastSolvedDay);
    write.number(2, next.length);
    write.row();
}

// Parameters 1..9 belong to browsing/selection cursors. Theme-set parameters
// start at 10 in every query so the same predicate and binder can be reused.
std::string themesSql(const PuzzleFilter& filter) {
    if (filter.themes.empty())
        return "";
    std::string sql = " AND EXISTS (SELECT 1 FROM catalog.puzzle_themes mt WHERE mt.theme IN (";
    for (size_t i = 0; i < filter.themes.size(); ++i)
        sql += (i ? ",?" : "?") + std::to_string(10 + i);
    return sql + ") AND mt.rating=p.rating AND mt.puzzle_key=p.puzzle_key)";
}
void bindThemes(Statement& row, const PuzzleFilter& filter) {
    for (size_t i = 0; i < filter.themes.size(); ++i)
        row.text(10 + int(i), filter.themes[i]);
}

std::string encodeThemes(const std::vector<std::string>& themes) {
    std::string result;
    for (const auto& token : themes)
        result += std::to_string(token.size()) + ":" + token;
    return result;
}
std::vector<std::string> decodeThemes(const std::string& text) {
    std::vector<std::string> result;
    size_t at = 0;
    while (at < text.size()) {
        const auto end = text.find(':', at);
        size_t size = 0;
        if (end == std::string::npos)
            throw std::runtime_error("Malformed saved themes");
        const auto parsed = std::from_chars(text.data() + at, text.data() + end, size);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + end || size == 0 || size > text.size() - end - 1)
            throw std::runtime_error("Malformed saved themes");
        result.push_back(text.substr(end + 1, size));
        at = end + 1 + size;
    }
    if (!std::is_sorted(result.begin(), result.end()) ||
        std::adjacent_find(result.begin(), result.end()) != result.end())
        throw std::runtime_error("Noncanonical saved themes");
    return result;
}

bool ratingOrdered(const PuzzleFilter& filter) {
    return filter.order == PuzzleOrder::Catalog && filter.filtered();
}

std::string adaptiveSideSql(const PuzzleFilter& filter, bool after, bool cursor, bool above, bool targetAboveMaximum) {
    // Give SQLite one effective bound in each direction. Overlapping BETWEEN
    // and target predicates can seek the filter endpoint, then scan to the target.
    // Below the target is strict, but a target above the filter includes its max.
    std::string sql = "SELECT p.puzzle_key,p.rating FROM catalog.puzzles p WHERE ";
    sql += above ? "p.rating>=max(?1,?3) AND p.rating<=?2"
                 : (targetAboveMaximum ? "p.rating>=?1 AND p.rating<=?2" : "p.rating>=?1 AND p.rating<?3");
    sql += " AND NOT EXISTS (SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id AND s.attempts>0)";
    if (after)
        sql += " AND p.id<>?4";
    sql += themesSql(filter);
    if (filter.seen != SeenFilter::All) {
        sql += filter.seen == SeenFilter::Seen ? " AND EXISTS (" : " AND NOT EXISTS (";
        sql += "SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id)";
    }
    if (cursor)
        sql += above ? " AND (p.rating,p.puzzle_key)>(?6,?7)" : " AND (p.rating,p.puzzle_key)<(?8,?9)";
    return sql +
           (above ? " ORDER BY p.rating,p.puzzle_key LIMIT 15" : " ORDER BY p.rating DESC,p.puzzle_key DESC LIMIT 15");
}

std::string adaptiveSql(const PuzzleFilter& filter, bool after, bool aboveCursor, bool belowCursor,
                        bool targetAboveMaximum = false) {
    // Only the two indexed 15-row seeks feed the distance sort (at most 30 keys).
    // The outer random sort is bounded to the nearest 15, never the whole catalog.
    return "WITH above AS (" + adaptiveSideSql(filter, after, aboveCursor, true, targetAboveMaximum) +
           "), "
           "below AS (" +
           adaptiveSideSql(filter, after, belowCursor, false, targetAboveMaximum) +
           "), "
           "nearest AS (SELECT puzzle_key,rating FROM (SELECT * FROM above UNION ALL SELECT * FROM below) "
           "ORDER BY abs(rating-?3),rating DESC,CASE WHEN rating>=?3 THEN puzzle_key ELSE -puzzle_key END LIMIT 15) "
           "SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes,p.rating "
           "FROM nearest n JOIN catalog.puzzles p ON p.puzzle_key=n.puzzle_key ORDER BY random() LIMIT 15";
}

std::string randomSql(const PuzzleFilter& filter, bool after, bool wrapped = false, bool cursor = false) {
    std::string sql = "SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes,p.rating,p.random_order "
                      "FROM catalog.puzzles p INDEXED BY puzzles_random WHERE p.random_order";
    sql += wrapped ? "<=?1 " : ">?1 ";
    sql += "AND +p.rating BETWEEN ?2 AND ?3 ";
    if (filter.attempted != AttemptFilter::All)
        sql += "AND NOT EXISTS (SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id AND s.attempts>0)";
    if (after)
        sql += " AND p.id<>?4";
    sql += themesSql(filter);
    if (filter.seen != SeenFilter::All) {
        sql += filter.seen == SeenFilter::Seen ? " AND EXISTS (" : " AND NOT EXISTS (";
        sql += "SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id)";
    }
    if (cursor)
        sql += " AND (p.random_order,p.puzzle_key)>(?6,?7)";
    return sql + " ORDER BY p.random_order,p.puzzle_key LIMIT 1";
}

void bindSelection(Statement& statement, const PuzzleFilter& filter, std::optional<PuzzleCursor> after) {
    const bool orderedRating = ratingOrdered(filter);
    bindThemes(statement, filter);
    if (orderedRating || (filter.order == PuzzleOrder::Id && (filter.minimum != 0 || filter.maximum != 4000))) {
        statement.number(1, filter.minimum);
        statement.number(2, filter.maximum);
    }
    if (filter.order == PuzzleOrder::Id) {
        statement.text(5, after ? after->id : "");
        return;
    }
    if (after && orderedRating)
        statement.real(4, after->rating);
    if (after || !orderedRating)
        statement.number(5, after ? after->key : 0);
}

PuzzleRecord readPuzzle(Statement& row) {
    PuzzleRecord result;
    if (!row.isInteger(4) || !row.isInteger(6))
        throw InvalidPuzzle("Non-integer puzzle rating");
    result.cursor = {row.number(0), row.real(6), row.text(1)};
    if (result.cursor.key < 1 || row.number(4) < 0 || row.number(4) > 4000)
        throw InvalidPuzzle("Invalid catalog key or rating");
    if (row.number(4) != row.number(6))
        throw InvalidPuzzle("Inconsistent catalog/theme rating");
    result.puzzle.id = result.cursor.id;
    if (result.puzzle.id.empty() || result.puzzle.id.find_first_of("\t\r\n\0", 0, 4) != std::string::npos)
        throw InvalidPuzzle("Invalid puzzle ID");
    result.puzzle.fen = row.text(2);
    std::istringstream moves(row.text(3));
    for (std::string move; moves >> move;)
        result.puzzle.moves.push_back(move);
    result.puzzle.rating = std::to_string(int(result.cursor.rating));
    result.puzzle.themes = row.text(5);
    try {
        validatePuzzle(result.puzzle);
    } catch (const std::runtime_error& error) {
        throw InvalidPuzzle(error.what());
    } catch (const std::logic_error& error) {
        throw InvalidPuzzle(error.what());
    }
    return result;
}

std::string readOnlyUri(const std::string& path) {
    const auto absolute = std::filesystem::absolute(path).string();
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string result = "file:";
    for (unsigned char c : absolute) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '_' ||
            c == '-' || c == '.')
            result += char(c);
        else {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result + "?mode=ro";
}
} // namespace

Database::Database(const std::string& path, int flags) {
    if (sqlite3_libversion_number() < 3024000)
        throw std::runtime_error("SQLite 3.24 or newer is required");
    if (sqlite3_open_v2(path.c_str(), &db, flags, nullptr) != SQLITE_OK) {
        const std::string message = db ? sqlite3_errmsg(db) : "out of memory";
        sqlite3_close(db);
        db = nullptr;
        throw std::runtime_error("Cannot open SQLite database " + path + ": " + message);
    }
    // All runtime SQL runs on the event thread. Do not sleep/retry on lock
    // contention; the controller warns and disables failed statistics writes.
    sqlite3_busy_timeout(db, 0);
}
Database::~Database() {
    sqlite3_close(db);
}
Database::Database(Database&& other) noexcept : db(std::exchange(other.db, nullptr)) {
}
Database& Database::operator=(Database&& other) noexcept {
    if (this != &other) {
        sqlite3_close(db);
        db = std::exchange(other.db, nullptr);
    }
    return *this;
}
void Database::exec(const std::string& sql) {
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error("SQLite: " + std::string(sqlite3_errmsg(db)));
}
int Database::integer(const std::string& sql) const {
    Statement statement(db, sql);
    if (!statement.row())
        throw std::runtime_error("Missing SQLite setting");
    return int(statement.number(0));
}

ProgressStore::Preferences ProgressStore::readPreferences(sqlite3* db) {
    try {
        Statement row(db, "SELECT difficulty,selection_mode,wrong_move_mode,minimum_rating,maximum_rating,"
                          "practice_mode,review_horizon,move_sounds,solution_sound,puzzle_themes "
                          "FROM preferences WHERE id=1");
        if (!row.row())
            throw std::runtime_error("Missing preferences");
        // CHECK constraints own the ranges; non-STRICT SQLite affinity still
        // permits fractional numbers in INTEGER columns with BETWEEN checks.
        constexpr int numericColumns = 9;
        for (int column = 0; column < numericColumns; ++column)
            if (!row.isInteger(column))
                throw std::runtime_error("Expected integer preference");
        return {{int(row.number(3)), int(row.number(4)), decodeThemes(row.text(9))},
                static_cast<Difficulty>(row.number(0)),
                static_cast<SelectionMode>(row.number(1)),
                static_cast<WrongMoveMode>(row.number(2)),
                {row.number(7) != 0, static_cast<SolutionSound>(row.number(8))},
                static_cast<PracticeMode>(row.number(5)),
                static_cast<ReviewHorizon>(row.number(6))};
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid preferences: " + std::string(error.what()));
    }
}

ProgressStore::ProgressStore(const std::string& path, std::function<int64_t()> clock)
    : clock_(std::move(clock)), db(path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_URI) {
    int id, version;
    bool empty;
    try {
        id = db.integer("PRAGMA application_id");
        version = db.integer("PRAGMA user_version");
        empty = db.integer("SELECT count(*) FROM sqlite_master WHERE name NOT GLOB 'sqlite_*'") == 0;
    } catch (const std::runtime_error& error) {
        throw SchemaError("Cannot read progress schema: " + std::string(error.what()));
    }
    if (!(id == progressId && version == progressSchemaVersion) && !(id == 0 && version == 0 && empty))
        throw SchemaError("Unsupported progress database; keep a backup and use --progress FILE with a new path "
                          "to start fresh, or use a compatible app version");
    if (!empty) {
        try {
            Statement shape(db.handle(),
                            "SELECT puzzle_id,first_seen,attempts,successes,last_attempt FROM progress LIMIT 0");
        } catch (const std::runtime_error& error) {
            throw SchemaError("Invalid progress schema: " + std::string(error.what()));
        }
    }
    db.exec("PRAGMA page_size=4096; PRAGMA journal_mode=PERSIST; PRAGMA synchronous=FULL; "
            "PRAGMA journal_size_limit=65536; PRAGMA cache_size=-1024; PRAGMA mmap_size=0; "
            "PRAGMA temp_store=MEMORY");
    if (empty) {
        db.exec("BEGIN IMMEDIATE; CREATE TABLE progress ("
                "puzzle_id TEXT PRIMARY KEY NOT NULL, first_seen INTEGER NOT NULL, "
                "attempts INTEGER NOT NULL CHECK(attempts>=0), "
                "successes INTEGER NOT NULL CHECK(successes>=0 AND successes<=attempts), "
                "last_attempt INTEGER) WITHOUT ROWID; " +
                playerStateSchema +
                "INSERT INTO player_state VALUES(1,1500,350,0.06,1,0,0,NULL,NULL,NULL); "
                "CREATE TABLE preferences ("
                "id INTEGER PRIMARY KEY CHECK(id=1), difficulty INTEGER NOT NULL CHECK(difficulty BETWEEN 0 AND 4), "
                "selection_mode INTEGER NOT NULL CHECK(selection_mode IN (0,1)), "
                "wrong_move_mode INTEGER NOT NULL CHECK(wrong_move_mode BETWEEN 0 AND 2), "
                "puzzle_themes TEXT NOT NULL DEFAULT '', "
                "minimum_rating INTEGER NOT NULL DEFAULT 0 CHECK(minimum_rating BETWEEN 0 AND 4000), "
                "maximum_rating INTEGER NOT NULL DEFAULT 4000 CHECK(maximum_rating BETWEEN minimum_rating AND 4000), "
                "practice_mode INTEGER NOT NULL DEFAULT 0 CHECK(practice_mode IN (0,1,2)), "
                "review_horizon INTEGER NOT NULL DEFAULT 0 CHECK(review_horizon BETWEEN 0 AND 5), "
                "move_sounds INTEGER NOT NULL DEFAULT 0 CHECK(move_sounds IN (0,1)), "
                "solution_sound INTEGER NOT NULL DEFAULT 1 CHECK(solution_sound BETWEEN 0 AND 2)); "
                "INSERT INTO preferences VALUES(1,2,0,0,'',0,4000,0,0,0,1); " +
                puzzleStreakSchema +
                "CREATE TABLE activity ("
                "id INTEGER PRIMARY KEY, puzzle_id TEXT NOT NULL, attempted_at INTEGER NOT NULL, "
                "local_day INTEGER NOT NULL CHECK(local_day>0), solved INTEGER NOT NULL CHECK(solved IN (0,1)), "
                "player_rating REAL NOT NULL, first_attempt INTEGER CHECK(first_attempt IN (0,1)), "
                "rated INTEGER CHECK(rated IN (0,1))); "
                "CREATE INDEX activity_day ON activity(local_day,id); "
                "CREATE INDEX activity_failed_at ON activity(solved,attempted_at,puzzle_id); "
                "CREATE INDEX activity_rated_at ON activity(attempted_at) WHERE rated=1; "
                "PRAGMA application_id=0x50435052; PRAGMA user_version=" + std::to_string(progressSchemaVersion) +
                "; COMMIT");
    }
    try {
        readPlayerRating(db.handle());
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid player rating: " + std::string(error.what()));
    }
    try {
        Statement shape(db.handle(), "SELECT id,selection,puzzle_id FROM player_state LIMIT 0");
        if (db.integer("SELECT (selection IS NULL)<>(puzzle_id IS NULL) FROM player_state WHERE id=1"))
            throw std::runtime_error("Incomplete active puzzle");
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid active puzzle schema: " + std::string(error.what()));
    }
    try {
        streak = readHotStreak(db.handle());
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid hot streak: " + std::string(error.what()));
    }
    preferences = readPreferences(db.handle());
    try {
        Statement shape(db.handle(),
                        "SELECT id,puzzle_id,attempted_at,local_day,solved,player_rating,first_attempt,rated FROM "
                        "activity LIMIT 0");
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid activity schema: " + std::string(error.what()));
    }
    try {
        Statement runs(db.handle(), "SELECT id,started_at,ended_at,ended_day,score,outcome FROM streak_runs LIMIT 0");
        Statement active(db.handle(), "SELECT id,started_at,position,score FROM active_streak LIMIT 0");
        Statement sequence(db.handle(), "SELECT position,puzzle_id FROM active_streak_puzzles LIMIT 0");
        const bool hasActive = db.integer("SELECT count(*) FROM active_streak") != 0;
        const bool hasSequence = db.integer("SELECT count(*) FROM active_streak_puzzles") != 0;
        if (hasActive != hasSequence)
            throw std::runtime_error("Incomplete active Puzzle Streak");
        // Skipping the final ladder entry persists position==size microseconds
        // before the run finalizes. A crash in that window must never wedge the
        // history: recover by finalizing the run instead of rejecting the file.
        if (const auto active = activeStreak(); active && active->position >= active->puzzles.size()) {
            const auto timestamp = now();
            finishStreak(localDay(timestamp), StreakOutcome::Completed, timestamp);
        }
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid Puzzle Streak history: " + std::string(error.what()));
    }
    try {
        readLastRatedAt(db.handle());
    } catch (const std::runtime_error& error) {
        throw SchemaError("Invalid rating timestamp: " + std::string(error.what()));
    }
    writesAllowed_ = sqlite3_db_readonly(db.handle(), "main") == 0;
    historyPath_ = sqlite3_db_filename(db.handle(), "main");
    if (!historyPath_.empty()) {
        // Creation, recovery and validation are finished. Catalog
        // joins use this stable read-only handle; no idle SD writer survives.
        db = Database(readOnlyUri(historyPath_), SQLITE_OPEN_READONLY | SQLITE_OPEN_URI);
        db.exec("PRAGMA cache_size=-1024; PRAGMA mmap_size=0; PRAGMA temp_store=MEMORY");
    }
}

std::unique_ptr<Database> ProgressStore::openWriter() {
    if (!writesAllowed_)
        throw std::runtime_error("SQLite: attempt to write a readonly database");
    if (historyPath_.empty())
        return {}; // Session-only memory stores have no SD handles.
    auto writer = std::make_unique<Database>(historyPath_, SQLITE_OPEN_READWRITE);
    writer->exec("PRAGMA journal_mode=PERSIST; PRAGMA synchronous=FULL; PRAGMA journal_size_limit=65536; "
                 "PRAGMA cache_size=-1024; PRAGMA mmap_size=0; PRAGMA temp_store=MEMORY");
    return writer;
}

void ProgressStore::writePreferences(const char* sql, std::initializer_list<int> values, const char* missingRow) {
    auto writer = openWriter();
    auto& database = writer ? *writer : db;
    Statement write(database.handle(), sql);
    int parameter = 1;
    for (int value : values)
        write.number(parameter++, value);
    write.row();
    if (sqlite3_changes(database.handle()) != 1)
        throw std::runtime_error(missingRow);
}

void ProgressStore::setSoundSettings(SoundSettings settings) {
    if (settings == preferences.sounds)
        return;
    if (settings.solution < SolutionSound::Off || settings.solution > SolutionSound::AnyPuzzle)
        throw std::runtime_error("Invalid solution sound preference");
    writePreferences("UPDATE preferences SET move_sounds=?1,solution_sound=?2 WHERE id=1",
                     {settings.moves, static_cast<int>(settings.solution)}, "Missing sound preferences");
    preferences.sounds = settings;
}

void ProgressStore::setPuzzleSelection(SavedPuzzleSelection selection) {
    if (selection.minimum < 0 || selection.maximum > 4000 || selection.minimum > selection.maximum)
        throw std::runtime_error("Invalid saved rating range");
    std::sort(selection.themes.begin(), selection.themes.end());
    selection.themes.erase(std::unique(selection.themes.begin(), selection.themes.end()), selection.themes.end());
    if (std::find(selection.themes.begin(), selection.themes.end(), "") != selection.themes.end())
        throw std::runtime_error("Empty theme token");
    if (selection.minimum == preferences.selection.minimum && selection.maximum == preferences.selection.maximum &&
        selection.themes == preferences.selection.themes)
        return;
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    Statement write(db.handle(),
                    "UPDATE preferences SET puzzle_themes=?1,minimum_rating=?2,maximum_rating=?3 WHERE id=1");
    write.text(1, encodeThemes(selection.themes));
    write.number(2, selection.minimum);
    write.number(3, selection.maximum);
    write.row();
    if (sqlite3_changes(db.handle()) != 1)
        throw std::runtime_error("Missing puzzle selection preference");
    preferences.selection = std::move(selection);
}

void ProgressStore::setDifficulty(Difficulty difficulty) {
    if (difficulty == preferences.difficulty)
        return;
    writePreferences("UPDATE preferences SET difficulty=?1 WHERE id=1", {static_cast<int>(difficulty)},
                     "Missing difficulty preference");
    preferences.difficulty = difficulty;
}

void ProgressStore::setSelectionMode(SelectionMode mode) {
    if (mode == preferences.selectionMode)
        return;
    writePreferences("UPDATE preferences SET selection_mode=?1 WHERE id=1", {static_cast<int>(mode)},
                     "Missing selection mode preference");
    preferences.selectionMode = mode;
}

void ProgressStore::setSelectionPreference(SelectionMode mode, Difficulty difficulty) {
    if (mode == preferences.selectionMode && difficulty == preferences.difficulty)
        return;
    writePreferences("UPDATE preferences SET selection_mode=?1,difficulty=?2 WHERE id=1",
                     {static_cast<int>(mode), static_cast<int>(difficulty)}, "Missing puzzle selection preference");
    preferences.selectionMode = mode;
    preferences.difficulty = difficulty;
}

void ProgressStore::setWrongMoveMode(WrongMoveMode mode) {
    if (mode == preferences.wrongMoveMode)
        return;
    writePreferences("UPDATE preferences SET wrong_move_mode=?1 WHERE id=1", {static_cast<int>(mode)},
                     "Missing wrong move preference");
    preferences.wrongMoveMode = mode;
}

void ProgressStore::setPracticeMode(PracticeMode mode) {
    if (mode == preferences.practiceMode)
        return;
    writePreferences("UPDATE preferences SET practice_mode=?1 WHERE id=1", {static_cast<int>(mode)},
                     "Missing practice mode preference");
    preferences.practiceMode = mode;
}

void ProgressStore::setReviewHorizon(ReviewHorizon horizon) {
    if (horizon == preferences.reviewHorizon)
        return;
    writePreferences("UPDATE preferences SET review_horizon=?1 WHERE id=1", {static_cast<int>(horizon)},
                     "Missing review horizon preference");
    preferences.reviewHorizon = horizon;
}

std::array<size_t, 6> ProgressStore::failedPuzzleCounts(int64_t now) const {
    // A puzzle's latest failure determines membership in every nested period.
    // Aggregate once without shuffling/materializing six playlists.
    Statement counts(db.handle(),
                     "SELECT coalesce(sum(latest>=?1),0),coalesce(sum(latest>=?2),0),"
                     "coalesce(sum(latest>=?3),0),coalesce(sum(latest>=?4),0),coalesce(sum(latest>=?5),0),count(*) "
                     "FROM (SELECT max(attempted_at) AS latest FROM activity WHERE solved=0 GROUP BY puzzle_id)");
    const int64_t days[] = {7, 30, 90, 180, 365};
    for (int i = 0; i < 5; ++i)
        counts.number(i + 1, now - days[i] * 86400);
    if (!counts.row())
        throw std::runtime_error("Missing review counts");
    std::array<size_t, 6> result{};
    for (int i = 0; i < 6; ++i)
        result[i] = static_cast<size_t>(counts.number(i));
    return result;
}

std::vector<std::string> ProgressStore::failedPuzzles(ReviewHorizon horizon, int64_t now) const {
    static constexpr int64_t day = 24 * 60 * 60;
    const int64_t days[] = {7, 30, 90, 180, 365, 0};
    const auto span = days[static_cast<int>(horizon)];
    Statement rows(db.handle(), "SELECT DISTINCT puzzle_id FROM activity WHERE solved=0 "
                                "AND (?1=0 OR attempted_at>=?2) ORDER BY random()");
    rows.number(1, span);
    rows.number(2, span ? now - span * day : 0);
    std::vector<std::string> result;
    while (rows.row())
        result.push_back(rows.text(0));
    return result;
}

ActivityCalendar ProgressStore::activity(int64_t today) const {
    // Day 1 is Monday. Keep at most 52 Monday-first weeks, never future dates.
    const int64_t first = today - (today - 1) % 7 - 357;
    Statement rows(db.handle(), R"SQL(
WITH RECURSIVE dates(n) AS (
 SELECT ?1 UNION ALL SELECT n+1 FROM dates WHERE n < ?2
), counts AS (
 SELECT local_day, count(*) AS attempted, sum(solved) AS solved,
 min(player_rating) AS minimum_rating, max(player_rating) AS maximum_rating,
 sum(CASE WHEN rated=1 THEN 1 ELSE 0 END) AS rated_count,
 sum(CASE WHEN rated=1 THEN solved ELSE 0 END) AS rated_solved
 FROM activity WHERE local_day BETWEEN ?1 AND ?2 GROUP BY local_day
), labels AS (
 SELECT n, date('0001-01-01', '+' || (n-1) || ' days') AS d FROM dates
)
SELECT d, CASE WHEN (n-1)%7=0 AND (n=?1 OR
 strftime('%m',d,'+6 days')<>strftime('%m',d,'-1 day'))
 THEN substr('JFMAMJJASOND',CAST(strftime('%m',d,'+6 days') AS INTEGER),1)
 ELSE '' END, coalesce(attempted,0), coalesce(solved,0), minimum_rating, maximum_rating,
 coalesce(rated_count,0), coalesce(rated_solved,0),
 (SELECT player_rating FROM activity WHERE local_day<=n ORDER BY local_day DESC,id DESC LIMIT 1)
FROM labels LEFT JOIN counts ON local_day=n ORDER BY n
)SQL");
    rows.number(1, first);
    rows.number(2, today);
    ActivityCalendar result;
    // Recording order, rather than wall-clock timestamps, defines the last
    // snapshot. Unrated attempts repeat the current rating without weighting it.
    Statement trend(db.handle(), "SELECT date('0001-01-01', '+' || (local_day-1) || ' days'), "
                                 "local_day,player_rating FROM activity WHERE id IN "
                                 "(SELECT max(id) FROM activity WHERE local_day BETWEEN ?1 AND ?2 GROUP BY local_day) "
                                 "ORDER BY local_day");
    trend.number(1, std::max<int64_t>(1, today - 364));
    trend.number(2, today);
    while (trend.row())
        result.ratingTrend.push_back({trend.text(0), trend.number(1), trend.real(2)});
    while (rows.row()) {
        result.days.push_back({rows.text(0), rows.text(1), int(rows.number(2)), int(rows.number(3))});
        auto& day = result.days.back();
        day.ratedCount = static_cast<int>(rows.number(6));
        day.ratedSolved = static_cast<int>(rows.number(7));
        // One reverse activity_day index seek per displayed date, including
        // snapshots before the quilt. Unrated/legacy snapshots retain real ratings.
        if (!rows.isNull(8))
            day.rating = rows.real(8);
        if (result.days.back().count > 0) {
            result.days.back().minimumRating = rows.real(4);
            result.days.back().maximumRating = rows.real(5);
        }
    }
    const auto records = streakRecords(today);
    result.streakBestEver = static_cast<int>(records.allTime);
    result.streakBest7 = static_cast<int>(records.week);
    result.streakBest30 = static_cast<int>(records.month);
    result.streakBest365 = static_cast<int>(records.year);
    if (result.streakBestEver > 0) {
        // Ties use the first date this score was reached, even outside the quilt.
        Statement date(db.handle(), "SELECT date('0001-01-01', '+' || (min(ended_day)-1) || ' days') "
                                    "FROM streak_runs WHERE score=?1");
        date.number(1, result.streakBestEver);
        if (date.row())
            result.streakBestEverDate = date.text(0);
    }
    // Only current standing records are marked, including ties. Aggregate the
    // visible range through the ended_day index; never load individual runs.
    Statement runs(db.handle(), "SELECT ended_day,max(score) FROM streak_runs "
                                "WHERE ended_day BETWEEN ?1 AND ?2 GROUP BY ended_day");
    runs.number(1, first);
    runs.number(2, today);
    while (runs.row()) {
        const auto ended = runs.number(0);
        auto& day = result.days.at(static_cast<size_t>(ended - first));
        day.streakScore = static_cast<int>(runs.number(1));
        if (day.streakScore <= 0)
            continue;
        if (day.streakScore == result.streakBestEver)
            day.streakRecord = StreakRecord::AllTime;
        else if (ended >= today - 364 && day.streakScore == result.streakBest365)
            day.streakRecord = StreakRecord::Year;
        else if (ended >= today - 29 && day.streakScore == result.streakBest30)
            day.streakRecord = StreakRecord::Month;
        else if (ended >= today - 6 && day.streakScore == result.streakBest7)
            day.streakRecord = StreakRecord::Week;
    }
    result.trim();
    return result;
}

ProgressStore::StreakRecords ProgressStore::streakRecords(int64_t today) const {
    Statement runs(db.handle(), "SELECT count(*),coalesce(max(score),0),"
                                "coalesce(max(CASE WHEN ended_day>=?1 THEN score END),0),"
                                "coalesce(max(CASE WHEN ended_day>=?2 THEN score END),0),"
                                "coalesce(max(CASE WHEN ended_day>=?3 THEN score END),0),"
                                "coalesce(max(CASE WHEN ended_day=?4 THEN score END),0) FROM streak_runs");
    runs.number(1, std::max<int64_t>(1, today - 6));
    runs.number(2, std::max<int64_t>(1, today - 29));
    runs.number(3, std::max<int64_t>(1, today - 364));
    runs.number(4, today);
    if (!runs.row())
        throw std::runtime_error("Missing Puzzle Streak statistics");
    return {static_cast<size_t>(runs.number(5)), static_cast<size_t>(runs.number(2)),
            static_cast<size_t>(runs.number(3)), static_cast<size_t>(runs.number(4)),
            static_cast<size_t>(runs.number(1)), runs.number(0) > 0};
}

std::optional<ProgressStore::ActiveStreak> ProgressStore::activeStreak() const {
    Statement active(db.handle(), "SELECT started_at,position,score FROM active_streak WHERE id=1");
    if (!active.row())
        return {};
    if (!active.isInteger(0) || !active.isInteger(1) || !active.isInteger(2) || active.number(0) < 0 ||
        active.number(1) < 0 || active.number(2) < 0 || active.number(2) > active.number(1))
        throw std::runtime_error("Malformed active Puzzle Streak");
    ActiveStreak result{active.number(0), size_t(active.number(1)), size_t(active.number(2)), {}};
    Statement puzzles(db.handle(), "SELECT position,puzzle_id FROM active_streak_puzzles ORDER BY position");
    while (puzzles.row()) {
        if (!puzzles.isInteger(0) || puzzles.number(0) != static_cast<int64_t>(result.puzzles.size()) ||
            puzzles.text(1).empty())
            throw std::runtime_error("Malformed Puzzle Streak sequence");
        result.puzzles.push_back(puzzles.text(1));
    }
    // position==size means the final entry was consumed; the constructor
    // recovers by finalizing. Anything beyond that is corruption.
    if (result.puzzles.empty() || result.position > result.puzzles.size())
        throw std::runtime_error("Incomplete active Puzzle Streak");
    return result;
}

void ProgressStore::startStreak(const std::vector<std::string>& puzzles) {
    if (puzzles.empty())
        throw std::runtime_error("Cannot start an empty Puzzle Streak");
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    db.exec("BEGIN IMMEDIATE");
    try {
        db.exec("DELETE FROM active_streak_puzzles; DELETE FROM active_streak");
        {
            Statement start(db.handle(), "INSERT INTO active_streak VALUES(1,?1,0,0)");
            start.number(1, now());
            start.row();
        }
        Statement insert(db.handle(), "INSERT INTO active_streak_puzzles VALUES(?1,?2)");
        for (size_t i = 0; i < puzzles.size(); ++i) {
            insert.reset();
            insert.number(1, static_cast<int64_t>(i));
            insert.text(2, puzzles[i]);
            insert.row();
        }
        db.exec("COMMIT");
    } catch (...) {
        sqlite3_exec(db.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void ProgressStore::recordStreakPuzzle(const std::string& puzzleId, bool solved, int64_t today, bool finish,
                                       StreakOutcome outcome, std::optional<int64_t> timestamp) {
    const auto attemptedAt = timestamp ? *timestamp : now();
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    db.exec("BEGIN IMMEDIATE");
    try {
        {
            Statement current(db.handle(), "SELECT p.puzzle_id FROM active_streak s JOIN active_streak_puzzles p "
                                           "ON p.position=s.position WHERE s.id=1");
            if (!current.row() || current.text(0) != puzzleId)
                throw std::runtime_error("Puzzle Streak position mismatch");
        }
        const bool first = isFirstAttempt(db.handle(), puzzleId);
        // Puzzle Streak is unrated, but clean first-ever solves still count
        // toward the calendar Day streak.
        const auto nextStreak = first && solved ? streak.solved(today) : streak;
        record(db.handle(), puzzleId, solved, attemptedAt);
        const auto rating = readPlayerRating(db.handle());
        appendActivity(db.handle(), puzzleId, solved, today, rating.rating, first, false, attemptedAt);
        if (solved) {
            db.exec("UPDATE active_streak SET position=position+1,score=score+1 WHERE id=1");
            if (sqlite3_changes(db.handle()) != 1)
                throw std::runtime_error("Missing active Puzzle Streak");
        }
        if (finish) {
            Statement run(db.handle(), "INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) "
                                       "SELECT started_at,?1,?2,score,?3 FROM active_streak WHERE id=1 AND score>0");
            run.number(1, attemptedAt);
            run.number(2, today);
            run.number(3, static_cast<int>(outcome));
            run.row();
            db.exec("DELETE FROM active_streak_puzzles; DELETE FROM active_streak");
        }
        writeDayStreakIfChanged(db.handle(), streak, nextStreak);
        db.exec("COMMIT");
        streak = nextStreak;
    } catch (...) {
        sqlite3_exec(db.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void ProgressStore::skipStreakPuzzle() {
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    Statement write(db.handle(), "UPDATE active_streak SET position=position+1 WHERE id=1");
    write.row();
    if (sqlite3_changes(db.handle()) != 1)
        throw std::runtime_error("Missing active Puzzle Streak");
}

void ProgressStore::finishStreak(int64_t today, StreakOutcome outcome, std::optional<int64_t> timestamp) {
    const auto endedAt = timestamp ? *timestamp : now();
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    db.exec("BEGIN IMMEDIATE");
    try {
        Statement run(db.handle(), "INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) "
                                   "SELECT started_at,?1,?2,score,?3 FROM active_streak WHERE id=1 AND score>0");
        run.number(1, endedAt);
        run.number(2, today);
        run.number(3, static_cast<int>(outcome));
        run.row();
        db.exec("DELETE FROM active_streak_puzzles; DELETE FROM active_streak; COMMIT");
    } catch (...) {
        sqlite3_exec(db.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

std::vector<PuzzleAttempt> ProgressStore::recentAttempts() const {
    // Reverse primary-key traversal is bounded even after clock rollback. Keep
    // events for missing catalog IDs, and never infer unknown legacy eligibility.
    Statement rows(db.handle(), "SELECT a.id,strftime('%Y-%m-%d',a.attempted_at,'unixepoch','localtime'),"
                                "a.puzzle_id,a.solved,p.rating,a.rated,p.themes,p.fen,p.moves FROM activity a "
                                "LEFT JOIN catalog.puzzles p ON p.id=a.puzzle_id ORDER BY a.id DESC LIMIT ?1");
    rows.number(1, recentAttemptLimit);
    std::vector<PuzzleAttempt> result;
    while (rows.row()) {
        PuzzleAttempt attempt;
        attempt.id = rows.number(0);
        attempt.date = rows.isNull(1) ? "--" : rows.text(1);
        attempt.puzzleId = rows.text(2);
        attempt.solved = rows.number(3) != 0;
        if (!rows.isNull(4))
            attempt.puzzleRating = static_cast<int>(rows.number(4));
        if (!rows.isNull(5))
            attempt.rated = rows.number(5) != 0;
        if (!rows.isNull(6))
            attempt.themes = rows.text(6);
        if (!rows.isNull(7) && !rows.isNull(8)) {
            Puzzle puzzle;
            puzzle.id = attempt.puzzleId;
            puzzle.fen = rows.text(7);
            std::istringstream moves(rows.text(8));
            for (std::string move; moves >> move;)
                puzzle.moves.push_back(move);
            try {
                validatePuzzle(puzzle);
                attempt.startingBoard = Session(puzzle).board;
                attempt.setupMove = puzzle.moves.front();
            } catch (const std::runtime_error&) { /* Invalid catalog content leaves the preview empty. */
            } catch (const std::logic_error&) {   /* Keep history available even for malformed puzzles. */
            }
        }
        result.push_back(std::move(attempt));
    }
    return result;
}

PuzzlePerformance ProgressStore::performance(int64_t now) const {
    // Stream confirmed rated attempts joined by stable ID. Memory is bounded by
    // theme count, not puzzle count; retries and unknown legacy events do not
    // contribute. The partial date index bounds history reads to rated events in
    // the window; catalog IDs are indexed. Read theme text to avoid a tag-table scan.
    Statement rows(db.handle(), "SELECT a.attempted_at,a.solved,p.rating,p.themes FROM activity a "
                                "JOIN catalog.puzzles p ON p.id=a.puzzle_id "
                                "WHERE a.rated=1 AND a.attempted_at>?1 AND a.attempted_at<=?2");
    auto cutoff = [now](int days) {
        const int64_t span = int64_t(days) * 86400;
        return now < INT64_MIN + span ? INT64_MIN : now - span;
    };
    rows.number(1, cutoff(90));
    rows.number(2, now);
    std::array<ThemePerformance, performanceDays.size()> overall{};
    std::array<std::map<std::string, ThemePerformance>, performanceDays.size()> totals;
    while (rows.row()) {
        std::istringstream tokens(rows.text(3));
        std::vector<std::string> themes;
        for (std::string tag; tokens >> tag;)
            if (performanceTheme(tag) && std::find(themes.begin(), themes.end(), tag) == themes.end())
                themes.push_back(tag);
        for (size_t i = 0; i < performanceDays.size(); ++i) {
            if (rows.number(0) <= cutoff(performanceDays[i]))
                continue;
            ++overall[i].count;
            overall[i].solved += static_cast<int>(rows.number(1));
            overall[i].averageRating += rows.real(2);
            for (const auto& tag : themes) {
                auto& total = totals[i][tag];
                total.theme = tag;
                ++total.count;
                total.solved += static_cast<int>(rows.number(1));
                total.averageRating += rows.real(2);
            }
        }
    }
    PuzzlePerformance result;
    int previousCount = 0;
    for (size_t i = 0; i < performanceDays.size(); ++i) {
        auto& total = overall[i];
        if (total.count <= previousCount)
            continue;
        previousCount = total.count;
        total.averageRating /= total.count;
        PerformancePeriod period{performanceDays[i], total.count, {}, total};
        for (auto& entry : totals[i]) {
            auto& total = entry.second;
            total.averageRating /= total.count;
            period.themes.push_back(std::move(total));
        }
        period.selectAxes();
        result.periods.push_back(std::move(period));
    }
    return result;
}

PlayerRating ProgressStore::playerRating() const {
    return readPlayerRating(db.handle());
}

void ProgressStore::recordRated(const std::string& puzzleId, bool solved, double puzzleRating,
                                std::optional<int64_t> day, bool ratingEligible, std::optional<int64_t> timestamp) {
    const auto attemptedAt = timestamp ? *timestamp : now();
    const auto today = day ? *day : localDay(attemptedAt);
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    db.exec("BEGIN IMMEDIATE");
    try {
        const bool first = isFirstAttempt(db.handle(), puzzleId);
        const bool rated = first && ratingEligible;
        // Only clean, rated successes count toward Day streak in regular play.
        const auto nextStreak = rated && solved ? streak.solved(today) : streak;
        auto rating = readPlayerRating(db.handle());
        if (rated) {
            const auto lastRatedAt = readLastRatedAt(db.handle());
            rating = rating.updated(puzzleRating, solved,
                                    lastRatedAt ? PlayerRating::inactivitySeconds(*lastRatedAt, attemptedAt) : 0);
            Statement write(
                db.handle(),
                "UPDATE player_state SET rating=?1,rd=?2,volatility=?3,calibrating=?4,last_rated_at=?5 WHERE id=1");
            write.real(1, rating.rating);
            write.real(2, rating.rd);
            write.real(3, rating.volatility);
            write.number(4, rating.calibrating);
            write.number(5, attemptedAt);
            write.row();
        }
        record(db.handle(), puzzleId, solved, attemptedAt);
        appendActivity(db.handle(), puzzleId, solved, today, rating.rating, first, rated, attemptedAt);
        writeDayStreakIfChanged(db.handle(), streak, nextStreak);
        db.exec("COMMIT");
        streak = nextStreak; // Publish cached state only after the entire attempt commits.
    } catch (...) {
        sqlite3_exec(db.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void ProgressStore::markSeen(const std::string& puzzleId, std::optional<std::string> selection) {
    auto writer = openWriter();
    auto& db = writer ? *writer : this->db;
    if (selection)
        db.exec("BEGIN IMMEDIATE");
    try {
        {
            Statement statement(
                db.handle(),
                "INSERT INTO progress VALUES "
                "(?1, ?2, 0, 0, NULL) ON CONFLICT(puzzle_id) DO NOTHING");
            statement.text(1, puzzleId);
            statement.number(2, now());
            statement.row();
        }
        if (selection) {
            Statement active(db.handle(), "UPDATE player_state SET selection=?1,puzzle_id=?2 WHERE id=1 "
                                          "AND (selection IS NULL OR selection<>?1 OR puzzle_id<>?2)");
            active.text(1, *selection);
            active.text(2, puzzleId);
            active.row();
            db.exec("COMMIT");
        }
    } catch (...) {
        if (selection)
            sqlite3_exec(db.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

void ProgressStore::record(sqlite3* writer, const std::string& puzzleId, bool solved, int64_t timestamp) {
    // One atomic statement/transaction per attempt, not per move or input event.
    Statement statement(
        writer, "INSERT INTO progress VALUES "
                "(?1, ?3, 1, ?2, ?3) "
                "ON CONFLICT(puzzle_id) DO UPDATE SET attempts=attempts+1, successes=successes+excluded.successes, "
                "last_attempt=excluded.last_attempt");
    statement.text(1, puzzleId);
    statement.number(2, solved);
    statement.number(3, timestamp);
    statement.row();
}

struct PuzzleStore::PickerIndex {
    explicit PickerIndex(sqlite3* db);
    void select(sqlite3* db, const std::vector<std::string>& themes);
    int64_t count(double minimum, double maximum, bool allThemes = false) const;
    void validate(sqlite3* db, int64_t puzzleCount) const;

  private:
    static constexpr int maxRating = 4000;
    static constexpr size_t cacheBudget = 2 * 1024 * 1024, maxCachedThemes = 16;
    std::array<size_t, maxRating + 2> offsets{};
    using Bits = std::vector<unsigned char>;
    Bits unionBits;
    std::vector<std::string> selected;
    std::list<std::pair<std::string, std::string>> recent;

    size_t bitmapSize() const { return (offsets.back() + 7) / 8; }
    std::string_view checkedBitmap(const Statement& row, int column) const;
    static size_t popcount(const Bits& bits, size_t first, size_t end);
};

PuzzleStore::PuzzleStore(ProgressStore& progress, const std::string& catalog, const PuzzleFilter& selection)
    : db(progress.handle()), filter(selection), catalogIdentity(readOnlyUri(catalog)) {
    const auto& saved = progress.puzzleSelection();
    if (!filter.explicitRatingRange && filter.minimum == 0 && filter.maximum == 4000) {
        filter.minimum = saved.minimum;
        filter.maximum = saved.maximum;
    }
    if (!filter.explicitThemes && filter.themes.empty())
        filter.themes = saved.themes;
    setThemes(filter.themes);
    if (filter.minimum < 0 || filter.maximum > 4000 || filter.minimum > filter.maximum)
        throw std::runtime_error("Invalid rating interval (expected 0..4000)");
    {
        Statement attach(db, "ATTACH DATABASE ?1 AS catalog");
        attach.text(1, catalogIdentity);
        attach.row();
    }
    try {
        if (sqlite3_db_readonly(db, "catalog") != 1)
            throw std::runtime_error("Catalog must be read-only");
        auto setting = [&](const char* sql) {
            Statement statement(db, sql);
            statement.row();
            return statement.number(0);
        };
        if (setting("PRAGMA catalog.application_id") != catalogId ||
            setting("PRAGMA catalog.user_version") != schemaVersion)
            throw std::runtime_error(
                "Unsupported puzzle catalog (expected v4); rebuild or use tools/upgrade_puzzle_db.py");
        Statement randomShape(db,
                              "SELECT random_order,puzzle_key FROM catalog.puzzles INDEXED BY puzzles_random LIMIT 0");
        Statement streakShape(
            db,
            "SELECT streak_band,random_order,puzzle_key FROM catalog.puzzles INDEXED BY puzzles_streak_band LIMIT 0");
        Statement ratingShape(db, "SELECT rating,puzzle_count FROM catalog.picker_ratings LIMIT 0");
        Statement bitmapShape(db, "SELECT theme,bits FROM catalog.picker_themes LIMIT 0");
        if (sqlite3_exec(db, "PRAGMA catalog.cache_size=-4096; PRAGMA catalog.mmap_size=0", nullptr, nullptr,
                         nullptr) != SQLITE_OK)
            throw std::runtime_error("Cannot configure puzzle catalog cache");
    } catch (...) {
        sqlite3_exec(db, "DETACH DATABASE catalog", nullptr, nullptr, nullptr);
        throw;
    }
}

std::string PuzzleStore::selectionSql(std::optional<PuzzleCursor> after) const {
    const bool orderedId = filter.order == PuzzleOrder::Id;
    const bool orderedRating = ratingOrdered(filter);
    const bool singletonTheme = !orderedId && filter.themes.size() == 1;
    const std::string rating = singletonTheme ? "t.rating" : "p.rating";
    const std::string key = singletonTheme ? "t.puzzle_key" : "p.puzzle_key";
    std::string sql = "SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes," + rating + " FROM ";
    sql += singletonTheme ? "catalog.puzzle_themes t JOIN catalog.puzzles p ON p.puzzle_key=t.puzzle_key"
                          : "catalog.puzzles p";
    // Do not add a redundant all-ratings predicate to insertion-key browsing:
    // older target SQLite versions can choose the rating index and sort 100K rows.
    if (orderedId) {
        sql += " WHERE p.id>?5";
        // Unary + deliberately prevents choosing the rating index and sorting
        // the catalog: ID browsing seeks the existing UNIQUE(id) index instead.
        if (filter.minimum != 0 || filter.maximum != 4000)
            sql += " AND +p.rating BETWEEN ?1 AND ?2";
    } else {
        sql += orderedRating ? " WHERE " + rating + " BETWEEN ?1 AND ?2" : " WHERE 1";
        if (singletonTheme)
            sql += " AND t.theme=?10";
    }
    if (filter.attempted != AttemptFilter::All) {
        sql += filter.attempted == AttemptFilter::Unattempted ? " AND NOT EXISTS (" : " AND EXISTS (";
        sql += "SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id AND s.attempts>0)";
    }
    if (!singletonTheme)
        sql += themesSql(filter);
    if (filter.seen != SeenFilter::All) {
        sql += filter.seen == SeenFilter::Unseen ? " AND NOT EXISTS (" : " AND EXISTS (";
        sql += "SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id)";
    }
    if (orderedId)
        return sql + " ORDER BY p.id LIMIT 1";
    if (orderedRating && after)
        sql += " AND (" + rating + "," + key + ") > (?4,?5)";
    else if (!orderedRating)
        sql += " AND " + key + ">?5";
    sql += " ORDER BY " + (orderedRating ? rating + "," : "") + key + " LIMIT 1";
    return sql;
}

std::optional<PuzzleRecord> PuzzleStore::next(std::optional<PuzzleCursor> after, bool wrap) {
    skipped = 0;
    const auto boundary = after;
    bool wrapped = false;
    auto finish = [&](std::optional<PuzzleRecord> result) {
        if (skipped > 5)
            std::cerr << "Skipped " << skipped << " invalid puzzles; further row details suppressed\n";
        return result;
    };
    for (;;) {
        Statement statement(db, selectionSql(after));
        bindSelection(statement, filter, after);
        // SQLite schema, I/O and corruption errors from row() propagate normally.
        if (!statement.row()) {
            if (boundary && wrap && !wrapped) {
                wrapped = true;
                after = {};
                continue;
            }
            return finish({});
        }
        // Advance using the actual ORDER BY columns even if puzzle content is bad.
        const PuzzleCursor candidate{statement.number(0), ratingOrdered(filter) ? statement.real(6) : 0,
                                     filter.order == PuzzleOrder::Id ? statement.text(1) : ""};
        if (wrapped && (filter.order == PuzzleOrder::Id ? candidate.id > boundary->id
                        : ratingOrdered(filter)
                            ? std::tie(candidate.rating, candidate.key) > std::tie(boundary->rating, boundary->key)
                            : candidate.key > boundary->key))
            return finish({});
        try {
            return finish(readPuzzle(statement));
        } catch (const InvalidPuzzle& error) {
            ++skipped;
            if (skipped <= 5)
                std::cerr << "Skipping invalid puzzle key=" << candidate.key << ": " << error.what() << '\n';
        }
        after = candidate;
    }
}

std::optional<PuzzleRecord> PuzzleStore::random(std::optional<PuzzleCursor> after) {
    skipped = 0;
    int64_t pivot;
    {
        Statement pick(db, "SELECT random() & 9223372036854775807");
        if (!pick.row())
            throw std::runtime_error("Missing random pivot");
        pivot = pick.number(0);
    }
    auto finish = [&](std::optional<PuzzleRecord> result) {
        if (skipped > 5)
            std::cerr << "Skipped " << skipped << " invalid puzzles; further row details suppressed\n";
        return result;
    };
    // Seek after a fresh pivot, then wrap through the disjoint <= pivot range.
    // Tuple cursors handle tied shuffle values and skip invalid content once.
    for (bool wrapped : {false, true}) {
        std::optional<std::pair<int64_t, int64_t>> cursor;
        for (;;) {
            Statement row(db, randomSql(filter, bool(after), wrapped, bool(cursor)));
            bindThemes(row, filter);
            row.number(1, pivot);
            row.number(2, filter.minimum);
            row.number(3, filter.maximum);
            if (after)
                row.text(4, after->id);
            if (cursor) {
                row.number(6, cursor->first);
                row.number(7, cursor->second);
            }
            if (!row.row())
                break;
            if (!row.isInteger(7) || row.number(7) < 0)
                throw std::runtime_error("Malformed catalog shuffle key");
            cursor = std::make_pair(row.number(7), row.number(0));
            try {
                return finish(readPuzzle(row));
            } catch (const InvalidPuzzle& error) {
                if (++skipped <= 5)
                    std::cerr << "Skipping invalid puzzle key=" << cursor->second << ": " << error.what() << '\n';
            }
        }
    }
    return finish({});
}

std::optional<PuzzleRecord> PuzzleStore::select(std::optional<PuzzleCursor> after, double target, SelectionMode mode) {
    if (!filter.adaptive)
        return next(after);
    if (mode == SelectionMode::Random)
        return random(after);
    skipped = 0;
    // Keep the actual SQL numeric rating for traversal, even if malformed
    // content has a fractional value in an INTEGER-affinity catalog column.
    struct RatingCursor {
        int64_t key;
        double rating;
    };
    std::optional<RatingCursor> aboveCursor, belowCursor;
    auto finish = [&](std::optional<PuzzleRecord> result) {
        if (skipped > 5)
            std::cerr << "Skipped " << skipped << " invalid puzzles; further row details suppressed\n";
        return result;
    };
    for (;;) {
        Statement row(db,
                      adaptiveSql(filter, bool(after), bool(aboveCursor), bool(belowCursor), target > filter.maximum));
        bindThemes(row, filter);
        row.number(1, filter.minimum);
        row.number(2, filter.maximum);
        row.real(3, target);
        if (after)
            row.text(4, after->id);
        if (aboveCursor) {
            row.real(6, aboveCursor->rating);
            row.number(7, aboveCursor->key);
        }
        if (belowCursor) {
            row.real(8, belowCursor->rating);
            row.number(9, belowCursor->key);
        }
        bool found = false;
        while (row.row()) {
            found = true;
            const RatingCursor candidate{row.number(0), row.real(6)};
            try {
                return finish(readPuzzle(row));
            } catch (const InvalidPuzzle& error) {
                if (++skipped <= 5)
                    std::cerr << "Skipping invalid puzzle key=" << candidate.key << ": " << error.what() << '\n';
            }
            // If an entire randomized window is invalid, seek past exactly those
            // rows on each side. No growing exclusion list or repeated bad draws.
            auto& cursor = candidate.rating >= target ? aboveCursor : belowCursor;
            if (!cursor || (candidate.rating >= target
                                ? std::tie(candidate.rating, candidate.key) > std::tie(cursor->rating, cursor->key)
                                : std::tie(candidate.rating, candidate.key) < std::tie(cursor->rating, cursor->key)))
                cursor = candidate;
        }
        if (!found)
            return finish({});
    }
}

std::optional<PuzzleRecord> PuzzleStore::selectRegular(std::optional<PuzzleCursor> after, double target,
                                                       SelectionMode mode) {
    exhausted_ = false;
    auto result = select(after, target, mode);
    if (result || !filter.adaptive || filter.attempted != AttemptFilter::Unattempted)
        return result;
    if (after)
        result = select({}, target, mode);
    if (result)
        return result;
    // Retry the same pool using the indexed random traversal, including retries.
    const auto saved = filter.attempted;
    filter.attempted = AttemptFilter::All;
    try {
        result = random({});
    } catch (...) {
        filter.attempted = saved;
        throw;
    }
    filter.attempted = saved;
    exhausted_ = bool(result);
    return result;
}

std::optional<std::string> PuzzleStore::selectionKey() const {
    if (!filter.adaptive)
        return {};
    std::string themeKey;
    for (const auto& theme : filter.themes)
        themeKey += "\n" + std::to_string(theme.size()) + ":" + theme;
    return catalogIdentity + "\n" + std::to_string(filter.minimum) + ":" + std::to_string(filter.maximum) + ":" +
           std::to_string(int(filter.seen)) + ":" + themeKey;
}

std::optional<PuzzleRecord> PuzzleStore::restore() {
    skipped = 0;
    const auto key = selectionKey();
    if (!key)
        return {};
    // Resume the shown unattempted puzzle instead of rerolling on launch. A
    // completed/failed puzzle is no longer resumable. Seen-only visits still are.
    std::string sql = "SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes,p.rating "
                      "FROM main.player_state a JOIN catalog.puzzles p ON p.id=a.puzzle_id "
                      "WHERE a.id=1 AND a.selection=?1 AND p.rating BETWEEN ?2 AND ?3 "
                      "AND NOT EXISTS (SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id AND s.attempts>0)";
    sql += themesSql(filter);
    Statement row(db, sql);
    bindThemes(row, filter);
    row.text(1, *key);
    row.number(2, filter.minimum);
    row.number(3, filter.maximum);
    if (!row.row())
        return {};
    try {
        return readPuzzle(row);
    } catch (const InvalidPuzzle& error) {
        skipped = 1;
        std::cerr << "Skipping invalid active puzzle: " << error.what() << '\n';
        return {};
    }
}

std::optional<PuzzleRecord> PuzzleStore::find(const std::string& id) {
    Statement row(db, "SELECT puzzle_key,id,fen,moves,rating,themes,rating FROM catalog.puzzles WHERE id=?1");
    row.text(1, id);
    if (!row.row())
        return {};
    try {
        return readPuzzle(row);
    } catch (const InvalidPuzzle& error) {
        std::cerr << "Skipping invalid review puzzle " << id << ": " << error.what() << '\n';
        return {};
    }
}

std::vector<PuzzleRecord> PuzzleStore::selectStreak() {
    int64_t pivot;
    {
        Statement pick(db, "SELECT random() & 9223372036854775807");
        if (!pick.row())
            throw std::runtime_error("Missing Puzzle Streak random pivot");
        pivot = pick.number(0);
    }
    struct Candidate {
        PuzzleRecord record;
        int64_t random;
    };
    std::vector<Candidate> candidates;
    skipped = 0;
    bool started = false;
    // Filtering the global shuffle to one band gives this same indexed order.
    // Fill each band once: no availability probes or reads from full/other bands.
    for (size_t band = 0; band < std::size(streakBands); ++band) {
        size_t count = 0;
        for (bool wrapped : {false, true}) {
            Statement rows(db, "SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes,p.rating,p.random_order "
                               "FROM catalog.puzzles p INDEXED BY puzzles_streak_band WHERE p.streak_band=?1 "
                               "AND p.random_order" +
                                   std::string(wrapped ? "<=?2" : ">?2") + " ORDER BY p.random_order,p.puzzle_key");
            rows.number(1, int64_t(band));
            rows.number(2, pivot);
            while (count < streakBands[band].count && rows.row()) {
                if (!rows.isInteger(7) || rows.number(7) < 0)
                    throw std::runtime_error("Malformed catalog shuffle key");
                try {
                    auto record = readPuzzle(rows);
                    if (streakBand(record.cursor.rating) != int(band))
                        throw std::runtime_error("Inconsistent catalog streak band; rebuild or upgrade the catalog");
                    candidates.push_back({std::move(record), rows.number(7)});
                    ++count;
                } catch (const InvalidPuzzle& error) {
                    if (++skipped <= 5)
                        std::cerr << "Skipping invalid Puzzle Streak candidate: " << error.what() << '\n';
                }
            }
            if (count == streakBands[band].count)
                break;
        }
        if (!started && count == 0)
            continue;
        started = true;
        if (count < streakBands[band].count)
            break;
    }
    if (skipped > 5)
        std::cerr << "Skipped " << skipped << " invalid puzzles; further row details suppressed\n";
    auto randomLess = [pivot](int64_t a, int64_t b) {
        const bool aAfter = a > pivot, bAfter = b > pivot;
        return aAfter != bAfter ? aAfter : a < b;
    };
    std::sort(candidates.begin(), candidates.end(), [&](const Candidate& a, const Candidate& b) {
        if (a.record.cursor.rating != b.record.cursor.rating)
            return a.record.cursor.rating < b.record.cursor.rating;
        if (a.random == b.random)
            return a.record.cursor.key < b.record.cursor.key;
        return randomLess(a.random, b.random);
    });
    std::vector<PuzzleRecord> result;
    result.reserve(candidates.size());
    for (auto& candidate : candidates)
        result.push_back(std::move(candidate.record));
    return result;
}

std::vector<std::string> PuzzleStore::queryPlan(std::optional<PuzzleCursor> after, SelectionMode mode) const {
    if (filter.adaptive) {
        std::vector<std::string> result;
        Statement statement(db, "EXPLAIN QUERY PLAN " + (mode == SelectionMode::Random
                                                             ? randomSql(filter, bool(after))
                                                             : adaptiveSql(filter, bool(after), false, false)));
        while (statement.row())
            result.push_back(statement.text(3));
        return result;
    }
    Statement statement(db, "EXPLAIN QUERY PLAN " + selectionSql(after));
    bindSelection(statement, filter, after);
    std::vector<std::string> result;
    while (statement.row())
        result.push_back(statement.text(3));
    return result;
}

void PuzzleStore::setThemes(std::vector<std::string> themes) {
    std::sort(themes.begin(), themes.end());
    themes.erase(std::unique(themes.begin(), themes.end()), themes.end());
    filter.themes = std::move(themes);
}

void PuzzleStore::setRatingRange(int minimum, int maximum) {
    if (minimum < 0 || maximum > 4000 || minimum > maximum)
        throw std::runtime_error("Invalid rating interval (expected 0..4000)");
    filter.minimum = minimum;
    filter.maximum = maximum;
}

std::vector<std::string> PuzzleStore::availableThemes() const {
    std::vector<std::string> result;
    std::string after;
    // One seek per distinct token through the theme-leading primary key.
    for (;;) {
        Statement row(db, "SELECT theme FROM catalog.puzzle_themes WHERE theme>?1 ORDER BY theme LIMIT 1");
        row.text(1, after);
        if (!row.row())
            return result;
        after = row.text(0);
        result.push_back(after);
    }
}

PuzzleStore::PickerIndex::PickerIndex(sqlite3* db) {
    Statement rows(db, "SELECT rating,puzzle_count FROM catalog.picker_ratings ORDER BY rating");
    int next = 0;
    size_t total = 0;
    while (rows.row()) {
        const auto rating = rows.number(0), count = rows.number(1);
        if (!rows.isInteger(0) || !rows.isInteger(1) || rating < next || rating > maxRating || count <= 0 ||
            uint64_t(count) > std::numeric_limits<size_t>::max() - total - 7)
            throw std::runtime_error("Malformed picker rating counts");
        while (next <= rating)
            offsets[next++] = total;
        total += size_t(count);
    }
    while (next <= maxRating + 1)
        offsets[next++] = total;
    if (!total || bitmapSize() > size_t(sqlite3_limit(db, SQLITE_LIMIT_LENGTH, -1)))
        throw std::runtime_error("Invalid picker index size");
}

std::string_view PuzzleStore::PickerIndex::checkedBitmap(const Statement& row, int column) const {
    const auto bits = row.blob(column);
    const auto used = offsets.back() % 8;
    if (bits.size() != bitmapSize() || (used && (static_cast<unsigned char>(bits.back()) >> used)))
        throw std::runtime_error("Malformed catalog picker bitmap");
    return bits;
}

void PuzzleStore::PickerIndex::select(sqlite3* db, const std::vector<std::string>& themes) {
    if (selected == themes)
        return;
    if (themes.empty()) {
        selected.clear();
        unionBits.clear();
        return;
    }
    // An addition can extend the last union. Removal must rebuild it: a bit
    // from the removed theme may still be present in another selected theme.
    const bool adding = !selected.empty() && std::includes(themes.begin(), themes.end(), selected.begin(), selected.end());
    Bits next = adding ? unionBits : Bits(bitmapSize());
    const auto merge = [&](std::string_view bits) {
        for (size_t i = 0; i < bits.size(); ++i)
            next[i] |= static_cast<unsigned char>(bits[i]);
    };
    for (const auto& theme : themes) {
        if (adding && std::binary_search(selected.begin(), selected.end(), theme))
            continue;
        const auto cached = std::find_if(recent.begin(), recent.end(), [&](const auto& entry) {
            return entry.first == theme;
        });
        if (cached != recent.end()) {
            merge(cached->second);
            recent.splice(recent.begin(), recent, cached);
            continue;
        }
        Statement row(db, "SELECT bits FROM catalog.picker_themes WHERE theme=?1");
        row.text(1, theme);
        if (!row.row()) {
            Statement known(db, "SELECT 1 FROM catalog.puzzle_themes WHERE theme=?1 LIMIT 1");
            known.text(1, theme);
            if (known.row())
                throw std::runtime_error("Missing catalog picker bitmap for " + theme);
            continue; // An unknown token is a valid empty match.
        }
        const auto bits = checkedBitmap(row, 0);
        merge(bits);
        if (bits.size() <= cacheBudget) {
            while (recent.size() >= maxCachedThemes || recent.size() >= cacheBudget / bits.size())
                recent.pop_back();
            recent.emplace_front(theme, bits);
        }
    }
    selected = themes;
    unionBits = std::move(next);
}

size_t PuzzleStore::PickerIndex::popcount(const Bits& bits, size_t first, size_t end) {
    size_t count = 0;
    const auto bit = [&](size_t pos) { return (bits[pos / 8] >> (pos % 8)) & 1; };
    while (first < end && first % 8)
        count += bit(first++);
    while (first < end && end % 8)
        count += bit(--end);
    size_t byte = first / 8;
    const size_t stop = end / 8;
    while (byte + sizeof(uint64_t) <= stop) {
        uint64_t word;
        std::memcpy(&word, bits.data() + byte, sizeof(word));
        count += std::bitset<64>(word).count();
        byte += sizeof(word);
    }
    while (byte < stop)
        count += std::bitset<8>(bits[byte++]).count();
    return count;
}

int64_t PuzzleStore::PickerIndex::count(double minimum, double maximum, bool allThemes) const {
    const double low = std::ceil(std::max(0.0, minimum));
    const double high = std::floor(std::min(double(maxRating), maximum));
    if (low > high)
        return 0;
    const size_t first = offsets[size_t(low)], end = offsets[size_t(high) + 1];
    return allThemes || selected.empty() ? end - first : popcount(unionBits, first, end);
}

PuzzleStore::PickerIndex& PuzzleStore::pickerIndex() const {
    if (!pickerIndex_)
        pickerIndex_ = std::make_unique<PickerIndex>(db);
    return *pickerIndex_;
}

void PuzzleStore::PickerIndex::validate(sqlite3* db, int64_t puzzleCount) const {
    if (offsets.back() != uint64_t(puzzleCount))
        throw std::runtime_error("Picker index puzzle count differs from catalog");
    Statement ratings(db, "SELECT rating,count(*) FROM catalog.puzzles GROUP BY rating");
    while (ratings.row()) {
        const auto rating = ratings.number(0);
        if (count(rating, rating, true) != ratings.number(1))
            throw std::runtime_error("Picker rating counts differ from catalog");
    }
    // Offline only: independently rebuild one theme at a time from rating/key
    // ranks and compare bytes, which also detects swapped bits with equal totals.
    Statement memberships(db,
        "WITH ranked AS (SELECT puzzle_key,rating,row_number() OVER (ORDER BY rating,puzzle_key)-1 AS pos "
        "FROM catalog.puzzles) SELECT t.theme,t.rating,r.rating,r.pos FROM catalog.puzzle_themes t "
        "LEFT JOIN ranked r ON r.puzzle_key=t.puzzle_key ORDER BY t.theme,t.rating,t.puzzle_key");
    Statement bitmaps(db, "SELECT theme,bits FROM catalog.picker_themes ORDER BY theme");
    bool hasMember = memberships.row();
    Bits expected(bitmapSize());
    while (bitmaps.row()) {
        const auto theme = bitmaps.text(0);
        const auto bits = checkedBitmap(bitmaps, 1);
        if (!hasMember || memberships.text(0) != theme)
            throw std::runtime_error("Picker theme tokens differ from catalog");
        std::fill(expected.begin(), expected.end(), 0);
        do {
            if (!memberships.isInteger(3) || !memberships.isInteger(1) || memberships.number(1) != memberships.number(2))
                throw std::runtime_error("Invalid catalog theme membership");
            const auto pos = size_t(memberships.number(3));
            expected[pos / 8] |= 1u << (pos % 8);
            hasMember = memberships.row();
        } while (hasMember && memberships.text(0) == theme);
        if (std::memcmp(expected.data(), bits.data(), bits.size()) != 0)
            throw std::runtime_error("Picker bitmap membership differs from catalog: " + theme);
    }
    if (hasMember)
        throw std::runtime_error("Missing catalog picker bitmap");
}

namespace {
struct PickerHistoryQueries {
    explicit PickerHistoryQueries(const PuzzleFilter& filter) {
        const auto matchThemes = themesSql(filter);
        if (filter.seen == SeenFilter::All) {
            // Start from progress and seek stable catalog IDs, not the other way around.
            attemptCount = "SELECT count(*) FROM main.progress s CROSS JOIN catalog.puzzles p "
                           "WHERE s.attempts>0 AND p.id=s.puzzle_id AND p.rating BETWEEN ?1 AND ?2" + matchThemes;
        } else {
            ratingRows += std::string(filter.seen == SeenFilter::Seen ? " AND EXISTS (" : " AND NOT EXISTS (") +
                          "SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id)";
            filteredRows = ratingRows + matchThemes;
        }
    }

    std::string ratingRows = " FROM catalog.puzzles p WHERE p.rating BETWEEN ?1 AND ?2";
    std::string filteredRows, attemptCount;
    const std::string attempted = "EXISTS (SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id AND s.attempts>0)";
};

int64_t rangeCount(sqlite3* db, const std::string& query, double low, double high, const PuzzleFilter* filter = nullptr) {
    Statement rows(db, query);
    rows.real(1, low);
    rows.real(2, high);
    if (filter)
        bindThemes(rows, *filter);
    rows.row();
    return rows.number(0);
}
} // namespace

PuzzleDatabaseStats PuzzleStore::statistics(std::optional<double> nearbyRating) const {
    const PickerHistoryQueries queries(filter);
    PuzzleDatabaseStats result;
    if (filter.seen == SeenFilter::All) {
        auto& index = pickerIndex();
        index.select(db, filter.themes);
        result.total = index.count(filter.minimum, filter.maximum);
        result.themeSelected = filter.minimum == 0 && filter.maximum == 4000 ? result.total : index.count(0, 4000);
        result.ratingSelected = filter.themeFiltered() ? index.count(filter.minimum, filter.maximum, true) : result.total;
        result.attempted = rangeCount(db, queries.attemptCount, filter.minimum, filter.maximum, &filter);
    } else {
        // Explicit seen/unseen counts depend on live history, so cannot use a catalog-only total.
        Statement totals(db, "SELECT count(*),coalesce(sum(" + queries.attempted + "),0)" + queries.filteredRows);
        totals.number(1, filter.minimum);
        totals.number(2, filter.maximum);
        bindThemes(totals, filter);
        totals.row();
        result.total = totals.number(0);
        result.attempted = totals.number(1);
        result.themeSelected = filter.minimum == 0 && filter.maximum == 4000 ? result.total
            : rangeCount(db, "SELECT count(*)" + queries.filteredRows, 0, 4000, &filter);
        result.ratingSelected = !filter.themeFiltered() ? result.total
            : rangeCount(db, "SELECT count(*)" + queries.ratingRows, filter.minimum, filter.maximum);
    }
    if (nearbyRating)
        result.availableNearby = availableNearby(*nearbyRating);
    return result;
}

int64_t PuzzleStore::availableNearby(double userRating) const {
    const double low = std::max(double(filter.minimum), userRating - 50);
    const double high = std::min(double(filter.maximum), userRating + 50);
    if (low > high)
        return 0;
    const PickerHistoryQueries queries(filter);
    if (filter.seen != SeenFilter::All)
        return rangeCount(db, "SELECT count(*)" + queries.filteredRows + " AND NOT " + queries.attempted, low, high, &filter);
    auto& index = pickerIndex();
    index.select(db, filter.themes);
    return index.count(low, high) - rangeCount(db, queries.attemptCount, low, high, &filter);
}

PuzzleStore::~PuzzleStore() {
    sqlite3_exec(db, "DETACH DATABASE catalog", nullptr, nullptr, nullptr);
}

int64_t PuzzleStore::validateAll() {
    Statement statement(db, "SELECT puzzle_key,id,fen,moves,rating,themes,rating,random_order,streak_band FROM "
                            "catalog.puzzles ORDER BY puzzle_key");
    int64_t count = 0;
    while (statement.row()) {
        if (!statement.isInteger(7) || statement.number(7) < 0)
            throw std::runtime_error("Malformed catalog shuffle key");
        const auto record = readPuzzle(statement);
        if (!statement.isInteger(8) || statement.number(8) != streakBand(record.cursor.rating))
            throw std::runtime_error("Inconsistent catalog streak band; rebuild or upgrade the catalog");
        ++count;
    }
    if (!count)
        throw std::runtime_error("Empty puzzle catalog");
    pickerIndex().validate(db, count);
    return count;
}

std::string defaultProgressPath() {
    auto env = [](const char* name) -> std::string {
        const auto* value = std::getenv(name);
        return value ? value : "";
    };
    std::filesystem::path root;
    if (!env("USERDATA_PATH").empty())
        root = std::filesystem::path(env("USERDATA_PATH")) / "PocketChess";
    else if (!env("SHARED_USERDATA_PATH").empty())
        root = std::filesystem::path(env("SHARED_USERDATA_PATH")) / "PocketChess";
    else if (!env("XDG_DATA_HOME").empty())
        root = std::filesystem::path(env("XDG_DATA_HOME")) / "pocket-chess";
    else {
        if (env("HOME").empty())
            throw std::runtime_error("Set --progress FILE, USERDATA_PATH, or HOME for progress storage");
#ifdef __APPLE__
        root = std::filesystem::path(env("HOME")) / "Library/Application Support/PocketChess";
#else
        root = std::filesystem::path(env("HOME")) / ".local/share/pocket-chess";
#endif
    }
    // Resolve only. PuzzleController creates directories inside its warned
    // session-only fallback boundary, including for the default history path.
    return (root / "progress.sqlite3").string();
}
} // namespace pocket

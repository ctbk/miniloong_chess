#include "database.hpp"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <map>

namespace fs = std::filesystem;
using namespace pocket;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int integer(sqlite3* db, const char* sql) {
    sqlite3_stmt* statement = nullptr;
    check(sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) == SQLITE_OK, "Prepare assertion");
    const int step = sqlite3_step(statement);
    const int result = sqlite3_column_int(statement, 0);
    sqlite3_finalize(statement);
    check(step == SQLITE_ROW, "Read assertion");
    return result;
}
int writableHandles(const fs::path& path) {
    struct stat target{};
    if (stat(path.c_str(), &target) != 0) return 0;
    int count = 0;
    // /dev/fd is available on both native macOS and Linux. Compare file identity,
    // not names, so SQLite's duplicated/deferred descriptors cannot evade this.
    for (const auto& entry : fs::directory_iterator("/dev/fd")) {
        const int fd = std::stoi(entry.path().filename().string());
        struct stat info{};
        const int flags = fcntl(fd, F_GETFL);
        if (flags >= 0 && (flags & O_ACCMODE) != O_RDONLY && fstat(fd, &info) == 0 &&
            info.st_dev == target.st_dev && info.st_ino == target.st_ino) ++count;
    }
    return count;
}
struct Audit { int opens = 0, syncs = 0; } audit;
struct FileAudit { const sqlite3_io_methods* original; sqlite3_io_methods methods; };
std::map<sqlite3_file*, FileAudit> files;
sqlite3_vfs* nativeVfs = nullptr;
// Observe the real VFS, with no production hooks or Apple-disabled extensions.
// Every other operation still uses the native SQLite implementation.
int observedOpen(sqlite3_vfs*, const char* name, sqlite3_file* file, int flags, int* output) {
    const int result = nativeVfs->xOpen(nativeVfs, name, file, flags, output);
    if (result != SQLITE_OK) return result;
    if ((flags & SQLITE_OPEN_MAIN_DB) && (flags & SQLITE_OPEN_READWRITE)) ++audit.opens;
    auto [entry, inserted] = files.emplace(file, FileAudit{file->pMethods, *file->pMethods});
    (void)inserted;
    entry->second.methods.xSync = [](sqlite3_file* value, int syncFlags) {
        ++audit.syncs;
        return files.at(value).original->xSync(value, syncFlags);
    };
    entry->second.methods.xClose = [](sqlite3_file* value) {
        const auto original = files.at(value).original;
        const int result = original->xClose(value);
        files.erase(value);
        return result;
    };
    file->pMethods = &entry->second.methods;
    return result;
}
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto path = fs::absolute(argv[1]).parent_path()/("connections-" + std::to_string(getpid()) + " #?.sqlite3");
    try {
        nativeVfs = sqlite3_vfs_find(nullptr);
        check(nativeVfs, "Native SQLite VFS");
        sqlite3_vfs observed = *nativeVfs;
        observed.zName = "progress-connection-audit";
        observed.pNext = nullptr;
        observed.xOpen = observedOpen;
        check(sqlite3_vfs_register(&observed, 1) == SQLITE_OK, "Install test-process VFS observer");
        {
            ProgressStore history(path.string());
            PuzzleStore catalog(history, argv[1]);
            auto closed = [&] {
                check(sqlite3_db_readonly(history.handle(), "main") == 1 && sqlite3_db_readonly(history.handle(), "catalog") == 1,
                      "Both long-lived databases are read-only");
                check(writableHandles(path) == 0 && writableHandles(path.string()+"-journal") == 0,
                      "No database or journal descriptor remains writable at idle");
                check(sqlite3_get_autocommit(history.handle()) != 0, "No idle transaction remains");
            };
            closed();
            check(sqlite3_exec(history.handle(), "UPDATE preferences SET difficulty=1", nullptr, nullptr, nullptr) == SQLITE_READONLY,
                  "The public query handle cannot write history");
            const auto baseline = audit.opens;
            const auto initialSyncs = audit.syncs;
            history.setDifficulty(Difficulty::Hard); closed();
            check(audit.opens == baseline+1 && audit.syncs >= initialSyncs+2 && history.difficulty() == Difficulty::Hard &&
                  integer(history.handle(), "SELECT difficulty FROM preferences") == 1,
                  "Preference save opens once, fsyncs journal/database, and is immediately visible to the reader");
            history.setDifficulty(Difficulty::Hard); closed();
            check(audit.opens == baseline+1, "Unchanged preferences do not even open a writer");
            bool failedPreference = false;
            try { history.setDifficulty(static_cast<Difficulty>(99)); }
            catch (const std::runtime_error&) { failedPreference = true; }
            closed();
            check(failedPreference && history.difficulty() == Difficulty::Hard &&
                  integer(history.handle(), "SELECT difficulty FROM preferences") == 1,
                  "A failed preference statement closes its writer without changing cached or stored state");
            auto verifyPreferenceSave = [&](auto save) {
                const auto opens = audit.opens, syncs = audit.syncs;
                save(); closed();
                check(audit.opens == opens+1 && audit.syncs >= syncs+2,
                      "Each changed preference uses one durable temporary writer");
                save(); closed();
                check(audit.opens == opens+1, "Each unchanged preference skips opening a writer");
            };
            verifyPreferenceSave([&] { history.setSoundSettings({true, SolutionSound::AnyPuzzle}); });
            verifyPreferenceSave([&] { history.setSelectionMode(SelectionMode::Random); });
            verifyPreferenceSave([&] { history.setSelectionPreference(SelectionMode::AutoAdjust, Difficulty::Easy); });
            verifyPreferenceSave([&] { history.setWrongMoveMode(WrongMoveMode::PlayOn); });
            verifyPreferenceSave([&] { history.setPracticeMode(PracticeMode::Review); });
            verifyPreferenceSave([&] { history.setReviewHorizon(ReviewHorizon::All); });
            verifyPreferenceSave([&] { history.setPuzzleSelection({1200, 1800, {"fork", "pin"}}); });
            check(history.soundSettings() == SoundSettings{true, SolutionSound::AnyPuzzle} &&
                  history.selectionMode() == SelectionMode::AutoAdjust && history.difficulty() == Difficulty::Easy &&
                  history.wrongMoveMode() == WrongMoveMode::PlayOn && history.practiceMode() == PracticeMode::Review &&
                  history.reviewHorizon() == ReviewHorizon::All &&
                  integer(history.handle(), "SELECT count(*) FROM preferences WHERE move_sounds=1 AND solution_sound=2 "
                      "AND selection_mode=0 AND difficulty=3 AND wrong_move_mode=2 AND practice_mode=1 AND review_horizon=5") == 1,
                  "All preference caches and stored columns reflect their own values");
            failedPreference = false;
            try { history.setSelectionPreference(SelectionMode::Random, static_cast<Difficulty>(99)); }
            catch (const std::runtime_error&) { failedPreference = true; }
            closed();
            check(failedPreference && history.selectionMode() == SelectionMode::AutoAdjust &&
                  history.difficulty() == Difficulty::Easy &&
                  integer(history.handle(), "SELECT count(*) FROM preferences WHERE selection_mode=0 AND difficulty=3") == 1,
                  "A failed multi-column preference update leaves both cached and stored values unchanged");
            history.setDifficulty(Difficulty::Hard); closed();
            const auto attemptOpens = audit.opens;
            const auto today = localDay();
            history.markSeen("new-first", "selection"); closed();
            history.recordRated("new-first", true, 1500, today, true, 100); closed();
            const auto rating = history.playerRating(); const auto streak = history.hotStreak();
            check(integer(history.handle(), "SELECT attempts FROM progress WHERE puzzle_id='new-first'") == 1 &&
                  integer(history.handle(), "SELECT count(*) FROM activity a JOIN player_state p ON p.id=1 "
                      "WHERE a.puzzle_id='new-first' AND a.first_attempt=1 AND a.rated=1 AND a.solved=1 "
                      "AND a.attempted_at=100 AND a.player_rating=p.rating") == 1 && audit.opens == attemptOpens+2,
                  "Reader sees an atomic first rated attempt with the supplied timestamp and post-update rating");
            history.startStreak({"streak-one", "streak-two"}); closed();
            history.recordStreakPuzzle("streak-one", true, today, false); closed();
            check(history.activeStreak()->score == 1 &&
                  integer(history.handle(), "SELECT count(*) FROM activity a JOIN progress h USING(puzzle_id) "
                      "JOIN player_state p ON p.id=1 WHERE a.puzzle_id='streak-one' AND a.first_attempt=1 "
                      "AND a.rated=0 AND a.solved=1 AND a.attempted_at>100 AND a.attempted_at=h.last_attempt "
                      "AND a.player_rating=p.rating AND p.last_rated_at=100") == 1,
                  "Streak advancement stores an unrated snapshot and a matching attempt timestamp without rerating");
            history.skipStreakPuzzle(); closed();
            history.finishStreak(today, StreakOutcome::Completed); closed();
            check(!history.activeStreak() && history.streakRecords(today).allTime == 1, "Streak finish closes its writer too");
            { Database fixture(path.string(), SQLITE_OPEN_READWRITE);
              fixture.exec("CREATE TRIGGER fail_activity BEFORE INSERT ON activity BEGIN SELECT RAISE(ABORT,'failure fixture'); END"); }
            bool failed = false;
            try { history.recordRated("rollback", true, 1500, today+1); } catch (const std::runtime_error&) { failed = true; }
            closed();
            check(failed && history.playerRating().rating == rating.rating && history.hotStreak().lastSolvedDay == streak.lastSolvedDay &&
                  integer(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='rollback'") == 0,
                  "Failed save rolls back history/rating/streak and closes its writer");
            { Database fixture(path.string(), SQLITE_OPEN_READWRITE);
              fixture.exec("DROP TRIGGER fail_activity; CREATE TRIGGER fail_run BEFORE INSERT ON streak_runs "
                           "BEGIN SELECT RAISE(ABORT,'failure fixture'); END"); }
            history.startStreak({"rollback-run"}); closed();
            failed = false;
            try { history.recordStreakPuzzle("rollback-run", true, today+1, true, StreakOutcome::Completed); }
            catch (const std::runtime_error&) { failed = true; }
            closed();
            const auto active = history.activeStreak();
            check(failed && active && active->position == 0 && active->score == 0 &&
                  history.hotStreak().lastSolvedDay == streak.lastSolvedDay &&
                  integer(history.handle(), "SELECT count(*) FROM progress WHERE puzzle_id='rollback-run'") == 0 &&
                  integer(history.handle(), "SELECT count(*) FROM activity WHERE puzzle_id='rollback-run'") == 0,
                  "A failed run finish rolls back its attempt, activity and advancement and closes its writer");
            { Database locker(path.string(), SQLITE_OPEN_READWRITE); locker.exec("BEGIN IMMEDIATE");
              failed = false;
              try { history.setDifficulty(Difficulty::Easy); } catch (const std::runtime_error&) { failed = true; }
              check(failed && history.difficulty() == Difficulty::Hard, "Contended writer fails immediately without publishing cache changes");
              locker.exec("ROLLBACK"); }
            closed();
            history.setDifficulty(Difficulty::Easy); closed();
            check(catalog.next().has_value(), "Catalog/history joins still work after separate commits and rollback");
        }
        { ProgressStore reopened(path.string());
          check(reopened.soundSettings() == SoundSettings{true, SolutionSound::AnyPuzzle} &&
                reopened.selectionMode() == SelectionMode::AutoAdjust && reopened.wrongMoveMode() == WrongMoveMode::PlayOn &&
                reopened.practiceMode() == PracticeMode::Review && reopened.reviewHorizon() == ReviewHorizon::All &&
                reopened.puzzleSelection().minimum == 1200 && reopened.puzzleSelection().maximum == 1800 &&
                reopened.puzzleSelection().themes == std::vector<std::string>({"fork", "pin"}),
                "The complete preferences row survives reopening into one cache");
          check(sqlite3_db_readonly(reopened.handle(), "main") == 1 && reopened.difficulty() == Difficulty::Easy &&
                integer(reopened.handle(), "SELECT count(*) FROM pragma_integrity_check WHERE integrity_check<>'ok'") == 0,
                "Committed preferences reopen with a read-only connection"); }
        check(files.empty(), "All reader and writer VFS files closed");
        sqlite3_vfs_register(nativeVfs, 1);
        sqlite3_vfs_unregister(&observed);
        fs::remove(path); fs::remove(path.string()+"-journal");
        std::cout << "Read-only reader / temporary writer lifecycle tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

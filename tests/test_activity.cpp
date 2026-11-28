#include "database.hpp"
#include "activity_palette.hpp"
#include <iostream>
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
pocket::ActivityCalendar fullCalendar(int year, int month, int day) {
    pocket::ProgressStore history(":memory:");
    const auto today = pocket::calendarDay(year, month, day);
    history.recordRated("first", true, 1500, today - (today-1)%7 - 357);
    return history.activity(today);
}
int main() {
    const pocket::ActivityDay rest{"2026-10-25", "", 0, 0}, failed{"2026-10-26", "", 3, 0}, solved{"2026-10-27", "", 3, 1};
    check(!rest.active(false) && !rest.active(true), "Rest days transparent in both views");
    check(failed.active(false) && !failed.active(true), "Failed-only days hidden in solved view");
    check(solved.active(false) && solved.active(true), "Solved days visible in both views");
    const auto low = pocket::activityColor(1), middle = pocket::activityColor(50), high = pocket::activityColor(100);
    check(low.r == 38 && low.g == 48 && low.b == 59, "One activity is #26303b");
    check(middle.r == 133 && middle.g == 141 && middle.b == 150, "Fifty activities are near the midpoint");
    check(high.r == 230 && high.g == 236 && high.b == 242, "One hundred activities are #e6ecf2");
    check(pocket::activityColor(99).r == 228 && pocket::activityColor(99).g == 234 &&
          pocket::activityColor(99).b == 240, "Colors interpolate through the last step");
    check(pocket::activityColor(101).r == high.r && pocket::activityColor(1000).g == high.g,
          "Activity colors cap at one hundred");
    check(pocket::activityColor(25).r < middle.r && pocket::activityColor(0).r == low.r,
          "Old cap is no longer saturated and low inputs clamp");
    for (const auto* date : {"2026-10-26", "2026-10-27", "2026-11-01", "2024-02-29", "2026-01-01"}) {
        const std::string value(date);
        const auto calendar = fullCalendar(std::stoi(value.substr(0,4)), std::stoi(value.substr(5,2)), std::stoi(value.substr(8,2)));
        check(calendar.days.size() <= 364 && calendar.days.size() >= 358, "At most 52 Monday-first weeks");
        check(calendar.days.back().date == date, "Includes today, never future days");
        check(!calendar.days.front().month.empty(), "First week has a month header");
        for (size_t i=0; i<calendar.days.size(); ++i) {
            check(i%7 == 0 || calendar.days[i].month.empty(), "Headers only on Mondays");
            check(calendar.days[i].solved >= 0 && calendar.days[i].solved <= calendar.days[i].count, "Successes bounded by attempts");
            if (i) check(calendar.days[i-1].date < calendar.days[i].date, "Chronological days");
        }
    }
    auto year = fullCalendar(2026, 1, 1);
    check(year.move(0,-1,0) == 175 && year.move(175,1,0) == 0, "Horizontal wrap on same row");
    check(year.move(0,0,-1) == 188 && year.move(188,0,1) == 0, "Vertical wrap on same column");
    check(year.move(0,1,1) == 8, "Diagonal movement");
    check(year.move(84,1,0) == 91 && year.move(91,-1,0) == 84, "Horizontal panel seam");
    check(year.move(6,0,1) == 182 && year.move(182,0,-1) == 6, "Vertical panel seam");
    const int last = static_cast<int>(year.days.size())-1;
    check(year.move(-1,0,0) == last, "Initially select today");
    check(year.move(last,0,1) == 175 && year.move(last,1,0) == 185, "Wrap skips future dates");
    check(year.days[year.days.size()-4].month == "J", "Cross-year week labels newer month");
    auto leap = fullCalendar(2024, 3, 1);
    check(leap.days[leap.days.size()-2].date == "2024-02-29", "Leap day retained");
    for (auto& day : leap.days) day.count = 0;
    leap.days[15].count = 1;
    const auto start = leap.days[14].date;
    leap.trim();
    check(leap.days.front().date == start && leap.activeDays() == 1, "Trim to first active week, retain rest days");
    for (auto& day : leap.days) day.count = 0;
    leap.trim(); check(leap.days.empty(), "Empty history");
    check(leap.move(-1,1,0) == -1, "Empty calendar navigation");
    {
        using namespace pocket;
        ProgressStore history(":memory:");
        const auto today = calendarDay(2026, 10, 27);
        check(history.activity(today).days.empty(), "New user has no invented activity");
        history.markSeen("unfinished");
        check(history.activity(today).days.empty(), "Seen and unfinished puzzles are not activity");
        history.recordRated("old", true, 1500, today-364);
        history.recordRated("expired", true, 1500, today-365);
        history.recordRated("future", true, 1500, today+1);
        check(history.activity(today).days.empty(), "Exclude old and future events");
        const auto boundary = history.activity(today).ratingTrend;
        check(boundary.size() == 1 && boundary.front().day == today-364,
              "Trend includes full rolling 365-day window independently of calendar weeks, excluding future and expired data");
        history.recordRated("retry", false, 1500, today-1);
        const auto low = history.playerRating().rating;
        history.recordRated("retry", true, 1500, today-1);
        history.recordRated("win", true, 1500, today-1);
        const auto high = history.playerRating().rating;
        const auto changes = sqlite3_total_changes(history.handle());
        auto calendar = history.activity(today);
        check(sqlite3_total_changes(history.handle()) == changes, "Calendar query never writes history");
        check(calendar.days.size() == 2 && calendar.days.front().date == "2026-10-26", "Trim to first active Monday");
        const auto& active = calendar.days.front();
        check(active.count == 3 && active.solved == 2, "Count finalized attempts including unrated retries");
        check(active.minimumRating == low && active.maximumRating == high, "Exact daily min/max post-attempt ratings");
        check(calendar.ratingTrend.size() == 2 && calendar.ratingTrend.back().day == today-1 &&
              calendar.ratingTrend.back().rating == high,
              "Trend uses the last post-attempt rating per active day, with no rest-day points");
        check(calendar.days.back().count == 0 && !calendar.days.back().minimumRating && !calendar.days.back().maximumRating,
              "Rest days have no rating range");
        history.recordRated("today", false, 1500, today);
        calendar = history.activity(today);
        check(calendar.days.back().count == 1 && calendar.days.back().solved == 0 &&
              calendar.days.back().minimumRating == history.playerRating().rating &&
              calendar.days.back().minimumRating == calendar.days.back().maximumRating,
              "Refresh includes new failures and single-attempt rating range");
        check(calendar.days.back().active(false) && !calendar.days.back().active(true), "Real failed-only day toggles correctly");
        check(calendar.ratingTrend.back().day == today &&
              calendar.ratingTrend.back().rating == history.playerRating().rating,
              "A failed-only day contributes its final rating");
    }
    {
        using namespace pocket;
        ProgressStore history(":memory:");
        const auto today = calendarDay(2026, 10, 27);
        history.recordRated("win", true, 1500, today, true, 100);
        const auto peak = history.playerRating().rating;
        history.recordRated("loss", false, 1500, today, true, 100);
        const auto last = history.playerRating().rating;
        check(last < peak && history.activity(today).days.back().rating == last &&
              history.activity(today).ratingTrend.back().rating == last,
              "Last rating wins over the daily maximum even when timestamps tie");
        history.recordRated("rollback", false, 1500, today, true, 50);
        const auto rolledBack = history.playerRating().rating;
        check(rolledBack < last && history.activity(today).ratingTrend.back().rating == rolledBack,
              "Recording order selects the latest rating after wall-clock rollback");
        history.recordRated("loss", true, 1500, today, false, 40);
        history.recordRated("filtered", true, 1500, today, false, 30);
        history.startStreak({"streak-win", "streak-loss"});
        history.recordStreakPuzzle("streak-win", true, today, false);
        history.recordStreakPuzzle("streak-loss", false, today, true);
        auto trend = history.activity(today).ratingTrend;
        check(trend.size() == 1 && trend.back().rating == rolledBack,
              "Retries, filtered attempts and Puzzle Streak events do not distort the daily rating");
        history.recordRated("review", true, 1500, today+1, false, 20);
        trend = history.activity(today+2).ratingTrend;
        check(trend.size() == 2 && trend.back().day == today+1 && trend.back().rating == rolledBack,
              "An unrated-only day repeats the current rating; inactive days add no point");
    }
    {
        using namespace pocket;
        ProgressStore history(":memory:");
        const auto today = calendarDay(2026, 10, 27);
        const std::string runs = "INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES" +
            std::string("(1,2,") + std::to_string(today-400) + ",9,0),(3,4," +
            std::to_string(today-100) + ",7,0),(5,6," + std::to_string(today-20) +
            ",5,0),(7,8," + std::to_string(today-3) + ",3,0)";
        check(sqlite3_exec(history.handle(), runs.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK,
              "Seed rolling Puzzle Streak records");
        const auto records = history.streakRecords(today);
        check(records.hasRuns && records.week == 3 && records.month == 5 &&
              records.year == 7 && records.allTime == 9,
              "Puzzle Streak records use 7-, 30-, 365-day and all-time windows");
        const auto activity = history.activity(today);
        check(activity.streakBest7 == 3 && activity.streakBest30 == 5 &&
              activity.streakBest365 == 7 && activity.streakBestEver == 9,
              "Activity exposes every rolling Puzzle Streak record");
        auto dayAt = [&](const ActivityCalendar& calendar, int64_t date) -> const ActivityDay& {
            return calendar.days.at(calendar.days.size()-1-static_cast<size_t>(today-date));
        };
        check(dayAt(activity,today-100).streakRecord == StreakRecord::Year &&
              dayAt(activity,today-100).streakScore == 7 &&
              dayAt(activity,today-20).streakRecord == StreakRecord::Month &&
              dayAt(activity,today-3).streakRecord == StreakRecord::Week,
              "Standing records mark their dates even without ordinary activity");
        check(dayAt(activity,today-100).statisticsLabel() ==
              "Rating: --  Rated puzzles: 0/0  Best streak: 7 (1 year best)" &&
              dayAt(activity,today-3).statisticsLabel() ==
              "Rating: --  Rated puzzles: 0/0  Best streak: 3 (7 day best)",
              "Daily best appends the matching yearly and weekly standing record labels");
        check(dayAt(activity,today-100).streakRecordLabel() == "1 year record" &&
              dayAt(activity,today).streakRecord == StreakRecord::None,
              "Record labels use the broadest window and rest days have none");
        check(activity.streakBestEverDate == "2025-09-22" &&
              activity.recordsLabel() == "Best puzzle streak:   7 days: 3   30 days: 5   1 year: 7   All time: 9 (2025-09-22)",
              "Summary includes distinct standing records and the all-time date outside the calendar");
        check(dayAt(activity,today-20).statisticsLabel() == "Rating: --  Rated puzzles: 0/0  Best streak: 5 (30 day best)",
              "Daily stats append the streak score and standing record inline");
        const auto addRun = [&](int64_t date, int score) {
            const auto sql = "INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(1,2," +
                std::to_string(date) + "," + std::to_string(score) + ",0)";
            check(sqlite3_exec(history.handle(),sql.c_str(),nullptr,nullptr,nullptr) == SQLITE_OK,"Add streak run");
        };
        addRun(today-6,4); // Inclusive week boundary replaces the previous weekly record.
        addRun(today-7,4); // Same score outside the week is not a standing record.
        addRun(today-29,6);
        addRun(today-30,6);
        addRun(today-3,2); // A lesser run on a record day cannot replace its daily best.
        auto updated = history.activity(today);
        check(dayAt(updated,today-6).streakRecord == StreakRecord::Week &&
              dayAt(updated,today-7).streakRecord == StreakRecord::None &&
              dayAt(updated,today-29).streakRecord == StreakRecord::Month &&
              dayAt(updated,today-30).streakRecord == StreakRecord::None &&
              dayAt(updated,today-3).streakRecord == StreakRecord::None,
              "Expired and superseded records are unmarked; rolling boundaries are inclusive");
        check(dayAt(updated,today-3).streakScore == 3 &&
              dayAt(updated,today-3).statisticsLabel() == "Rating: --  Rated puzzles: 0/0  Best streak: 3",
              "Non-record days still show their highest streak score");
        addRun(today-2,9);
        addRun(today-1,9);
        addRun(today-1,1);
        history.recordRated("calendar-anchor",true,1500,today-110);
        const auto changes = sqlite3_total_changes(history.handle());
        updated = history.activity(today);
        check(dayAt(updated,today-2).streakRecord == StreakRecord::AllTime &&
              dayAt(updated,today-1).streakRecord == StreakRecord::AllTime &&
              dayAt(updated,today-1).streakScore == 9 &&
              dayAt(updated,today-6).streakRecord == StreakRecord::None &&
              dayAt(updated,today-100).streakRecord == StreakRecord::None,
              "Tied all-time records take precedence and supersede lesser standing records");
        check(updated.recordsLabel() == "Best puzzle streak:   All time: 9 (2025-09-22)",
              "Equal narrower records are omitted and ties retain the original all-time date");
        check(ActivityCalendar{}.recordsLabel().empty() && rest.statisticsLabel() == "Rating: --  Rated puzzles: 0/0  Best streak: 0",
              "Empty history has no invented records or streak stats");
        check(sqlite3_total_changes(history.handle()) == changes, "Record annotations never write history");
    }
    {
        using namespace pocket;
        ProgressStore history(":memory:");
        const auto today = calendarDay(2026, 11, 8);
        auto event = [&](int64_t day, bool solved, const char* rated, int rating) {
            const auto sql = "INSERT INTO activity(puzzle_id,attempted_at,local_day,solved,player_rating,rated) VALUES('fixture',0," +
                std::to_string(day) + "," + std::to_string(solved) + "," + std::to_string(rating) + "," + rated + ")";
            check(sqlite3_exec(history.handle(), sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK, "Seed calendar detail event");
        };
        event(today-370, true, "NULL", 1777); // Older than both visible ranges.
        const auto run = "INSERT INTO streak_runs(started_at,ended_at,ended_day,score,outcome) VALUES(1,2," +
            std::to_string(today-10) + ",2,0),(1,2," + std::to_string(today-2) + ",12,0)";
        check(sqlite3_exec(history.handle(), run.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK, "Seed daily best streaks");
        for (int i = 0; i < 6; ++i) event(today-2, i < 4, "1", i < 4 ? 1900 : 1890);
        event(today-2, true, "0", 1890); // Retry/review/filtered attempts are not rated.
        event(today-2, true, "NULL", 1890); // Unknown legacy eligibility is not invented.
        event(today-1, true, "0", 1890);
        event(today+1, true, "1", 2500); // Never carry a future snapshot backwards.
        const auto changes = sqlite3_total_changes(history.handle());
        const auto calendar = history.activity(today);
        const auto& rated = calendar.days[calendar.days.size()-3];
        check(rated.ratedCount == 6 && rated.ratedSolved == 4 && rated.count == 8,
              "Rated puzzle ratio excludes unrated and unknown-eligibility attempts");
        check(rated.date + "  " + rated.statisticsLabel() ==
              "2026-11-06  Rating: 1890  Rated puzzles: 4/6  Best streak: 12 (all-time best)",
              "Selected day details show the last rating, rated solve ratio and daily best on one line");
        check(calendar.days.back().rating == 1890 && calendar.days.back().ratedCount == 0 &&
              calendar.days[calendar.days.size()-2].rating == 1890 &&
              calendar.days[calendar.days.size()-2].ratedCount == 0,
              "Rest and unrated-only days carry the previous rating without inventing rated puzzles");
        check(calendar.days.front().rating == 1777,
              "Rating carry-forward can seek older legacy snapshots outside the displayed calendar");
        check(sqlite3_total_changes(history.handle()) == changes, "Calendar details remain read-only");
        sqlite3_stmt* plan = nullptr;
        check(sqlite3_prepare_v2(history.handle(), "EXPLAIN QUERY PLAN SELECT player_rating FROM activity WHERE local_day<=? "
              "ORDER BY local_day DESC,id DESC LIMIT 1", -1, &plan, nullptr) == SQLITE_OK, "Prepare rating seek plan");
        std::string details;
        while (sqlite3_step(plan) == SQLITE_ROW) details += reinterpret_cast<const char*>(sqlite3_column_text(plan, 3));
        sqlite3_finalize(plan);
        check(details.find("activity_day") != std::string::npos && details.find("TEMP B-TREE") == std::string::npos,
              "Carry-forward rating uses the date index without sorting history");
    }
    {
        using namespace pocket;
        ProgressStore history(":memory:");
        const auto today = calendarDay(2026, 11, 7);
        for (int i = 0; i < 3; ++i)
            history.recordRated("regular-" + std::to_string(i), true, 1500, today - 1);
        const std::vector<std::string> puzzles{"streak-1", "streak-2", "streak-3", "streak-4", "streak-5", "next"};
        history.startStreak(puzzles);
        for (size_t i = 0; i < 5; ++i) {
            history.recordStreakPuzzle(puzzles[i], true, today, false);
            const auto calendar = history.activity(today);
            check(calendar.days.back().count == int(i + 1) && calendar.days.back().solved == int(i + 1),
                  "Every live Puzzle Streak solve immediately counts as daily activity");
        }
        history.finishStreak(today, StreakOutcome::ModeChanged);
        auto calendar = history.activity(today);
        check(calendar.days.back().count == 5 && calendar.days.back().solved == 5 &&
              calendar.days.back().streakScore == 5,
              "Finishing a five-puzzle run preserves its five attempts and solves");
        check(calendar.days[calendar.days.size()-2].solved == 3 && activityColor(5).r > activityColor(3).r,
              "Five streak solves produce a brighter activity level than three regular solves");

        // A run's score belongs to its end date, but individual solves retain
        // their actual dates. Ending a resumed run must not invent new solves.
        history.startStreak(puzzles);
        for (size_t i = 0; i < 5; ++i)
            history.recordStreakPuzzle(puzzles[i], true, today, false);
        history.finishStreak(today + 1, StreakOutcome::ModeChanged);
        calendar = history.activity(today + 1);
        check(calendar.days.back().count == 0 && calendar.days.back().solved == 0 &&
              calendar.days.back().streakScore == 5 && calendar.days[calendar.days.size()-2].solved == 10,
              "A run ended the next day can show score five with zero activity that day");
    }
    std::cout << "Activity calendar tests passed\n";
}

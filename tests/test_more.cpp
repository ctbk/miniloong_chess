#include "more.hpp"
#include <iostream>
#include <type_traits>

using namespace pocket;
static_assert(std::is_same_v<decltype(std::declval<MoreScreen&>().state()), const MoreState&>);
static_assert(std::is_same_v<decltype(std::declval<MoreScreen&>().rows()), const std::vector<MoreRow>&>);
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void select(MoreScreen& more, MoreItem item) {
    for (size_t i = 0; i < more.rows().size(); ++i) {
        if (more.selectedRow().item == item) return;
        more.update(Action::Down);
    }
    throw std::runtime_error("Missing menu item");
}
const MoreRow& row(const MoreScreen& more, MoreItem item) {
    for (const auto& value : more.rows()) if (value.item == item) return value;
    throw std::runtime_error("Missing menu row");
}
ActivityCalendar calendar() {
    return {{{"2026-10-26", "O", 1, 0}, {"2026-10-27", "", 1, 1}, {"2026-10-28", "", 0, 0}}};
}
int main() {
    try {
        {
            constexpr std::array<Screen, 4> screens{{Screen::Calendar, Screen::Rating,
                Screen::Performance, Screen::History}};
            constexpr std::array<const char*, 4> labels{{"Calendar", "Rating", "By Theme", "History"}};
            check(MoreScreen::activityTabs.size() == screens.size(), "Activity has exactly four tabs");
            for (size_t i = 0; i < screens.size(); ++i) {
                check(MoreScreen::activityTabs[i].screen == screens[i] &&
                      std::string(MoreScreen::activityTabs[i].label) == labels[i],
                      "Activity destinations and labels retain their display order");
            }
            for (const auto action : {Action::Next, Action::Retry,
                    Action::NextActivityTab, Action::PreviousActivityTab}) {
                MoreScreen more;
                check(!more.inActivity(), "Puzzle is not an Activity pane");
                more.update(Action::More);
                check(!more.inActivity(), "Options is not an Activity pane");
                select(more, MoreItem::Calendar);
                more.update(Action::Confirm);
                const bool forward = action == Action::Next || action == Action::NextActivityTab;
                size_t index = 0;
                for (size_t step = 0; step < screens.size(); ++step) {
                    const auto switched = more.update(action);
                    index = (index + (forward ? 1 : screens.size() - 1)) % screens.size();
                    check(more.inActivity() && more.state().screen == screens[index] &&
                          more.activityTab() == screens[index], "Every tab cycles in order with wraparound");
                    check(switched.handled && switched.redraw && switched.clearDirections &&
                          !switched.refreshActivity &&
                          switched.refreshPerformance == (screens[index] == Screen::Performance) &&
                          switched.refreshHistory == (screens[index] == Screen::History),
                          "Tab switches request only the destination's existing refresh effects");
                }
                more.update(Action::Cancel);
                check(!more.inActivity() && more.state().screen == Screen::More,
                      "Back leaves the Activity tabs for Options");
                for (const auto item : {MoreItem::Credits, MoreItem::Database, MoreItem::Sounds}) {
                    select(more, item);
                    more.update(Action::Confirm);
                    check(!more.inActivity(), "Other Options destinations are not Activity panes");
                    more.update(Action::Cancel);
                }
            }
        }
        {
            PerformancePeriod period{1, 3, {{"fork", 1, 1, 1034}, {"pin", 1, 1, 1199}, {"mate", 1, 1, 1100}}};
            check(period.axisBounds() == std::make_pair(1500, 1700), "Performance bounds round extrema to hundreds without zero baseline");
            period.themes = {{"fork", 1, 1, 1100}, {"pin", 1, 1, 1100}};
            check(period.axisBounds() == std::make_pair(1600, 1600), "Flat aligned bounds retain exact requested extrema");
            period.themes = {{"fork", 1, 0, 234}, {"pin", 1, 0, 399}};
            check(period.axisBounds() == std::make_pair(-300, -100), "Negative bounds use floor and ceil, not truncation");
            period.themes.clear();
            check(period.axisBounds() == std::make_pair(0, 0), "Empty performance has safe bounds");
        }
        {
            MoreScreen more;
            more.update(Action::More);
            select(more, MoreItem::Calendar);
            more.update(Action::Confirm);
            more.update(Action::Next);
            const auto open = more.update(Action::Next);
            check(open.refreshPerformance && open.clearDirections && more.state().screen == Screen::Performance,
                  "Performance tab requests one explicit refresh effect");
            check(!more.update(Action::Right).redraw, "Empty performance navigation is idle");
            more.refreshPerformance({{{2, 3, {}}, {7, 8, {}}, {30, 10, {}}}});
            check(more.state().performancePeriod == 0 && !more.update(Action::Left).redraw,
                  "Performance starts at first useful period and clamps navigation");
            check(more.update(Action::Right).redraw && more.state().performancePeriod == 1,
                  "Right selects next useful interval");
            check(!more.update(Action::Up).redraw && !more.update(Action::ShowSolution).redraw &&
                  !more.update(Action::Confirm).refreshPerformance, "Unrelated actions do not refresh/query the graph");
            more.refreshPerformance({{{1, 1, {}}, {7, 8, {}}}});
            check(more.state().performancePeriod == 1, "Refresh preserves selected useful interval");
            const auto historyTab = more.update(Action::Next);
            check(historyTab.redraw && historyTab.refreshHistory && more.state().screen == Screen::History,
                  "R opens History and requests one refresh");
            check(!more.update(Action::Down).redraw && more.state().historySelection == -1,
                  "Empty history navigation is safe and idle");
            std::vector<PuzzleAttempt> attempts;
            for (int i = 0; i < recentAttemptLimit; ++i) attempts.push_back({100-i, "2026-01-01", "00001", true, 1500, true, "fork mateIn2"});
            more.refreshHistory(attempts);
            check(more.state().historySelection == 0 && !more.update(Action::Up).redraw,
                  "History selects newest attempt and clamps at top");
            const auto page = more.update(Action::Right);
            check(page.redraw && !page.clearDirections && !page.refreshHistory && page.puzzleAction == Action::None &&
                  more.state().historySelection == 12 && more.state().historyFirstRow == 12,
                  "Right moves one 12-row page and keeps the selected screen row");
            more.update(Action::Down);
            more.update(Action::Right);
            check(more.state().historySelection == 25 && more.state().historyFirstRow == 24,
                  "Paging preserves the selected screen row after a single-row move");
            more.update(Action::Left);
            check(more.state().historySelection == 13 && more.state().historyFirstRow == 12,
                  "Left pages up by the visible row count");
            more.update(Action::Left);
            more.update(Action::Left);
            check(more.state().historySelection == 0 && more.state().historyFirstRow == 0 && !more.update(Action::Left).redraw,
                  "Page up clamps at the first attempt and becomes idle");
            for (int i = 0; i < 9; ++i) more.update(Action::Right);
            check(more.state().historySelection == 99 && more.state().historyFirstRow == 88 && !more.update(Action::Right).redraw,
                  "Page down clamps on the partial last page without leaving empty rows");
            more.update(Action::Left);
            check(more.state().historySelection == 87 && more.state().historyFirstRow == 76,
                  "Page up from the end preserves the bottom screen row");
            for (int i = 0; i < 8; ++i) more.update(Action::Left);
            for (int i = 0; i < recentAttemptLimit-1; ++i) {
                const auto move = more.update(Action::Down);
                check(move.redraw && !move.clearDirections && !move.refreshHistory && move.puzzleAction == Action::None,
                      "History navigation permits held directions without storage effects");
                check(more.state().historySelection >= more.state().historyFirstRow &&
                      more.state().historySelection < more.state().historyFirstRow + MoreScreen::historyVisibleRows,
                      "Selected attempt stays visible while scrolling");
            }
            check(!more.update(Action::Down).redraw && more.state().historyFirstRow == 88,
                  "History clamps at last attempt");
            for (int i = 0; i < 90; ++i) more.update(Action::Up);
            check(more.state().historySelection == 9 && more.state().historyFirstRow == 9,
                  "Scrolling back moves viewport upward");
            const auto detail = more.update(Action::Confirm);
            check(detail.redraw && detail.clearDirections && !detail.refreshHistory &&
                  detail.puzzleAction == Action::None && more.state().screen == Screen::PuzzleDetail &&
                  more.selectedAttempt()->id == 91 && more.selectedAttempt()->themes == "fork mateIn2",
                  "Confirm opens selected attempt details without storage or gameplay effects");
            check(more.activityTab() == Screen::History && more.inActivity(), "Detail retains History tab context");
            check(more.activityNavigationHints(true) == "B: back  SELECT: puzzle  L/R: tabs  Up/Down: previous/next" &&
                  more.activityNavigationHints(true, true) == "B: back  MENU: puzzle  L/R: tabs  Up/Down: previous/next" &&
                  more.activityNavigationHints(false) == "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Up/Down: previous/next",
                  "Detail footer advertises only its supported profile-specific controls");
            for (const auto action : {Action::Left, Action::Right, Action::Confirm,
                    Action::CycleActivity}) {
                const auto ignored = more.update(action);
                check(!ignored.redraw && !ignored.refreshHistory && !ignored.refreshPerformance &&
                      ignored.puzzleAction == Action::None && more.state().screen == Screen::PuzzleDetail,
                      "Detail ignores horizontal and gameplay controls");
            }
            for (const auto action : {Action::Next, Action::Retry, Action::NextActivityTab, Action::PreviousActivityTab}) {
                const bool forward = action == Action::Next || action == Action::NextActivityTab;
                const auto switched = more.update(action);
                check(switched.handled && switched.redraw && switched.clearDirections &&
                      !switched.refreshHistory && switched.refreshPerformance == !forward &&
                      switched.puzzleAction == Action::None &&
                      more.activityTab() == (forward ? Screen::Calendar : Screen::Performance),
                      "Shoulders and page keys switch tabs from detail, wrapping forward from History");
                more.update(forward ? Action::PreviousActivityTab : Action::NextActivityTab);
                check(more.state().screen == Screen::History && more.state().historySelection == 9 &&
                      more.state().historyFirstRow == 9,
                      "Returning to History retains the detail selection and viewport");
                more.update(Action::Confirm);
            }
            for (int i = 0; i < 13; ++i) {
                const auto next = more.update(Action::Down);
                check(next.redraw && !next.clearDirections && !next.refreshHistory && !next.refreshPerformance &&
                      next.puzzleAction == Action::None && more.state().screen == Screen::PuzzleDetail,
                      "Detail advances cached history entries without storage or gameplay effects");
            }
            check(more.state().historySelection == 22 && more.state().historyFirstRow == 11 &&
                  more.selectedAttempt()->id == 78, "Detail navigation keeps the viewed attempt visible in History");
            for (int i = 0; i < 100; ++i) more.update(Action::Down);
            check(more.state().historySelection == 99 && !more.update(Action::Down).redraw,
                  "Detail clamps at the oldest attempt without redraw");
            for (int i = 0; i < 100; ++i) more.update(Action::Up);
            check(more.state().historySelection == 0 && !more.update(Action::Up).redraw,
                  "Detail clamps at the newest attempt without redraw");
            for (int i = 0; i < 14; ++i) more.update(Action::Down);
            check(!more.update(Action::Quit).handled, "Quit remains responsive from detail");
            const auto back = more.update(Action::Cancel);
            check(back.redraw && back.clearDirections && !back.refreshHistory && more.state().screen == Screen::History &&
                  more.state().historySelection == 14 && more.state().historyFirstRow == 3 &&
                  more.selectedAttempt()->id == 86,
                  "Back highlights the last viewed detail entry with its updated scroll without querying");
            more.refreshHistory(attempts);
            check(more.state().historySelection == 14, "Refresh preserves selected attempt by event ID");
            more.refreshHistory({attempts.front()});
            check(more.state().historySelection == 0 && more.state().historyFirstRow == 0,
                  "Shorter history resets missing selection and viewport");
            check(!more.update(Action::Left).redraw && !more.update(Action::Right).redraw,
                  "Paging a single-row history is safe and idle");
            more.refreshHistory({});
            check(more.state().historySelection == -1 && more.state().historyFirstRow == 0,
                  "Clearing history resets selection safely");
            check(!more.update(Action::Confirm).redraw && !more.update(Action::Right).redraw,
                  "Empty History cannot open details and ignores horizontal input");
            more.update(Action::Next);
            check(more.activityTab() == Screen::Calendar, "Tabs wrap forward to Calendar");
            more.update(Action::PreviousActivityTab);
            check(more.activityTab() == Screen::History, "Desktop previous tab wraps backward");
            more.update(Action::PreviousActivityTab);
            check(more.activityTab() == Screen::Performance, "Desktop previous tab opens Performance");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::More, "Back from any Activity tab returns to Options");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::Calendar); more.update(Action::Confirm);
            check(more.activityNavigationHints(false) ==
                  "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Arrows: select day  X: All activity",
                  "Calendar footer appends day navigation and shading after shared desktop controls");
            more.update(Action::CycleActivity);
            check(more.activityNavigationHints(true) ==
                  "B: back  SELECT: puzzle  L/R: tabs  D-pad: select day  X: Solved only" &&
                  more.activityNavigationHints(true, true) ==
                  "B: back  MENU: puzzle  L/R: tabs  D-pad: select day  X: Solved only",
                  "Handheld calendar footer uses device-only controls and the current shading action");
            more.update(Action::NextActivityTab);
            check(more.activityNavigationHints(false) ==
                  "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Left/Right: select day",
                  "Rating footer ends with day selection, without Calendar's X action");
            more.update(Action::NextActivityTab);
            check(more.activityNavigationHints(false) ==
                  "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Left/Right: change period",
                  "Theme footer ends with period selection");
            more.update(Action::NextActivityTab);
            check(more.activityNavigationHints(false) == "Backspace: back  Tab: puzzle  PgUp/PgDn: tabs  Up/Down: 1  Left/Right: 12  Enter: view" &&
                  more.activityNavigationHints(true) == "B: back  SELECT: puzzle  L/R: tabs  Up/Down: 1  Left/Right: 12  A: view",
                  "History footer appends profile-specific selection controls");
        }
        for (const auto mode : {SelectionMode::AutoAdjust, SelectionMode::Random}) {
            MoreScreen more;
            more.configure(mode, Difficulty::Hard);
            check(more.state().screen == Screen::Puzzle && more.state().solvedOnly,
                  "Start on board with the calendar set to solutions");
            check(!more.update(Action::Confirm).handled && !more.update(Action::Next).handled,
                  "Board actions pass through untouched");
            check(more.update(Action::CycleActivity).handled && more.state().solvedOnly,
                  "Activity toggle is swallowed outside calendar");
            const auto opened = more.update(Action::More);
            check(opened.handled && opened.redraw && opened.clearDirections && !opened.refreshActivity &&
                  more.state().screen == Screen::More, "Opening More pauses without loading history");
            const auto& rows = more.rows();
            check(rows.size() == 7u, "Options includes Sounds");
            check(rows.front().item == MoreItem::PracticeMode && rows.back().item == MoreItem::Credits,
                   "Practice mode and credits bookend the shared list");
            check(!rows[0].bottomAnchored && !row(more, MoreItem::Database).bottomAnchored &&
                  !row(more, MoreItem::SelectionMode).bottomAnchored && row(more, MoreItem::WrongMove).bottomAnchored &&
                  row(more, MoreItem::Calendar).bottomAnchored && row(more, MoreItem::Credits).bottomAnchored,
                  "Practice controls anchor at the top and shared items anchor at the bottom");
            const std::vector<MoreItem> expected{MoreItem::PracticeMode, MoreItem::Database, MoreItem::SelectionMode, MoreItem::WrongMove, MoreItem::Sounds, MoreItem::Calendar, MoreItem::Credits};
            for (size_t i = 0; i < expected.size(); ++i) check(rows[i].item == expected[i], "Options items follow the requested order in both modes");
            check(row(more, MoreItem::Database).label == "Puzzles: All themes, All ratings" && row(more, MoreItem::Calendar).label == "Activity", "Options uses requested item names");
            check(rows.front().label == "Practice mode: Regular practice" && rows.front().help.find("unseen puzzles") != std::string::npos &&
                  rows.front().help.find("skill") != std::string::npos,
                  "Regular practice is the first option and explains adaptive unseen puzzles");
            check(rows.back().label == "Credits", "Credits menu label stays concise");
            check(row(more, MoreItem::SelectionMode).label == std::string("Next puzzle selection: ") + (mode == SelectionMode::Random ? "Random" : "Adjust (hard)"), "Mode row label");
            check(row(more, MoreItem::Calendar).help.find("theme performance") != std::string::npos &&
                   rows.back().help.find("licenses") != std::string::npos &&
                   row(more, MoreItem::SelectionMode).help.find(mode == SelectionMode::Random ? "all eligible" : "matches puzzles to your rating") != std::string::npos,
                  "Context help lives with its row, independent of its index");
            more.update(Action::Up);
            check(more.selectedRow().item == MoreItem::Credits, "Up wraps to last visible row");
            more.update(Action::Down);
            check(more.selectedRow().item == MoreItem::PracticeMode, "Down wraps to first visible row");
            for (auto ignored : {Action::UpLeft, Action::UpRight, Action::DownLeft, Action::DownRight,
                                 Action::CycleDifficulty, Action::Next, Action::Retry, Action::ShowSolution, Action::None}) {
                const auto result = more.update(ignored);
                check(result.handled && !result.redraw && !result.refreshActivity && result.puzzleAction == Action::None &&
                      more.selectedRow().item == MoreItem::PracticeMode, "Unrelated/diagonal actions cannot activate menu rows");
            }
            for (size_t i = 0; i < rows.size(); ++i) {
                const auto row = more.selectedRow();
                for (auto action : {Action::Left, Action::Right, Action::Confirm}) {
                    const auto result = more.update(action);
                    if (!row.enabled) {
                        check(!result.redraw && result.puzzleAction == Action::None && more.state().screen == Screen::More,
                              "Disabled Difficulty ignores Confirm/Left/Right in Random mode");
                        continue;
                    }
                    if (action == Action::Left && row.action == Action::None) {
                        check(!result.redraw && more.state().screen == Screen::More,
                              "Left only changes preference rows, never opens children");
                        continue;
                    }
                    check(result.handled && result.redraw && result.clearDirections &&
                          result.puzzleAction == (action == Action::Left ? row.previousAction : row.action) && more.state().screen == row.destination &&
                          result.refreshActivity == (row.destination == Screen::Calendar),
                          "Every visible row activates its own declared effect/destination");
                    if (row.destination != Screen::More) {
                        check(!more.update(Action::Quit).handled, "Quit passes through child screens");
                        const auto back = more.update(Action::Cancel);
                        check(back.redraw && back.clearDirections && more.state().screen == Screen::More,
                              "Cancel returns from child to More");
                    }
                }
                more.update(Action::Down);
            }
            check(!more.update(Action::Quit).handled, "Quit passes through More");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::Puzzle, "Cancel from More returns to board");
        }
        {
            MoreScreen more;
            more.update(Action::More);
            select(more, MoreItem::Credits);
            more.configure(SelectionMode::Random, Difficulty::Hard);
            check(more.selectedRow().item == MoreItem::Credits && static_cast<size_t>(more.state().selection) == more.rows().size()-1,
                  "Changing mode preserves Credits by identity");
            more.configure(SelectionMode::AutoAdjust, Difficulty::Easy);
            check(more.selectedRow().item == MoreItem::Credits && static_cast<size_t>(more.state().selection) == more.rows().size()-1,
                  "Changing difficulty preserves Credits by identity");
            select(more, MoreItem::SelectionMode);
            more.configure(SelectionMode::Random, Difficulty::Easy);
            check(more.selectedRow().item == MoreItem::SelectionMode && more.rows().size() == 7,
                   "Preference updates retain selection and the same seven Options rows");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::WrongMove);
            check(more.selectedRow().label == "On a wrong move: Take back" &&
                  more.update(Action::Confirm).puzzleAction == Action::CycleWrongMove,
                   "Wrong-move setting defaults to current take-back behavior and emits a typed action");
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::Explain);
            check(more.selectedRow().item == MoreItem::WrongMove &&
                  more.selectedRow().label == "On a wrong move: Evaluation + takeback" &&
                   more.selectedRow().help == "Show your move's evaluation and the solution's, then take back to try again" &&
                  more.update(Action::Left).puzzleAction == Action::PreviousWrongMove,
                  "Explanation mode preserves semantic selection and supports cycling back");
            more.configure(SelectionMode::Random, Difficulty::Normal, WrongMoveMode::Explain);
            check(more.selectedRow().item == MoreItem::WrongMove, "Selection mode cannot erase the wrong-move setting");
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::PlayOn);
            check(more.selectedRow().label == "On a wrong move: Evaluation & Play on" &&
                    more.selectedRow().help == "Show your move's evaluation and the solution's, then play against Stockfish to see why your move was wrong." &&
                   more.update(Action::Right).puzzleAction == Action::CycleWrongMove,
                   "Play-on clearly explains the evaluation comparison and continuation");
        }
        {
            MoreScreen more;
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::TakeBack,
                           PracticeMode::Review, ReviewHorizon::Week, 10, false, false);
            more.update(Action::More);
            select(more, MoreItem::ReviewHorizon);
            for (const auto action : {Action::Left, Action::Right, Action::Confirm}) {
                const auto result = more.update(action);
                check(!result.redraw && result.puzzleAction == Action::None,
                      "A single useful review period is shown but cannot cycle");
            }
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::TakeBack,
                           PracticeMode::Review, ReviewHorizon::Week, 10, false, true);
            check(more.selectedRow().item == MoreItem::ReviewHorizon &&
                  more.update(Action::Right).puzzleAction == Action::CycleReviewHorizon,
                  "Additional useful periods enable cycling without losing selection");
        }
        {
            MoreScreen more;
            more.update(Action::More);
            select(more, MoreItem::Calendar);
            check(more.update(Action::Confirm).refreshActivity, "Entering calendar requests one fresh query");
            check(more.state().solvedOnly, "Calendar opens showing only solutions");
            more.refreshActivity({});
            for (auto action : {Action::Up, Action::Down, Action::Left, Action::Right, Action::UpRight, Action::None}) {
                const auto result = more.update(action);
                check(result.handled && !result.redraw && !result.refreshActivity && !result.clearDirections &&
                      !more.selectedDay(), "Empty calendar navigation is safe, allows held input, never queries history");
            }
            more.refreshActivity(calendar());
            check(more.selectedDay()->date == "2026-10-28", "New calendar selects today");
            check(!more.update(Action::ShowSolution).redraw && !more.update(Action::Confirm).redraw,
                  "Old view shortcuts no longer switch Activity pages");
            const auto trend = more.update(Action::NextActivityTab);
            check(trend.redraw && trend.clearDirections && !trend.refreshActivity && more.state().screen == Screen::Rating &&
                  more.inActivity() && more.activityTab() == Screen::Rating,
                  "Next tab opens the dedicated Rating screen with Activity context and no query");
            const auto emptyTrend = more.update(Action::Left);
            check(!emptyTrend.redraw && !emptyTrend.clearDirections && !emptyTrend.refreshActivity &&
                  more.state().selectedTrendDay == -1,
                  "Empty trend ignores navigation safely and allows held input without querying");
            more.update(Action::PreviousActivityTab);
            auto withTrend = calendar();
            withTrend.ratingTrend = {{"2026-10-26", 1, 1500}, {"2026-10-28", 3, 1510}};
            more.refreshActivity(withTrend);
            more.update(Action::NextActivityTab);
            check(more.state().selectedTrendDay == 1, "Trend starts on latest available active day");
            check(!more.update(Action::Right).redraw && !more.update(Action::Up).redraw &&
                  !more.update(Action::DownLeft).redraw && !more.update(Action::CycleActivity).redraw,
                  "Trend ignores boundaries, vertical/diagonal movement and calendar shading toggle");
            check(more.update(Action::Left).redraw && more.state().selectedTrendDay == 0 &&
                  !more.update(Action::Left).redraw, "Trend steps active days without wrapping");
            more.update(Action::Retry);
            check(more.state().screen == Screen::Calendar && more.selectedDay()->date == "2026-10-28" && more.state().solvedOnly,
                  "L returns to calendar preserving its selection and shading");
            more.update(Action::Next);
            check(more.state().selectedTrendDay == 0, "Toggling preserves inspected trend day");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::More, "Back from trend returns to options");
            more.update(Action::Confirm);
            check(more.state().screen == Screen::Calendar, "Reopening activity starts in calendar view");
            more.refreshActivity(calendar());
            for (auto action : {Action::Left, Action::Up, Action::DownRight, Action::Right, Action::UpLeft}) {
                const auto step = actionDirection(action);
                const int expected = more.activity().move(more.state().selectedDay, step.x, step.y);
                const auto result = more.update(action);
                check(more.state().selectedDay == expected && !result.refreshActivity && !result.clearDirections,
                      "Calendar actions use spatial navigation including diagonals and wrap");
            }
            const auto selected = more.selectedDay()->date;
            const auto toggled = more.update(Action::CycleActivity);
            check(toggled.redraw && !more.state().solvedOnly && more.selectedDay()->date == selected,
                  "View toggle preserves selection");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::More, "Calendar cancel returns to menu");
            check(more.update(Action::Confirm).refreshActivity, "Reopening calendar refreshes again");
            check(more.state().solvedOnly, "Reopening calendar resets to solutions");
            auto refreshed = calendar();
            refreshed.days.erase(refreshed.days.begin());
            more.refreshActivity(refreshed);
            check(more.selectedDay()->date == (selected == "2026-10-26" ? "2026-10-28" : selected),
                  "Refresh preserves selected date, not index; expired selection falls back to today");
            refreshed.days.erase(refreshed.days.begin());
            more.refreshActivity(refreshed);
            check(more.selectedDay()->date == "2026-10-28", "Removed selected dates fall back to today");
            more.refreshActivity({});
            check(!more.selectedDay() && more.state().selectedDay == -1, "Refresh to empty clears selection safely");
            more.update(Action::More);
            check(more.state().screen == Screen::Puzzle && more.state().solvedOnly,
                  "More from calendar returns directly to board and preserves activity view");
            more.update(Action::More);
            select(more, MoreItem::Credits); more.update(Action::Confirm);
            check(more.update(Action::Next).handled && more.state().screen == Screen::Credits,
                  "Credits swallow gameplay navigation");
            more.update(Action::More);
            check(more.state().screen == Screen::Puzzle, "More from Credits returns directly to board");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::Database);
            check(more.selectedRow().label == "Puzzles: All themes, All ratings", "Database row uses the requested name");
            const auto opened = more.update(Action::Confirm);
            check(opened.refreshDatabase && more.state().screen == Screen::Database, "Opening database requests one fresh snapshot");
            more.refreshDatabase({}, {10, 2, 3});
            more.refreshThemes({"fork", "mate", "mateIn1"});
            check(more.databaseSelection().themes.empty() && more.databaseSelection().minimum == 0 &&
                  more.databaseSelection().maximum == 4000, "Selection defaults to All themes and All ratings");
            check(more.databaseStatistics().attemptedPercent() == 20, "Overview has the actual selection progress");
            check(!more.update(Action::None).redraw && !more.update(Action::Up).redraw,
                  "Static database overview ignores no-op input");
            more.update(Action::Confirm);
            check(more.state().screen == Screen::Themes && more.state().themeSelection == 0, "Theme picker starts at All themes");
            check(!more.update(Action::Up).redraw && !more.update(Action::Confirm).themesChanged,
                  "Top boundary and selecting unchanged All themes are no-ops");
            check(!more.update(Action::Down).clearDirections, "Theme picker supports held-direction scrolling");
            check(more.update(Action::Confirm).themesChanged && more.databaseSelection().themes == std::vector<std::string>{"fork"},
                  "First specific theme replaces All themes");
            more.update(Action::Right); more.update(Action::Confirm);
            check(more.databaseSelection().themes == std::vector<std::string>({"fork", "mate"}), "Multiple themes can be selected");
            more.update(Action::Confirm);
            check(more.databaseSelection().themes == std::vector<std::string>{"fork"}, "Confirm toggles a selected theme off");
            more.update(Action::Left); more.update(Action::Confirm);
            check(more.databaseSelection().themes.empty(), "Removing the final theme restores All themes");
            more.update(Action::Confirm); more.update(Action::Up);
            check(more.update(Action::Confirm).themesChanged && more.databaseSelection().themes.empty(), "All themes clears specific selections");
            more.update(Action::Down);
            for (int i = 0; i < 20; ++i) more.update(Action::Right);
            check(more.state().themeSelection == 3 && !more.update(Action::Down).redraw, "Picker clamps at final theme");
            check(!more.update(Action::Next).redraw && !more.update(Action::Retry).redraw, "Picker cannot navigate gameplay");
            const auto backed = more.update(Action::Cancel);
            check(more.state().screen == Screen::Database && backed.refreshNearby && !backed.refreshDatabase,
                  "Leaving an edited picker refreshes only nearby counts");
            more.update(Action::Confirm);
            check(!more.update(Action::Cancel).refreshNearby, "Leaving an unchanged picker keeps the overview counts");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::More && more.selectedRow().item == MoreItem::Database,
                  "Overview back preserves Options selection");
            more.update(Action::Confirm); more.update(Action::Confirm); more.update(Action::More);
            check(more.state().screen == Screen::Puzzle, "SELECT/TAB returns directly from picker to puzzle");
            check(PuzzleDatabaseStats{}.attemptedPercent() == 0, "Empty selection percentage is defined");
        }
        for (int count : {0, 1, 2, 3, 4, 23, 24, 28, 100}) {
            constexpr int columns = 3;
            MoreScreen more;
            check(more.themeColumns() == columns, "Theme picker always uses three columns");
            std::vector<std::string> themes;
            for (int i = 0; i < count; ++i) themes.push_back("theme" + std::to_string(100+i));
            more.refreshThemes(themes);
            more.update(Action::More); select(more, MoreItem::Database);
            more.update(Action::Confirm); more.update(Action::Confirm);
            check(!more.update(Action::Left).redraw && !more.update(Action::Right).redraw,
                  "All themes is a separate row without horizontal navigation");
            more.update(Action::Down);
            check(more.state().themeSelection == (count ? 1 : 0), "Down enters the first alphabetic theme or stays on an empty picker");
            if (!count) continue;
            const auto right = more.update(Action::Right);
            check(more.state().themeSelection == (count > 1 ? 2 : 1) && right.redraw == (count > 1),
                  "Right selects the next alphabetic theme in the same row");
            more.update(Action::Up);
            check(more.state().themeSelection == 0, "Up from either first-row column reaches All themes");
            more.update(Action::Down);
            for (int i = 1; i <= count; ++i) {
                more.update(Action::Confirm);
                check(more.databaseSelection().themes.back() == themes[i-1], "Grid navigation follows alphabetic row order");
                const int row = (i-1)/columns;
                check(row >= more.firstThemeRow() && row < more.firstThemeRow()+MoreScreen::themeVisibleRows,
                      "Scrolling keeps the selected row visible");
                if (i % columns && i < count) more.update(Action::Right);
                else if (i < count) {
                    more.update(Action::Down);
                    while ((more.state().themeSelection - 1) % columns) more.update(Action::Left);
                }
            }
            check(!more.update(Action::Down).redraw && !more.update(Action::Right).redraw,
                  "Final-row boundaries do not wrap or select a blank cell");
            for (int i = 0; i < count; ++i) more.update(Action::Up);
            check(more.state().themeSelection == 0 && more.firstThemeRow() == 0, "Up returns to All themes and the first page");
        }
        {
            MoreScreen more;
            std::vector<std::string> themes;
            for (int i = 0; i < 100; ++i) themes.push_back("theme" + std::to_string(100+i));
            more.refreshThemes(themes);
            more.update(Action::More); select(more, MoreItem::Database);
            more.update(Action::Confirm); more.update(Action::Confirm);
            more.update(Action::Down);
            for (int row = 1; row < MoreScreen::themeVisibleRows; ++row) {
                more.update(Action::Down);
                check(more.firstThemeRow() == 0, "Down moves within the initial viewport without scrolling");
            }
            more.update(Action::Down);
            check(more.firstThemeRow() == 1, "Down past the bottom scrolls by one row");
            more.update(Action::Down);
            check(more.firstThemeRow() == 2, "Continued downward navigation advances the viewport");
            more.update(Action::Right);
            more.update(Action::Confirm);
            check(more.firstThemeRow() == 2, "Horizontal movement and toggles preserve the viewport");
            for (int row = 0; row < MoreScreen::themeVisibleRows - 1; ++row) {
                more.update(Action::Up);
                check(more.firstThemeRow() == 2, "Up moves through the viewport without scrolling until its top edge");
            }
            more.update(Action::Up);
            check(more.firstThemeRow() == 1, "Up past the top scrolls upward by one row");
            more.update(Action::Down);
            check(more.firstThemeRow() == 1, "Reversing downward at the top does not scroll");
            for (int i = 0; i < 100; ++i) more.update(Action::Down);
            const int bottom = more.firstThemeRow();
            check(bottom > 0 && !more.update(Action::Down).redraw && more.firstThemeRow() == bottom,
                  "Bottom boundary is a no-op without viewport movement");
            more.update(Action::Up);
            check(more.firstThemeRow() == bottom, "Up from the last page keeps that page stationary");
            more.refreshThemes({"fork", "mate"});
            check(more.state().themeSelection == 2 && more.firstThemeRow() == 0,
                  "Shrinking a theme catalog clamps the selection and viewport");
            more.refreshThemes(themes);
            for (int i = 0; i < 20; ++i) more.update(Action::Down);
            check(more.firstThemeRow() > 0, "Restored long catalog can scroll again");
            more.update(Action::Cancel);
            more.update(Action::Confirm);
            check(more.state().themeSelection == 0 && more.firstThemeRow() == 0,
                  "Reopening the picker resets both selection and viewport");
            more.refreshThemes({});
            check(more.state().themeSelection == 0 && more.firstThemeRow() == 0 && !more.update(Action::Down).redraw,
                  "Empty catalog keeps the viewport at All themes");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::Database); more.update(Action::Confirm);
            check(more.update(Action::Down).redraw && more.state().databaseRow == 1,
                  "Database overview can focus the rating filter");
            more.update(Action::Confirm);
            check(more.state().screen == Screen::Ratings && more.state().ratingSelection == 0,
                  "Rating filter opens a picker at All ratings");
            check(!more.update(Action::Confirm).ratingsChanged && !more.update(Action::Up).redraw,
                  "Unchanged All ratings and top boundary do not write/redraw");
            more.update(Action::Down);
            check(more.ratingRowLabel(RatingField::Minimum).find("450") != std::string::npos &&
                  more.ratingRowLabel(RatingField::Maximum).find("2800") != std::string::npos,
                  "Numeric picker previews its allowed limits while All ratings stays unrestricted");
            check(more.update(Action::Left).ratingsChanged && more.databaseSelection().minimum == 450 &&
                  more.databaseSelection().maximum == 2800 && !more.update(Action::Left).ratingsChanged,
                  "Editing a limit activates the numeric range and clamps at 450");
            auto changed = more.update(Action::Right);
            check(changed.ratingsChanged && changed.redraw && !changed.clearDirections &&
                  more.databaseSelection().minimum == 500, "Minimum adjusts by 50 and supports held input");
            more.update(Action::Down); more.update(Action::Left);
            check(more.databaseSelection().maximum == 2750, "Maximum adjusts by 50");
            more.update(Action::Up);
            for (int i = 0; i < 100; ++i) more.update(Action::Right);
            check(more.databaseSelection().minimum == 2750 && !more.update(Action::Right).redraw,
                  "Minimum cannot cross maximum and boundary input is idle");
            more.update(Action::Down);
            check(!more.update(Action::Left).ratingsChanged, "Maximum cannot cross minimum");
            more.update(Action::Right);
            check(more.databaseSelection().maximum == 2800 && !more.update(Action::Right).redraw,
                  "Maximum clamps at 2800");
            more.update(Action::Up); more.update(Action::Up);
            check(more.update(Action::Confirm).ratingsChanged && more.databaseSelection().minimum == 0 &&
                  more.databaseSelection().maximum == 4000, "All ratings removes the complete rating restriction");
            check(!more.update(Action::Confirm).ratingsChanged && !more.update(Action::UpRight).redraw &&
                  !more.update(Action::Next).redraw && !more.update(Action::Retry).redraw,
                  "No-op and unrelated picker inputs do not write or touch gameplay");
            more.update(Action::Cancel);
            check(more.state().screen == Screen::Database && more.state().databaseRow == 1,
                  "Back from ratings retains overview focus");
            more.update(Action::Confirm); more.update(Action::More);
            check(more.state().screen == Screen::Puzzle, "SELECT/TAB exits the rating picker to play");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::SelectionMode);
            const int index = more.state().selection;
            check(index == 2 && more.selectedRow().label == "Next puzzle selection: Adjust (normal)",
                  "Selection and difficulty share one row");
            for (int i = 0; i < 5; ++i) {
                const auto difficulty = static_cast<Difficulty>(i);
                more.configure(SelectionMode::AutoAdjust, difficulty);
                check(more.selectedRow().label == "Next puzzle selection: Adjust (" + difficultyLabel(difficulty) + ")" &&
                      more.update(Action::Confirm).puzzleAction == Action::CycleSelectionMode,
                      "Every Adjust difficulty is available from the selection row");
            }
            more.configure(SelectionMode::Random, Difficulty::Easiest);
            check(more.state().selection == index && more.rows().size() == 7 &&
                  more.selectedRow().label == "Next puzzle selection: Random" &&
                  more.update(Action::Right).puzzleAction == Action::CycleSelectionMode,
                   "Random occupies the sixth choice on the same row");
            check(more.update(Action::Left).puzzleAction == Action::PreviousSelectionMode,
                  "Left selects the previous combined selection/difficulty choice");
        }
        {
            MoreScreen more;
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::TakeBack,
                           PracticeMode::Review, ReviewHorizon::ThreeMonths, 42);
            check(more.rows().size() == 6 && more.rows()[0].label == "Practice mode: Review your mistakes" &&
                  more.rows()[1].item == MoreItem::ReviewHorizon && more.rows()[1].label == "Review period: 90 days (42 puzzles)",
                  "Review mode adds its rolling-horizon choice directly after practice mode");
            check(std::none_of(more.rows().begin(), more.rows().end(), [](const MoreRow& value) {
                      return value.item == MoreItem::Database;
                  }), "Review mode hides theme and rating filters");
            check(std::none_of(more.rows().begin(), more.rows().end(), [](const MoreRow& value) {
                      return value.item == MoreItem::SelectionMode;
                  }), "Review mode hides next-puzzle selection controls");
            more.update(Action::More);
            check(more.update(Action::Confirm).puzzleAction == Action::CyclePracticeMode,
                  "Practice mode emits its typed preference action");
            more.update(Action::Down);
            check(more.update(Action::Right).puzzleAction == Action::CycleReviewHorizon,
                  "Review period supports horizontal cycling");
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::TakeBack,
                           PracticeMode::Regular, ReviewHorizon::ThreeMonths);
            check(row(more, MoreItem::Database).label == "Puzzles: All themes, All ratings",
                  "Returning to Regular practice restores the unchanged filter row");
            check(row(more, MoreItem::SelectionMode).label == "Next puzzle selection: Adjust (normal)",
                   "Returning to Regular practice restores the unchanged selection mode");
        }
        {
            MoreScreen more;
            more.configure(SelectionMode::AutoAdjust, Difficulty::Normal, WrongMoveMode::TakeBack,
                           PracticeMode::Streak, ReviewHorizon::Week, 0, true);
            check(more.rows().front().label == "Practice mode: Puzzle Streak" &&
                  std::none_of(more.rows().begin(), more.rows().end(), [](const MoreRow& value) {
                      return value.item == MoreItem::Database || value.item == MoreItem::SelectionMode;
                  }), "Puzzle Streak hides regular filter and selection controls");
            more.update(Action::More);
            auto update = more.update(Action::Confirm);
            check(update.handled && more.state().confirmEndStreak && update.puzzleAction == Action::None,
                  "Changing an active Puzzle Streak asks for confirmation");
            more.update(Action::Right);
            update = more.update(Action::Confirm);
            check(!more.state().confirmEndStreak && update.puzzleAction == Action::CyclePracticeMode,
                  "Explicit End streak confirmation emits the mode change");
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::WrongMove);
            const auto index = more.state().selection;
            PuzzleFilter filter;
            filter.themes = {"fork", "mate", "short", "endgame", "fork"};
            more.refreshSelection(filter);
            check(row(more, MoreItem::Database).label == "Puzzles: 4 themes, All ratings", "Summary counts distinct selected themes");
            filter.minimum = 1250; filter.maximum = 1900;
            more.refreshSelection(filter);
            check(row(more, MoreItem::Database).label == "Puzzles: 4 themes, 1250-1900", "Summary combines themes and ratings");
            filter.themes.clear(); more.refreshSelection(filter);
            check(row(more, MoreItem::Database).label == "Puzzles: All themes, 1250-1900", "Summary shows ratings with All themes");
            filter = {}; filter.themes = {"fork"}; more.refreshSelection(filter);
            check(row(more, MoreItem::Database).label == "Puzzles: 1 theme, All ratings", "Summary includes singleton CLI theme and singular label");
            more.configure(SelectionMode::Random, Difficulty::Hard);
            check(row(more, MoreItem::Database).label == "Puzzles: 1 theme, All ratings" && more.state().selection == index,
                  "Mode changes retain the summary and selected Options item");
            more.refreshSelection({});
            check(row(more, MoreItem::Database).label == "Puzzles: All themes, All ratings" && more.selectedRow().item == MoreItem::WrongMove,
                  "Clearing filters restores the default summary without moving focus");
        }
        {
            MoreScreen more;
            for (const auto& example : std::vector<std::pair<SoundSettings, std::string>>{
                     {{false, SolutionSound::Off}, "Sounds: None"},
                     {{true, SolutionSound::Off}, "Sounds: Moves"},
                     {{false, SolutionSound::AnyPuzzle}, "Sounds: All solutions"},
                     {{true, SolutionSound::AnyPuzzle}, "Sounds: Moves + All solutions"},
                     {{false, SolutionSound::StreakOnly}, "Sounds: Streak solutions"},
                     {{true, SolutionSound::StreakOnly}, "Sounds: Moves + Streak solutions"}}) {
                more.refreshSounds(example.first);
                check(row(more, MoreItem::Sounds).label == example.second, "Options summarizes every sound combination");
                more.configure(SelectionMode::Random, Difficulty::Hard, WrongMoveMode::TakeBack, PracticeMode::Review);
                check(row(more, MoreItem::Sounds).label == example.second, "Rebuilding Options retains the sound summary");
                more.configure(SelectionMode::AutoAdjust, Difficulty::Normal);
            }
        }
        {
            MoreScreen more;
            more.update(Action::More); select(more, MoreItem::Sounds);
            check(more.selectedRow().help == "Choose when to play sounds for moves and puzzle results." &&
                  more.selectedRow().label == "Sounds: Streak solutions",
                  "Sounds shows the default setting and contextual helper text in Options");
            check(more.update(Action::Confirm).redraw && more.state().screen == Screen::Sounds,
                  "Sounds opens its own submenu");
            check(more.soundRows().size() == 2 && more.soundSettings() == SoundSettings{} &&
                  more.soundRows()[0].label == "After moves: Off" &&
                  more.soundRows()[1].label == "After puzzle solution: Puzzle streak only", "Sound defaults and labels");
            check(!more.update(Action::Up).redraw && !more.update(Action::UpRight).soundsChanged &&
                  !more.update(Action::Next).redraw, "Submenu boundaries and unrelated input are no-ops");
            check(more.update(Action::Confirm).soundsChanged && more.soundSettings().moves &&
                  row(more, MoreItem::Sounds).label == "Sounds: Moves + Streak solutions", "Confirm toggles move sound and updates Options summary");
            check(more.update(Action::Left).soundsChanged && !more.soundSettings().moves, "Left toggles move sound");
            more.update(Action::Down);
            check(more.update(Action::Right).soundsChanged && more.soundSettings().solution == SolutionSound::AnyPuzzle,
                  "Right selects any puzzle solution");
            more.update(Action::Confirm);
            check(more.soundSettings().solution == SolutionSound::Off, "Solution sound wraps to Off");
            more.update(Action::Left);
            check(more.soundSettings().solution == SolutionSound::AnyPuzzle, "Left cycles solution settings backwards");
            const auto settings = more.soundSettings();
            check(!more.update(Action::Cancel).soundsChanged && more.state().screen == Screen::More &&
                  more.selectedRow().item == MoreItem::Sounds, "Back preserves Options focus without changing settings");
            more.update(Action::Confirm);
            check(more.state().soundSelection == 0 && more.soundSettings() == settings, "Reopening preserves settings");
            more.update(Action::More);
            check(more.state().screen == Screen::Puzzle, "Tab/SELECT exits directly to puzzle");
        }
        std::cout << "SDL-free More screen tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

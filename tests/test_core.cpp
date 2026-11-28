#include "puzzle.hpp"
#include "animation.hpp"
#include "window.hpp"
#include "layout.hpp"
#include "input.hpp"
#include "controls.hpp"
#include "sidebar.hpp"
#include <iostream>

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main() {
    check(pocket::logicalScreenWidth == 960 && pocket::logicalScreenHeight == 720 &&
          pocket::boardSize == 720 && pocket::boardSquareSize == 90 && pocket::sidebarWidth == 240,
          "Shared layout preserves the 960x720 canvas, full-height board and 240px sidebar");
    check(pocket::boardSquareSize*pocket::boardSquaresPerSide == pocket::boardSize &&
          pocket::boardSize+pocket::sidebarWidth == pocket::logicalScreenWidth &&
          pocket::sidebarTextLeft == pocket::boardSize+pocket::sidebarTextInset,
          "Board and sidebar dimensions derive consistently from the logical canvas");
    check(pocket::themeLabels("  cornerMate mateIn4 masterVsMaster capturingDefender veryLong  ") ==
          std::vector<std::string>({"Corner mate", "Mate in 4", "Master vs master", "Capturing defender", "Very long"}),
          "Theme labels preserve every tag and make camel case/numbers readable");
    check(pocket::themeLabels("").empty(), "Empty theme metadata stays empty");
    check(pocket::themeLabels(std::string("bad\x01tag", 7)) == std::vector<std::string>({"Bad?tag"}),
          "Unsupported metadata characters cannot reach the bitmap font");
    const auto measure = [](const std::string& value) { return static_cast<int>(value.size()); };
    check(pocket::sidebarThemesTop == 156 && pocket::sidebarThemeLineHeight == normalTextLineHeight &&
          pocket::sidebarThemeLineHeight == 26 && pocket::sidebarThemeLineLimit == 9,
          "Themes use normal body spacing and fit above fixed completion feedback");
    check(pocket::wrapThemeLabel("Queen rook endgame", measure, 12) ==
          std::vector<std::string>({"Queen rook", "endgame"}),
          "Long readable themes wrap at words without clipping or dropping tags");
    check(pocket::wrapThemeLabel("Abcdefghij", measure, 4) == std::vector<std::string>({"Abcd", "efgh", "ij"}),
          "Unknown overlong single words are split safely");
    const std::string maximumThemes = "advancedPawn attraction crushing deflection discoveredAttack discoveredCheck exposedKing intermezzo kingsideAttack middlegame promotion sacrifice veryLong";
    check(pocket::themeLabels(maximumThemes).size() == 13, "Metadata retains every tag from the largest exported catalog example");
    const auto displayed = pocket::themeList(maximumThemes, measure);
    check(displayed.count == 12 && displayed.lines == std::vector<std::string>({
          "Advanced pawn, Attraction, Crushing, Deflection, Discovered attack, Discovered check, Exposed king, Intermezzo, Kingside attack, Middlegame, Promotion, Sacrifice"}),
          "Presentation joins all fitting filtered themes with comma-space separators in catalog order");
    const auto shortThemes = pocket::themeList("fork pin", measure, 15);
    check(shortThemes.count == 2 && shortThemes.lines == std::vector<std::string>({"Fork, Pin"}),
          "Multiple short themes share a line without a trailing separator");
    const auto wrapped = pocket::themeList("queenRookEndgame fork pin attraction skewer quietMove endgame opening sacrifice", measure, 12);
    check(wrapped.count == 9 && wrapped.lines == std::vector<std::string>({
          "Queen rook", "endgame,", "Fork, Pin,", "Attraction,", "Skewer,", "Quiet move,", "Endgame,", "Opening,", "Sacrifice"}),
          "More than eight themes can share the available paragraph height");
    std::string fullHeightTags;
    for (size_t i = 0; i < pocket::sidebarThemeLineLimit; ++i) {
        if (i) fullHeightTags += ' ';
        fullHeightTags += static_cast<char>('a'+i);
    }
    const auto exactHeight = pocket::themeList(fullHeightTags, measure, 2);
    const auto overflow = pocket::themeList(fullHeightTags + " z", measure, 2);
    check(exactHeight.count == pocket::sidebarThemeLineLimit && exactHeight.lines.size() == pocket::sidebarThemeLineLimit &&
          overflow.count == exactHeight.count && overflow.lines == exactHeight.lines &&
          overflow.lines.back() == std::string(1, static_cast<char>('A'+pocket::sidebarThemeLineLimit-1)) &&
          overflow.bottom+12 <= pocket::sidebarCompletedFeedbackTop,
          "Exact height fit is accepted and overflow stops at a complete theme without a trailing comma");
    const auto oversized = pocket::themeList(std::string(49, 'x'), measure, 4);
    check(oversized.count == 0 && oversized.lines.empty() && oversized.bottom == pocket::sidebarThemesTop,
          "A single theme taller than the available space cannot overlap completion feedback");
    const std::string lengthTags = "mate oneMove short long veryLong mateIn1 mateIn2 mateIn3 mateIn4 mateIn5";
    const auto lengthOnly = pocket::themeList(lengthTags, measure);
    check(lengthOnly.count == 0 && lengthOnly.lines.empty() && lengthOnly.bottom == pocket::sidebarThemesTop,
          "Length-only metadata produces no completion paragraph or spacing");
    check(pocket::themeLabels(lengthTags).size() == 10, "Filtering does not change raw theme formatting or metadata");
    const auto filtered = pocket::themeList(lengthTags + " fork pin mate skewer promotion attraction deflection endgame opening", measure);
    check(filtered.count == 8 && filtered.lines == std::vector<std::string>({
          "Fork, Pin, Skewer, Promotion, Attraction, Deflection, Endgame, Opening"}),
          "Mate and length tags are removed before measuring while tactical themes remain");
    check(pocket::themeList("mate", measure).lines.empty() &&
          pocket::themeList("mate backRankMate", measure).lines == std::vector<std::string>({"Back rank mate"}),
          "Generic mate is hidden but specific mating patterns remain visible");
    const auto emptyThemes = pocket::themeList("  ", measure);
    check(emptyThemes.count == 0 && emptyThemes.lines.empty() && emptyThemes.bottom == pocket::sidebarThemesTop,
          "Empty metadata produces no paragraph or extra spacing");
    check(wrapped.bottom == pocket::sidebarThemesTop + static_cast<int>(wrapped.lines.size())*pocket::sidebarThemeLineHeight,
          "Paragraph spacing follows wrapped lines rather than tag count");
    check(wrapped.bottom+12 <= pocket::sidebarCompletedFeedbackTop &&
          pocket::sidebarCompletedFeedbackTop+54+14 < pocket::sidebarControlsTop,
          "Wrapped themes and completion warnings fit above the fixed controls");
    check(pocket::sidebarControlsTop+6*24+14 < 666,
          "All seven solving-control lines fit above the fixed Options footer");
    for (bool handheld : {false, true}) for (bool demo : {false, true}) for (bool complete : {false, true}) {
        const auto controls = pocket::sidebarControls(handheld, demo, complete);
        check(controls.find("exit") == std::string::npos && controls.find("Start") == std::string::npos &&
              controls.find("Esc") == std::string::npos,
              "No profile or solve/demo state advertises app exit");
        const int lastLine = static_cast<int>(std::count(controls.begin(), controls.end(), '\n'));
        check(pocket::sidebarControlsTop+lastLine*24+14 < 666,
              "Every profile and solve/demo state fits at the same fixed controls position");
    }
    pocket::TriggerInput trigger;
    check(!trigger.set(1, 15999) && trigger.set(1, 16000), "Trigger activates at press threshold");
    check(!trigger.set(1, 32767) && !trigger.set(1, 12000) && !trigger.set(1, 15999), "Held trigger must not repeat or jitter");
    check(trigger.set(2, 32000), "Separate controllers have independent trigger state");
    check(!trigger.set(1, 8000) && trigger.set(1, 20000), "Release rearms trigger");
    trigger.remove(1);
    check(trigger.set(1, 20000), "Unplugging controller clears trigger latch");
    trigger.clear();
    check(trigger.set(2, 20000), "Focus reset clears all trigger latches");
    for (bool demonstration : {false, true}) for (bool complete : {false, true}) {
        const auto desktop = pocket::sidebarControls(false, demonstration, complete) +
            pocket::completionControl(false) + pocket::promotionControls(false) + pocket::difficultyHint(false, pocket::Difficulty::Normal);
        for (const auto* handheldKey : {"D-pad", "A:", "B:", "Y:", "L:", "X:", "ZL:", "Start:"})
            check(desktop.find(handheldKey) == std::string::npos, "Desktop must not display handheld keys");
        check(desktop.find("D: difficulty normal") != std::string::npos, "Desktop difficulty key hint");
        const auto handheld = pocket::sidebarControls(true, demonstration, complete) +
            pocket::completionControl(true) + pocket::promotionControls(true) + pocket::difficultyHint(true, pocket::Difficulty::Normal);
        for (const auto* desktopKey : {"Enter", "Arrows", "Backspace", "Esc", "H:", "N:", "D: difficulty"})
            check(handheld.find(desktopKey) == std::string::npos, "Handheld must not display desktop keys");
        check(handheld.find("X: difficulty normal") != std::string::npos, "Handheld difficulty key hint");
        check(handheld.find("ZL:") == std::string::npos, "Removed trigger shortcut is not advertised");
        if (!demonstration && !complete)
            check(desktop.find("H: Hint/Solution") != std::string::npos && handheld.find("Y: Hint/Solution") != std::string::npos,
                  "Both profiles advertise the assistance chooser");
        if (complete) {
            const auto controls = pocket::sidebarControls(false, demonstration, complete);
            check(controls.find("Hint/Solution") == std::string::npos &&
                   std::count(controls.begin(), controls.end(), '\n') == (demonstration ? 3 : 1),
                  "Completed screens keep only relevant navigation controls so the full theme list fits");
        }
    }
    auto difficulty = pocket::Difficulty::Easiest;
    for (const auto* label : {"easier", "easy", "normal", "hard", "harder"}) {
        for (bool handheld : {false, true})
            check(pocket::difficultyHint(handheld, difficulty) == std::string(handheld ? "X" : "D") + ": difficulty " + label,
                  "Difficulty footer combines key and lowercase mode on one line");
        difficulty = pocket::nextDifficulty(difficulty);
    }
    check(difficulty == pocket::Difficulty::Easiest, "Difficulty wraps from harder to easier");
    for (bool handheld : {false, true}) {
        for (auto mode : {pocket::SelectionMode::AutoAdjust, pocket::SelectionMode::Random})
            check(pocket::puzzleSelectionHint(handheld, difficulty, mode, true) == "Reviewing mistakes",
                  "Review footer replaces selection controls in both input profiles and selection modes");
        check(pocket::puzzleSelectionHint(handheld, difficulty, pocket::SelectionMode::AutoAdjust, false) ==
                  pocket::difficultyHint(handheld, difficulty), "Regular practice retains its difficulty hint");
        check(pocket::puzzleSelectionHint(handheld, difficulty, pocket::SelectionMode::Random, false) ==
                  "Selection: Random", "Regular random practice retains its selection label");
    }
    check(pocket::wrapBoardStep(0, -1) == 7, "Cursor did not wrap left/top");
    check(pocket::wrapBoardStep(7, 1) == 0, "Cursor did not wrap right/bottom");
    for (int coordinate = 0; coordinate < 8; ++coordinate) {
        check(pocket::wrapBoardStep(coordinate, 0) == coordinate, "Wrapping changed stationary axis");
        check(pocket::wrapBoardStep(pocket::wrapBoardStep(coordinate, -1), 1) == coordinate,
              "Wrapped steps are not reversible");
        int wrapped = coordinate;
        for (int i = 0; i < 8; ++i) wrapped = pocket::wrapBoardStep(wrapped, 1);
        check(wrapped == coordinate, "Eight steps did not circle the board");
    }
    using Input = pocket::DirectionInput;
    Input input;
    input.set(0, Input::Right, true, 0);
    check(input.nextDelay(0) == 0, "Pending tap must wake immediately");
    check(input.take(0) == pocket::DirectionStep{1, 0}, "Initial direction step");
    check(input.nextDelay(0) == Input::delay && input.nextDelay(349) == 1 && input.nextDelay(351) == 0,
          "Repeat deadline must report and clamp its remaining delay");
    check(input.take(349) == pocket::DirectionStep{}, "Repeat before delay");
    check(input.take(350) == pocket::DirectionStep{1, 0}, "Missing delayed repeat");
    check(input.take(449) == pocket::DirectionStep{}, "Repeat before interval");
    check(input.take(450) == pocket::DirectionStep{1, 0}, "Missing repeat interval");
    input.set(0, Input::Right, true, 455);
    check(input.take(455) == pocket::DirectionStep{}, "Duplicate keydown added a step");
    input.set(0, Input::Up, true, 460);
    check(input.take(460) == pocket::DirectionStep{1, -1}, "Held diagonal");
    check(input.take(810) == pocket::DirectionStep{1, -1}, "Diagonal repeat");
    input.set(0, Input::Right, false, 820);
    check(input.take(1170) == pocket::DirectionStep{0, -1}, "Releasing one diagonal axis");
    input.set(0, Input::Up, false, 1180);
    check(input.take(2000) == pocket::DirectionStep{}, "Release did not stop repeat");
    check(!input.nextDelay(2000), "Released directions must not retain a wait deadline");
    input.clear();
    input.set(0, Input::Up, true, 0);
    input.set(0, Input::Right, true, 0);
    input.set(0, Input::Up, false, 0);
    input.set(0, Input::Right, false, 0);
    check(input.take(0) == pocket::DirectionStep{1, -1}, "Same-frame diagonal tap");
    check(input.take(1000) == pocket::DirectionStep{}, "Tap became a held direction");
    input.set(0, Input::Left, true, 0);
    input.set(1, Input::Right, true, 0);
    check(input.take(0) == pocket::DirectionStep{}, "Opposite directions must cancel");
    input.clear();
    check(input.take(1000) == pocket::DirectionStep{}, "Reset retained held input");
    input.set(-1, Input::Right, true, 0);
    input.set(0, Input::Right, true, 0);
    input.take(0);
    input.set(0, Input::Right, false, 1);
    check(input.take(350) == pocket::DirectionStep{1, 0}, "One device released another's hold");
    check(input.take(10000) == pocket::DirectionStep{1, 0}, "Slow frame lost held direction");
    check(input.take(10000) == pocket::DirectionStep{}, "Slow frame caused repeat burst");
    auto puzzles = pocket::loadPuzzles("data/sample.tsv");
    for (const char* fen : {"8/8/8/8/8/8/8/8 w - - 0 1",
                           "7k/8/8/8/8/8/8/K6P w - - 0 1",
                           "7k/8/8/8/8/8/8/K8 w - - 0 1",
                           "7k/8/8/8/8/8/8/K7 w - - 0 99999999999999999999",
                           "8/8/8/8/8/8/7k/7K w - - 0 1"}) {
        auto malformed = puzzles.front();
        malformed.fen = fen;
        bool rejected = false;
        try { pocket::validatePuzzle(malformed); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected, "Malformed FEN reached the chess library unchecked");
    }
    check(puzzles.size() == 10, "Sample count");
    for (const auto& puzzle : puzzles) {
        pocket::Session session(puzzle);
        const auto before = session.board.getFen();
        check(!session.play("a1a1"), "Reject invalid move");
        check(session.board.getFen() == before, "Wrong move changed board");
        check(session.ply == 1, "First database move is setup");
        while (!session.solved) check(session.play(puzzle.moves[session.ply]), "Solution rejected");
        check(!session.play("a1a1"), "Completed puzzle accepted move");
        pocket::Animations opening;
        opening.startPuzzle(puzzle);
        check(opening.active(), "Opening setup must animate");
        check(opening.board(session.board).getFen() == chess::Board(puzzle.fen).getFen(), "Opening FEN skipped");
        opening.advance(300);
        check(opening.current()->progress() == 0, "Missing initial hold");
        opening.advance(110);
        check(opening.current()->progress() == 0.5, "Opening animation midpoint");
        opening.advance(110);
        pocket::Session initial(puzzle);
        check(!opening.active() && opening.board(initial.board).getFen() == initial.board.getFen(), "Opening setup landed incorrectly");
        check(initial.ply == 1 && !initial.solved, "Opening consumed a solution move");
    }
    // Two possible mates in one: accept either, not only the recorded move.
    pocket::Puzzle alternate{"mate", "7k/5K2/8/6Q1/8/8/8/8 b - - 0 1", "0", "mateIn1", {"h8h7", "g5g7"}};
    pocket::Session mate(alternate);
    check(mate.play("g5g7") && mate.solved, "Mate in one");
    pocket::Session other(alternate);
    check(other.play("g5h5") && other.solved, "Alternative mate");
    chess::Board castle("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    castle.makeMove(pocket::legalMove(castle, "e1g1"));
    check(castle.at(chess::Square("f1")) == chess::Piece::WHITEROOK, "Castling rook");
    chess::Board ep("7k/8/8/3pP3/8/8/8/K7 w - d6 0 2");
    ep.makeMove(pocket::legalMove(ep, "e5d6"));
    check(ep.at(chess::Square("d5")) == chess::Piece::NONE, "En passant capture");
    chess::Board promotion("7k/P7/8/8/8/8/8/K7 w - - 0 1");
    promotion.makeMove(pocket::legalMove(promotion, "a7a8n"));
    check(promotion.at(chess::Square("a8")) == chess::Piece::WHITEKNIGHT, "Underpromotion");
    pocket::Session turn(puzzles[0]);
    const auto playerBoard = turn.board;
    pocket::MoveAnimation player(playerBoard, "a2e6");
    check(player.hides(chess::Square("a2").index()), "Moving piece drawn twice");
    player.elapsed = 110;
    check(player.progress() == 0.5, "Animation midpoint");
    check(player.board().getFen() == playerBoard.getFen(), "Board jumped ahead during motion");
    player.elapsed = 220;
    check(!player.moving() && !player.hides(chess::Square("a2").index()), "Animation failed to land");
    check(player.board().at(chess::Square("e6")) == chess::Piece::WHITEBISHOP, "Animated landing square");
    pocket::Animations sequence;
    sequence.reset(puzzles[0].moves[0]);
    check(sequence.lastMove() == "e8d7", "Initial opponent move highlight");
    sequence.add(playerBoard, "a2e6");
    sequence.add(player.after, "d7d8");
    sequence.advance(220);
    check(sequence.lastMove() == "a2e6" && !sequence.current()->moving(), "Missing pause between moves");
    sequence.advance(90);
    check(sequence.lastMove() == "d7d8" && sequence.current()->progress() == 0, "Reply did not start sequentially");
    sequence.advance(110);
    check(sequence.current()->progress() == 0.5, "Opponent animation midpoint");
    sequence.advance(110);
    check(!sequence.active() && sequence.lastMove() == "d7d8", "Animations did not finish");
    sequence.add(playerBoard, "a2e6");
    sequence.reset("e8d7");
    check(!sequence.active() && sequence.lastMove() == "e8d7", "Restart did not clear animations");
    chess::Board castleBefore("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    auto destination = [](const chess::Board& board, const char* from, const char* to) {
        return pocket::legalDestination(board, chess::Square(from).index(), chess::Square(to).index());
    };
    check(destination(castleBefore, "e1", "g1"), "Legal castling destination rejected");
    check(!destination(castleBefore, "a1", "a1"), "Same-square destination accepted");
    check(!destination(castleBefore, "a1", "b2"), "Illegal rook movement accepted");
    check(!destination(castleBefore, "a1", "e1"), "Friendly occupied destination accepted");
    chess::Board pinned("4r2k/8/8/8/8/8/4R3/4K3 w - - 0 1");
    check(!destination(pinned, "e2", "f2"), "Pinned piece exposed its king");
    check(destination(pinned, "e2", "e8"), "Pinned piece cannot capture the pinning rook");
    chess::Board checked("7k/8/8/8/8/8/4r3/R3K3 w - - 0 1");
    check(!destination(checked, "a1", "a8"), "Move that leaves king in check accepted");
    check(destination(checked, "e1", "f1"), "Legal check evasion rejected");
    chess::Board blocked("7k/8/8/8/8/8/P7/R3K3 w - - 0 1");
    check(!destination(blocked, "a1", "a3"), "Rook jumped over own pawn");
    pocket::MoveAnimation castleMotion(castleBefore, "e1g1");
    check(castleMotion.pieces.size() == 2, "Castling must animate both pieces");
    check(castleMotion.hides(chess::Square("h1").index()), "Castling rook duplicated");
    check(castleMotion.after.getFen() == castle.getFen(), "Animated castle final board");
    chess::Board pawnBefore("7k/P7/8/8/8/8/8/K7 w - - 0 1");
    check(destination(pawnBefore, "a7", "a8"), "Legal promotion destination rejected");
    check(!destination(pawnBefore, "a7", "b8"), "Pawn promoted on empty diagonal");
    pocket::MoveAnimation pawnMotion(pawnBefore, "a7a8n");
    check(pawnMotion.pieces[0].piece == chess::Piece::WHITEPAWN, "Promotion must move pawn first");
    check(pawnMotion.after.getFen() == promotion.getFen(), "Animated promotion final board");
    chess::Board epBefore("7k/8/8/3pP3/8/8/8/K7 w - d6 0 2");
    check(destination(epBefore, "e5", "d6"), "Legal en passant destination rejected");
    pocket::MoveAnimation epMotion(epBefore, "e5d6");
    check(epMotion.after.getFen() == ep.getFen(), "Animated en passant final board");
    pocket::RejectedMove rejected;
    const auto rejectedFen = playerBoard.getFen();
    rejected.start(playerBoard, "a2b3");
    check(rejected.remaining == pocket::MoveAnimation::duration * 2, "Wrong move requires outbound and return legs");
    check(rejected.progress() == 0 && !rejected.returning(), "Rejected piece must start at origin");
    check(rejected.hides(chess::Square("a2").index()), "Rejected piece duplicated at origin");
    check(rejected.highlights(chess::Square("a2").index()) &&
          rejected.highlights(chess::Square("b3").index()), "Wrong move must highlight both endpoints");
    check(!rejected.highlights(chess::Square("a3").index()), "Wrong move highlighted another square");
    rejected.advance(110);
    check(rejected.progress() == 0.5 && !rejected.returning(), "Outbound midpoint");
    rejected.advance(110);
    check(rejected.progress() == 1 && rejected.returning(), "Rejected piece did not reach destination");
    check(rejected.highlights(chess::Square("a2").index()) && rejected.highlights(chess::Square("b3").index()),
          "Red endpoints disappeared at turnaround");
    rejected.advance(110);
    check(rejected.progress() == 0.5 && rejected.returning(), "Return midpoint");
    rejected.advance(110);
    check(!rejected.active() && rejected.progress() == 0, "Rejected piece did not return");
    check(playerBoard.getFen() == rejectedFen, "Rejected preview mutated board");
    rejected.start(playerBoard, "a2b3"); rejected.clear();
    check(!rejected.active(), "Wrong-move reset failed");
    rejected.start(castleBefore, "e1g1");
    check(rejected.pieces.size() == 2, "Rejected castling must return both pieces");
    rejected.start(epBefore, "e5d6");
    check(rejected.hides(chess::Square("d5").index()), "Rejected en passant capture not hidden temporarily");
    rejected.advance(pocket::RejectedMove::duration);
    check(!rejected.hides(chess::Square("d5").index()), "Rejected capture not restored");
    const auto retina = pocket::pointsForDrawable(960, 720, 960, 720, 1920, 1440);
    check(retina.width == 480 && retina.height == 360, "Retina drawable sizing confused points and pixels");
    const auto normal = pocket::pointsForDrawable(960, 720, 960, 720, 960, 720);
    check(normal.width == 960 && normal.height == 720, "Standard density sizing");
    const auto horizontal = pocket::proportionalSize(640, 720, 960, 720);
    check(horizontal.width == 640 && horizontal.height == 480, "Horizontal aspect resize");
    const auto vertical = pocket::proportionalSize(640, 600, 640, 480);
    check(vertical.width == 800 && vertical.height == 600, "Vertical aspect resize");
    for (int w = 160; w < 1800; w += 17) {
        const auto size = pocket::proportionalSize(w, 700, 960, 720);
        check(size.width * 3 == size.height * 4, "Non-proportional window size");
    }
    {
        pocket::AspectCorrection correction(960, 720);
        check(!correction.observe(640, 720, false, false), "SIZE_CHANGED alone must not initiate correction");
        const auto widthRequest = correction.observe(640, 720);
        check(widthRequest && widthRequest->width == 640 && widthRequest->height == 480,
              "User width resize requests 4:3");
        check(!correction.observe(640, 480, false, false), "Accept successful SIZE_CHANGED acknowledgment");
        check(!correction.observe(640, 480), "Duplicate resize must not request again");
        const auto heightRequest = correction.observe(640, 600);
        check(heightRequest && heightRequest->width == 800 && heightRequest->height == 600,
              "User height resize uses observed, not requested, baseline");
        check(!correction.observe(800, 600), "RESIZED can also acknowledge a successful request");
    }
    for (bool resizedAck : {false, true})
    for (const auto clamped : {pocket::WindowSize{1440, 875}, pocket::WindowSize{1400, 850}}) {
        pocket::AspectCorrection correction(960, 720);
        const auto request = correction.observe(1440, 875);
        check(request && request->width == 1440 && request->height == 1080,
              "Initial constrained-size observation may request one correction");
        check(!correction.observe(clamped.width, clamped.height, false, resizedAck),
              "Accept a refused or clamped request without an alternate target");
        for (int event = 0; event < 100; ++event)
            check(!correction.observe(clamped.width, clamped.height, false, event % 2 == 0),
                  "Repeated RESIZED/SIZE_CHANGED events for an accepted size must remain idle");
        const auto next = correction.observe(640, clamped.height);
        check(next && next->width == 640 && next->height == 480,
              "A distinct later user resize can correct again after refusal");
    }
    {
        pocket::AspectCorrection correction(960, 720);
        check(bool(correction.observe(1440, 875)), "Create pending request before maximize/fullscreen");
        for (int transition = 0; transition < 3; ++transition) {
            // The SDL adapter suspends negotiation for fullscreen, maximized,
            // and minimized windows. Exercise entering, repeats and restoring.
            for (int event = 0; event < 100; ++event)
                check(!correction.observe(1440, 875, true, event % 2 == 0),
                      "OS-controlled windows must never request corrections");
            check(!correction.observe(1440, 875), "Restore at unchanged size must not retry canceled request");
            check(!correction.observe(960, 720), "Restore to ordinary 4:3 needs no correction");
        }
        const auto request = correction.observe(640, 720);
        check(request && request->width == 640 && request->height == 480,
              "Normal window resizing works after fullscreen/maximize transitions");
        check(!correction.observe(0, 0), "Ignore invalid/minimized zero dimensions");
    }
    std::cout << "Core tests passed\n";
}

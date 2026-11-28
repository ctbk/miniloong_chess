#include "app.hpp"
#include "controller_input.hpp"
#include "window_events.hpp"
#include <iostream>
#include <filesystem>
#include <chrono>

namespace pocket {
namespace {
double milliseconds(Uint64 start, Uint64 end) {
    return 1000.0 * (end - start) / SDL_GetPerformanceFrequency();
}
} // namespace

App::App(const AppOptions& config) : options(config), puzzle(options.pack, options.progressPath, options.filter) {
    syncMenuPreferences();
    more.refreshSelection(puzzle.selection());
    more.refreshSounds(puzzle.soundSettings());
    if (!options.replayPath.empty())
        replay = loadReplay(options.replayPath);
    if (options.smoke)
        puzzle.update(Action::None, 1000);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0)
        throw std::runtime_error(SDL_GetError());
    char* base = SDL_GetBasePath();
    if (!base)
        throw std::runtime_error(SDL_GetError());
    const std::string basePath(base);
    SDL_free(base);
    audio = std::make_unique<Audio>((std::filesystem::path(basePath) / options.assets).string(), options.assets);
    // Packaged assets are relative to the executable. Keep a source-tree CWD
    // fallback for native development runs.
    if (SDL_GameControllerAddMappingsFromFile((basePath + "gamecontrollerdb.txt").c_str()) < 0)
        SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");
    view = std::make_unique<View>(options);
    engineEvent = SDL_RegisterEvents(1);
    if (engineEvent == static_cast<Uint32>(-1))
        throw std::runtime_error("Cannot register engine event");
    enginePath = options.enginePathOverride.empty() ? basePath + "engines/stockfish-11" : options.enginePathOverride;
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        openController(i);
}
App::~App() {
    engine.cancel(); // Join before destroying View or shutting down SDL.
    for (auto* controller : controllers)
        SDL_GameControllerClose(controller);
    view.reset();
    audio.reset();
    SDL_Quit();
}
void App::openController(int index) {
    if (SDL_IsGameController(index))
        if (auto* controller = SDL_GameControllerOpen(index))
            controllers.push_back(controller);
}
void App::syncMenuPreferences() {
    more.configure(puzzle.selectionMode(), puzzle.difficulty(), puzzle.game().state().wrongMoveMode,
                   puzzle.practiceMode(), puzzle.reviewHorizon(), puzzle.reviewCount(), puzzle.streakActive(),
                   puzzle.reviewPeriodCount() > 1);
}
void App::dispatch(Action action) {
    const bool wasDialog = puzzle.game().state().solutionDialog != SolutionDialog::Closed ||
                           puzzle.nextPuzzleDialog() != NextPuzzleDialog::Closed;
    const bool wasStreakResult = puzzle.streakResultVisible();
    const auto menu = (wasDialog || puzzle.streakResultVisible()) ? MoreUpdate{} : more.update(action);
    if (menu.handled) {
        if (action == Action::More && more.state().screen == Screen::More)
            puzzle.refreshReviewOptions();
        const auto direction = actionDirection(action);
        if (menu.clearDirections || (!menu.redraw && (direction.x || direction.y)))
            directions.clear();
        if (menu.refreshActivity)
            more.refreshActivity(puzzle.activity());
        if (menu.refreshPerformance)
            more.refreshPerformance(puzzle.performance());
        if (menu.refreshHistory)
            more.refreshHistory(puzzle.recentAttempts());
        const bool filterEdited = menu.themesChanged || menu.ratingsChanged;
        if (menu.refreshDatabase || menu.refreshNearby || filterEdited) {
            const auto started = options.profilePicker ? SDL_GetPerformanceCounter() : 0;
            if (menu.themesChanged)
                puzzle.setThemes(more.databaseSelection().themes);
            if (menu.ratingsChanged)
                puzzle.setRatingRange(more.databaseSelection().minimum, more.databaseSelection().maximum);
            const auto saved = options.profilePicker ? SDL_GetPerformanceCounter() : 0;
            if (menu.refreshNearby) {
                more.refreshNearby(puzzle.databaseAvailableNearby());
            } else {
                more.refreshDatabase(puzzle.selection(), puzzle.databaseStatistics(menu.refreshDatabase));
                if (!pickerThemesLoaded) {
                    more.refreshThemes(puzzle.availableThemes());
                    pickerThemesLoaded = true;
                }
            }
            if (options.profilePicker)
                std::cerr << "Picker " << (menu.themesChanged     ? "themes"
                                            : menu.ratingsChanged ? "ratings"
                                            : menu.refreshNearby  ? "nearby"
                                                                  : "overview")
                          << ": preferences=" << milliseconds(started, saved)
                          << " ms, refresh=" << milliseconds(saved, SDL_GetPerformanceCounter()) << " ms\n";
        }
        if (menu.soundsChanged)
            puzzle.setSoundSettings(more.soundSettings());
        if (menu.puzzleAction != Action::None)
            puzzle.update(menu.puzzleAction, 0);
        if (menu.exitedOptions && puzzle.leaveOptions())
            clearAnalysis();
        syncMenuPreferences();
        dirty = menu.redraw || dirty;
        return;
    }
    const bool wasSolution = puzzle.game().state().solutionVisible;
    const bool wasRejected = puzzle.game().state().rejected.active();
    const bool wasExplaining = puzzle.game().explanationPositions().has_value();
    const auto result = puzzle.update(action, 0);
    playSounds(result);
    if ((action == Action::Next && result.redraw) || action == Action::Retry || action == Action::Quit ||
        result.navigation != Action::None)
        clearAnalysis();
    else
        syncAnalysis();
    if ((!wasExplaining || wasStreakResult) && puzzle.game().explanationPositions())
        compareWrongMove();
    else if (!wasRejected && puzzle.game().state().rejected.active() && analysis.hasFeedback())
        clearAnalysis();
    syncMenuPreferences();
    dirty = result.redraw || dirty;
    if ((!puzzle.streakResultVisible() && puzzle.game().busy()) || wasStreakResult != puzzle.streakResultVisible() ||
        wasSolution != puzzle.game().state().solutionVisible ||
        wasDialog != (puzzle.game().state().solutionDialog != SolutionDialog::Closed ||
                      puzzle.nextPuzzleDialog() != NextPuzzleDialog::Closed) ||
        result.navigation != Action::None ||
        (!result.redraw && (actionDirection(action).x || actionDirection(action).y)))
        directions.clear();
}
void App::playSounds(const UpdateResult& result) {
    if (more.state().screen != Screen::Puzzle || !puzzle.game().state().running || options.smoke)
        return;
    const auto effect = soundEffect(puzzle.soundSettings(), result.movesLanded, result.cleanSolveLanded,
                                    puzzle.streaking(), result.streakMistakeLanded);
    if (audio->play(effect)) {
        if (effect == SoundEffect::Move)
            ++stats_.moveSounds;
        if (effect == SoundEffect::Solution)
            ++stats_.solutionSounds;
        if (effect == SoundEffect::StreakFailure)
            ++stats_.streakFailureSounds;
    }
}
void App::flushDirections() {
    if (more.state().screen == Screen::Puzzle && !puzzle.streakResultVisible() && puzzle.game().busy()) {
        directions.clear();
        return;
    }
    const auto action = directionAction(directions.take(inputTime));
    if (action != Action::None)
        dispatch(action);
}

void App::captureScreenshot() {
    screenshotPending = false;
    try {
        const auto directory = std::filesystem::current_path() / "screenshots";
        std::filesystem::create_directories(directory);
        const auto timestamp =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        const auto stem = "pocket-chess-" + std::to_string(timestamp);
        auto path = directory / (stem + ".bmp");
        for (unsigned suffix = 1; std::filesystem::exists(path); ++suffix)
            path = directory / (stem + "-" + std::to_string(suffix) + ".bmp");
        saveScreenshot(view->renderer(), path.string());
        std::cout << "Screenshot saved: " << path.string() << '\n';
    } catch (const std::exception& error) {
        // Optional capture must never end gameplay or schedule retries/redraws.
        std::cerr << "Screenshot failed: " << error.what() << '\n';
    }
}

void App::processEvent(const SDL_Event& event) {
    if (event.type == SDL_RENDER_DEVICE_RESET || event.type == SDL_RENDER_TARGETS_RESET) {
        view->invalidateCachedLayers();
        dirty = true;
        return;
    }
    if (event.type == engineEvent) {
        consumeEngineResult();
        return;
    }
    if (event.type == SDL_CONTROLLERDEVICEADDED)
        openController(event.cdevice.which);
    if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
        directions.clear();
        for (auto it = controllers.begin(); it != controllers.end();) {
            if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(*it)) == event.cdevice.which) {
                SDL_GameControllerClose(*it);
                it = controllers.erase(it);
            } else
                ++it;
        }
    }
    if (event.type == SDL_WINDOWEVENT) {
        view->windowEvent(event.window);
        if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST || event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
            keyboard.focus(event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED);
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                dispatch(Action::FocusLost);
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                int count = 0;
                const auto* held = SDL_GetKeyboardState(&count);
                keyboard.suppressHeld(held, count);
            }
            directions.clear();
        }
        dirty = windowNeedsRedraw(event.window.event) || dirty;
    }
    Action action = event.type == SDL_QUIT ? Action::Quit : Action::None;
    bool pressed = false, buttonEvent = false;
    int64_t source = -1;
    if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
        const auto input = keyboard.update(event.key);
        if (input.screenshot) {
            screenshotPending = true;
            dirty = true;
        }
        if (input.clearDirections)
            directions.clear();
        action = input.action;
        pressed = event.type == SDL_KEYDOWN;
        buttonEvent = true;
    }
    if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP) {
        auto button = event.cbutton.button;
        if (options.swapAB) {
            if (button == SDL_CONTROLLER_BUTTON_A)
                button = SDL_CONTROLLER_BUTTON_B;
            else if (button == SDL_CONTROLLER_BUTTON_B)
                button = SDL_CONTROLLER_BUTTON_A;
        }
        action = buttonAction(button);
        source = event.cbutton.which;
        if (button == SDL_CONTROLLER_BUTTON_X && more.state().screen == Screen::Calendar)
            action = Action::CycleActivity;
        pressed = event.type == SDL_CONTROLLERBUTTONDOWN;
        buttonEvent = true;
    }
    if (buttonEvent) {
        int direction = -1;
        if (action == Action::Up)
            direction = DirectionInput::Up;
        if (action == Action::Down)
            direction = DirectionInput::Down;
        if (action == Action::Left)
            direction = DirectionInput::Left;
        if (action == Action::Right)
            direction = DirectionInput::Right;
        if (direction >= 0) {
            if (more.state().screen != Screen::Puzzle || puzzle.streakResultVisible() || !puzzle.game().busy())
                directions.set(source, static_cast<DirectionInput::Direction>(direction), pressed, inputTime);
            return;
        }
        if (!pressed)
            return;
    }
    if (action != Action::None) {
        flushDirections();
        dispatch(action);
    }
}

void App::replayFrame() {
    if (replayWait > 0) {
        --replayWait;
        return;
    }
    if (replayStep == replay.size())
        return;
    const auto& command = replay[replayStep];
    // This replay assertion waits for real worker completion; it
    // never applies moves or alters the deterministic Game clock.
    if (command.kind == "expect" && command.name == "engine-eval" && command.value == "explanation" &&
        analysis.label() == "Analyzing...")
        return;
    const bool duringMotion = command.kind == "expect-now" || command.kind == "snapshot" || command.kind == "wait" ||
                              command.kind == "key-down" || command.kind == "key-up" || command.kind == "button-down" ||
                              command.kind == "button-up" || command.kind == "axis" || command.kind == "focus";
    if (more.state().screen == Screen::Puzzle && puzzle.game().busy() && !duringMotion &&
        (puzzle.game().state().playOn || puzzle.game().state().animations.active() || command.kind != "expect"))
        return;
    ++replayStep;
    if (command.kind == "expect" || command.kind == "expect-now") {
        ReplayContext context{puzzle, more, options.handheld, view->window(), view->renderer()};
        context.moveSounds = stats_.moveSounds;
        context.solutionSounds = stats_.solutionSounds;
        context.streakFailureSounds = stats_.streakFailureSounds;
        context.evaluationLabel = analysis.label();
        context.explanationVisible = analysis.explanationVisible();
        context.explanationLabel = analysis.label();
        assertReplay(command, context);
    } else if (command.kind == "snapshot")
        frameSnapshot = command.name;
    else if (command.kind == "wait") {
        std::istringstream frames(command.name);
        if (!(frames >> replayWait) || frames.peek() != std::char_traits<char>::eof() || replayWait < 1 ||
            replayWait > 10000)
            throw std::runtime_error("Invalid replay wait");
    } else if (command.kind == "focus") {
        if (command.name != "lost" && command.name != "gained")
            throw std::runtime_error("Invalid replay focus");
        SDL_Event event{};
        event.type = SDL_WINDOWEVENT;
        event.window.windowID = SDL_GetWindowID(view->window());
        event.window.event = command.name == "lost" ? SDL_WINDOWEVENT_FOCUS_LOST : SDL_WINDOWEVENT_FOCUS_GAINED;
        if (SDL_PushEvent(&event) != 1)
            throw std::runtime_error(SDL_GetError());
    } else if (command.kind == "resize") {
        int width, height;
        std::istringstream dimensions(command.name + " " + command.value);
        if (!(dimensions >> width >> height) || dimensions.peek() != std::char_traits<char>::eof() || width < 160 ||
            height < 120 || width > 7680 || height > 4320)
            throw std::runtime_error("Invalid replay resize");
        SDL_SetWindowSize(view->window(), width, height);
        // Model an external/user resize, not merely the programmatic
        // SIZE_CHANGED acknowledgment emitted by SDL_SetWindowSize. Feed the
        // ordinary event handler so replay never relies on drawing to resize.
        SDL_Event resized{};
        resized.type = SDL_WINDOWEVENT;
        resized.window.windowID = SDL_GetWindowID(view->window());
        resized.window.event = SDL_WINDOWEVENT_RESIZED;
        resized.window.data1 = width;
        resized.window.data2 = height;
        if (SDL_PushEvent(&resized) != 1)
            throw std::runtime_error(SDL_GetError());
    } else
        pushReplayEvent(command);
}
bool App::replayFinished() const {
    return !replay.empty() && replayStep == replay.size() &&
           (more.state().screen != Screen::Puzzle || !puzzle.game().busy()) &&
           replayWait == 0;
}

int App::run(const std::function<void()>& onIdle) {
    Uint64 previous = SDL_GetPerformanceCounter(), lastDraw = previous;
    while (puzzle.game().state().running) {
        // A failed SDL wake cannot unblock an already-idle wait, but any later
        // ordinary event-loop activity still consumes the completed result.
        consumeEngineResult();
        SDL_Event event;
        bool waitedEvent = false;
        if (replay.empty() && !options.smoke) {
            const auto beforeWait = SDL_GetPerformanceCounter();
            const auto visualDelay =
                more.state().screen == Screen::Puzzle
                    ? puzzle.nextVisualDelay(milliseconds(previous, beforeWait), milliseconds(lastDraw, beforeWait))
                    : std::optional<double>{};
            const int timeout = eventWaitTimeout(dirty, visualDelay,
                                                 directions.nextDelay(inputTime + milliseconds(previous, beforeWait)));
            if (timeout < 0) {
                ++stats_.idleWaits;
                if (onIdle)
                    onIdle();
            }
            waitedEvent = SDL_WaitEventTimeout(&event, timeout) == 1;
        }
        const auto now = SDL_GetPerformanceCounter();
        const double delta = replay.empty() ? milliseconds(previous, now) : 16;
        previous = now;
        inputTime += delta;
        if (more.state().screen == Screen::Puzzle) {
            const auto update = puzzle.update(Action::None, delta);
            playSounds(update);
            // Mouse/controller noise can wake SDL before a motion frame is due.
            // Advance the model clock, but do not turn every such event into a
            // frame. Landing and explicit UI changes still draw immediately.
            const bool frameDue =
                animationFrameDue(puzzle.game().busy(), update.movesLanded, milliseconds(lastDraw, now));
            dirty = (update.redraw && frameDue) || dirty;
        }
        syncAnalysis();
        frameSnapshot.clear();
        if (!replay.empty())
            replayFrame();
        if (waitedEvent)
            processEvent(event);
        while (SDL_PollEvent(&event))
            processEvent(event);
        consumeEngineResult();
        flushDirections();
        const bool finished = options.smoke || replayFinished();
        if (puzzle.game().state().running && (dirty || !replay.empty() || options.smoke)) {
            const auto drawStarted = SDL_GetPerformanceCounter();
            ++stats_.draws;
            const auto* motion = puzzle.game().state().animations.current();
            if (motion && motion->elapsed > 0 && motion->elapsed < MoveAnimation::duration)
                ++stats_.movingFrames;
            if (more.state().screen == Screen::Puzzle) {
                PuzzlePresentation presentation;
                presentation.warning = puzzle.warning();
                presentation.status = puzzle.sidebarFeedback();
                presentation.rating = puzzle.playerRatingLabel();
                presentation.evaluation = analysis.label();
                presentation.streak = puzzle.hotStreak();
                presentation.difficulty = puzzle.difficulty();
                presentation.mode = puzzle.selectionMode();
                presentation.streakSolvedToday = puzzle.streakSolvedToday();
                presentation.reviewing = puzzle.reviewing();
                presentation.puzzleStreak = puzzle.streaking();
                presentation.puzzleStreakScore = puzzle.puzzleStreakScore();
                if (puzzle.streakResultVisible()) {
                    presentation.streakResult = StreakResultPresentation{
                        puzzle.streakResultChoice(), puzzle.streakRecord(), puzzle.streakPreviousBest(),
                        puzzle.streakBestPeriod(), puzzle.streakStandingBest()};
                }
                presentation.nextDialog = puzzle.nextPuzzleDialog();
                presentation.attemptPending = puzzle.attemptPending();
                view->draw(puzzle.game(), presentation);
            } else
                view->drawMore(more);
            if (!frameSnapshot.empty())
                saveScreenshot(view->renderer(), frameSnapshot);
            if (!options.screenshot.empty() && finished)
                saveScreenshot(view->renderer(), options.screenshot);
            if (screenshotPending)
                captureScreenshot();
            SDL_RenderPresent(view->renderer());
            // Rendering/presentation time counts toward the frame budget too,
            // even if a platform driver blocks in Present despite no vsync request.
            lastDraw = drawStarted;
            dirty = more.state().screen == Screen::Puzzle ? puzzle.presented() : false;
        }
        if (finished)
            puzzle.update(Action::Quit, 0);
    }
    puzzle.finish();
    if (replayStep != replay.size())
        throw std::runtime_error("App exited before replay completed");
    if (!replay.empty())
        std::cout << "Replay passed: " << replay.size() << " commands\n";
    return 0;
}
void App::clearAnalysis(bool keepExplanation) {
    engine.cancel();
    analysis.clear(keepExplanation);
    dirty = more.state().screen == Screen::Puzzle || dirty;
}
std::function<void()> App::engineWake() const {
    return [eventType = engineEvent] {
        SDL_Event event{};
        event.type = eventType;
        if (SDL_PushEvent(&event) != 1)
            std::cerr << "Engine: cannot wake SDL event loop: " << SDL_GetError() << '\n';
    };
}
void App::consumeEngineResult() {
    auto completed = engine.take();
    if (!completed)
        return;
    auto& result = completed->feedback;
    if (completed->kind == EngineTaskKind::Reply) {
        const auto fen = analysis.takeReply();
        if (fen.empty())
            return; // Cancelled/replaced request.
        const auto update = puzzle.receiveOpponentMove(fen, result.wrongMove);
        dirty = (update.redraw && more.state().screen == Screen::Puzzle) || dirty;
        return;
    }
    const auto feedback = analysis.comparisonResult(puzzle.game(), result);
    if (!feedback || !puzzle.receiveEngineFeedback(*feedback).redraw)
        return;
    analysis.retain(puzzle.game(), *feedback);
    dirty = more.state().screen == Screen::Puzzle || dirty;
    // A direct play-on assessment can finish after the move has landed.
    syncAnalysis();
}
void App::syncAnalysis() {
    const auto& game = puzzle.game();
    if (const auto keep = analysis.invalidation(game))
        clearAnalysis(*keep);
    if (game.state().running && !analysis.replyPending() && !puzzle.streakResultVisible()) {
        if (const auto fen = game.opponentPosition()) {
            // The initial comparison is finished before Stockfish replies. Reuse
            // the bounded worker without replacing the saved mistake evaluation.
            if (engine.reply(enginePath, *fen, engineWake()))
                analysis.beginReply(*fen);
            else {
                // Do not leave play-on permanently waiting if future ordering
                // changes make a busy-worker conflict reachable.
                const auto update = puzzle.receiveOpponentMove(*fen, {});
                dirty = (update.redraw && more.state().screen == Screen::Puzzle) || dirty;
            }
        }
    }
}
void App::compareWrongMove() {
    if (puzzle.deferStreakEvaluation())
        return;
    const auto& game = puzzle.game();
    const auto positions = game.explanationPositions();
    if (!positions)
        return;
    clearAnalysis();
    analysis.beginComparison(game);
    if (engine.compare(enginePath, positions->decisionFen, positions->solutionMove, positions->wrongMove,
                       engineWake())) {
        dirty = true;
    } else {
        EngineFeedback failure;
        failure.decisionFen = positions->decisionFen;
        failure.solutionMove = positions->solutionMove;
        failure.wrongMove = positions->wrongMove;
        failure.text = "Engine error";
        puzzle.receiveEngineFeedback(failure);
        analysis.retain(game, failure);
        dirty = true;
    }
}
} // namespace pocket

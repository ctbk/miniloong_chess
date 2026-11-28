#include "app.hpp"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
class WakeLater {
public:
    explicit WakeLater(Uint32 event) : event(event) {}
    ~WakeLater() { join(); }
    void start() {
        join(); fired = false;
        worker = std::thread([this] {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            fired = true;
            SDL_Event wake{}; wake.type = event; SDL_PushEvent(&wake);
        });
    }
    void join() { if (worker.joinable()) worker.join(); }
    std::atomic<bool> fired{false};
private:
    Uint32 event;
    std::thread worker;
};
void key(SDL_Keycode symbol) {
    SDL_Event event{}; event.type = SDL_KEYDOWN;
    event.key.keysym.sym = symbol; event.key.keysym.scancode = SDL_GetScancodeFromKey(symbol);
    if (SDL_PushEvent(&event) != 1) throw std::runtime_error(SDL_GetError());
    event.type = SDL_KEYUP;
    if (SDL_PushEvent(&event) != 1) throw std::runtime_error(SDL_GetError());
}
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("Usage: test-dev-engine-idle CATALOG [--native] [--play-on] [--engine-failure]");
        pocket::AppOptions options;
        options.pack = argv[1]; options.progressPath = ":memory:";
        bool playOn = false, engineFailure = false, streakResult = false, nextConfirmation = false;
        options.software = true;
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--native") options.software = false;
            else if (std::string(argv[i]) == "--play-on") playOn = true;
            else if (std::string(argv[i]) == "--engine-failure") engineFailure = true;
            else if (std::string(argv[i]) == "--streak-result") streakResult = true;
            else if (std::string(argv[i]) == "--next-confirmation") nextConfirmation = true;
            else throw std::runtime_error("Unknown idle-test option");
        }
        if (engineFailure) options.enginePathOverride = "/nonexistent/pocket-chess-engine";
        options.filter.adaptive = false; options.filter.order = pocket::PuzzleOrder::Catalog;
        pocket::App app(options);
        const auto wakeEvent = SDL_RegisterEvents(1);
        if (wakeEvent == static_cast<Uint32>(-1)) throw std::runtime_error(SDL_GetError());
        WakeLater timer(wakeEvent);
        int stage = 0;
        size_t baselineDraws = 0, waitingDraws = 0, settledDraws = 0, menuDraws = 0, inputStep = 0;
        // Options starts at Practice mode; three Down presses select On a wrong move.
        std::vector<SDL_Keycode> setup = {
            SDLK_TAB, SDLK_DOWN, SDLK_DOWN, SDLK_DOWN, SDLK_RETURN, SDLK_TAB,
            SDLK_LEFT, SDLK_LEFT, SDLK_LEFT, SDLK_LEFT, SDLK_LEFT, SDLK_DOWN, SDLK_DOWN,
             SDLK_RETURN, SDLK_RIGHT, SDLK_UP, SDLK_RETURN};
        const auto assertDraws = [&](size_t expected, const char* message) {
            // Native window exposure/focus events legitimately request redraws.
            // Dummy backend gives an exact count, with no external window noise.
            if (options.software && app.stats().draws != expected) throw std::runtime_error(message);
        };
        if (nextConfirmation) {
            setup = {SDLK_n};
            bool waiting = false;
            const auto id = app.devGame().puzzle().id;
            app.run([&] {
                if (inputStep < setup.size()) { key(setup.at(inputStep++)); return; }
                if (waiting) {
                    if (!timer.fired) return;
                    timer.join(); waiting = false;
                }
                if (stage == 0) {
                    baselineDraws = app.stats().draws;
                    timer.start(); waiting = true;
                } else if (stage == 1) {
                    assertDraws(baselineDraws, "Next confirmation kept repainting while idle");
                    key(SDLK_RIGHT);
                } else if (stage == 2) {
                    assertDraws(baselineDraws + 1, "Right did not select Next puzzle");
                    key(SDLK_LEFT);
                } else if (stage == 3) {
                    assertDraws(baselineDraws + 2, "Left did not select Keep solving");
                    key(SDLK_RETURN);
                } else {
                    if (app.devGame().puzzle().id != id || app.devGame().state().attempted)
                        throw std::runtime_error("Keep solving changed or failed the unfinished puzzle");
                    key(SDLK_ESCAPE);
                }
                ++stage;
            });
            if (stage < 5) throw std::runtime_error("Next confirmation idle/input test did not finish");
            std::cout << "Next confirmation idle/input test passed\n";
            return 0;
        }
        if (streakResult && playOn) {
            setup = {SDLK_TAB, SDLK_RETURN,
                     SDLK_DOWN, SDLK_RETURN, SDLK_RETURN, SDLK_TAB};
            bool submitted = false, waiting = false;
            int ticks = 0;
            std::string wrongFen;
            app.run([&] {
                if (inputStep < setup.size()) { key(setup.at(inputStep++)); return; }
                if (!submitted) {
                    const auto& game = app.devGame();
                    const auto& state = game.state();
                    chess::Movelist legal; chess::movegen::legalmoves(legal, game.inputBoard());
                    std::string wrong;
                    for (const auto& candidate : legal) {
                        const auto uci = chess::uci::moveToUci(candidate);
                        if (uci == game.puzzle().moves.at(state.session.ply) || uci.size() != 4) continue;
                        auto board = game.inputBoard(); board.makeMove(candidate);
                        if (board.isGameOver().second == chess::GameResult::NONE) { wrong = uci; break; }
                    }
                    if (wrong.empty()) throw std::runtime_error("No nonterminal wrong move in streak fixture");
                    setup.push_back(SDLK_LEFT); // Reveal the fixed e4 cursor.
                    int x = state.white ? 4 : 3, y = state.white ? 4 : 3;
                    for (const auto& square : {wrong.substr(0,2), wrong.substr(2,2)}) {
                        const int file = square[0]-'a', rank = square[1]-'1';
                        const int targetX = state.white ? file : 7-file, targetY = state.white ? 7-rank : rank;
                        while (x != targetX) { setup.push_back(x < targetX ? SDLK_RIGHT : SDLK_LEFT); x += x < targetX ? 1 : -1; }
                        while (y != targetY) { setup.push_back(y < targetY ? SDLK_DOWN : SDLK_UP); y += y < targetY ? 1 : -1; }
                        setup.push_back(SDLK_RETURN);
                    }
                    submitted = true;
                    key(setup.at(inputStep++)); return;
                }
                if (waiting) {
                    if (!timer.fired) return;
                    timer.join(); waiting = false;
                }
                const auto& game = app.devGame();
                if (++ticks > 50) throw std::runtime_error("Streak modal/resume did not settle at stage " +
                    std::to_string(stage) + ", mode " + std::to_string(static_cast<int>(game.state().wrongMoveMode)) +
                    ", play-on " + std::to_string(game.state().playOn.has_value()) + ", evaluation " + app.devEvaluation());
                if (stage == 0) {
                    if (!game.state().playOn || !game.state().playOn->suspended) {
                        timer.start(); waiting = true; return;
                    }
                    if (game.opponentPosition() || !game.state().playOn->assessing ||
                        game.state().playOn->animations.active() || !app.devEvaluation().empty() ||
                        game.state().engineFeedback)
                        throw std::runtime_error("Result modal did not suspend play-on before evaluation");
                    wrongFen = game.inputBoard().getFen(); baselineDraws = app.stats().draws;
                    timer.start(); waiting = true;
                } else if (stage == 1) {
                    assertDraws(baselineDraws, "Suspended play-on kept repainting behind results");
                    if (game.inputBoard().getFen() != wrongFen)
                        throw std::runtime_error("Opponent moved behind results");
                    key(SDLK_RIGHT);
                } else if (stage == 2) {
                    assertDraws(baselineDraws + 1, "Right did not select New streak");
                    SDL_Event event{}; event.type = SDL_CONTROLLERBUTTONDOWN;
                    event.cbutton.button = SDL_CONTROLLER_BUTTON_DPAD_LEFT;
                    SDL_PushEvent(&event);
                    event.type = SDL_CONTROLLERBUTTONUP; SDL_PushEvent(&event);
                } else if (stage == 3) {
                    assertDraws(baselineDraws + 2, "D-pad Left did not select Stay here");
                    key(SDLK_RETURN);
                } else {
                    if (game.busy()) { timer.start(); waiting = true; return; }
                    if (game.state().playOn->suspended || game.inputBoard().getFen() == wrongFen ||
                        game.state().playOn->engineFailed)
                        throw std::runtime_error("Stay here did not resume Stockfish's reply");
                    key(SDLK_ESCAPE);
                }
                ++stage;
            });
            if (stage < 5) throw std::runtime_error("Streak play-on suspension test did not finish");
            if (app.stats().streakFailureSounds != 1 || app.stats().moveSounds || app.stats().solutionSounds)
                throw std::runtime_error("A wrong move ending Puzzle Streak must play exactly one dedicated failure sound");
            std::cout << "Streak play-on modal suspension/resume test passed\n";
            return 0;
        }
        if (streakResult) {
            // Reveal ends the run immediately while its demonstration animation
            // remains paused underneath the result dialog. Board busy state must
            // not swallow either keyboard or D-pad dialog navigation.
            setup = {SDLK_TAB, SDLK_RETURN, SDLK_TAB,
                     SDLK_h, SDLK_RIGHT, SDLK_RIGHT, SDLK_RETURN};
            app.run([&] {
                if (inputStep < setup.size()) { key(setup.at(inputStep++)); return; }
                if (stage == 0) {
                    if (!app.devGame().busy() || !app.devGame().state().assisted)
                        throw std::runtime_error("Streak reveal did not leave a busy board behind results");
                    baselineDraws = app.stats().draws;
                    key(SDLK_RIGHT);
                } else if (stage == 1) {
                    assertDraws(baselineDraws + 1, "Right did not select New streak over the busy board");
                    SDL_Event event{}; event.type = SDL_CONTROLLERBUTTONDOWN;
                    event.cbutton.button = SDL_CONTROLLER_BUTTON_DPAD_LEFT;
                    SDL_PushEvent(&event);
                    event.type = SDL_CONTROLLERBUTTONUP; SDL_PushEvent(&event);
                } else if (stage == 2) {
                    assertDraws(baselineDraws + 2, "D-pad Left did not return to Stay here");
                    key(SDLK_RIGHT);
                } else if (stage == 3) {
                    key(SDLK_RETURN);
                } else {
                    if (app.devGame().state().assisted || app.devGame().state().solutionVisible)
                        throw std::runtime_error("Confirm did not start the selected new streak");
                    key(SDLK_ESCAPE);
                }
                ++stage;
            });
            if (stage < 5) throw std::runtime_error("Streak result navigation did not finish");
            if (app.stats().streakFailureSounds != 0)
                throw std::runtime_error("Assistance must not play the streak mistake sound");
            std::cout << "Streak result busy-board input test passed\n";
            return 0;
        }
        if (playOn) {
            setup.insert(setup.begin()+5, SDLK_RETURN);
            bool waiting = false, playerReady = false;
            int ticks = 0;
            std::string previousPhase;
            app.run([&] {
                if (inputStep < setup.size()) { key(setup.at(inputStep++)); return; }
                if (!waiting) { waiting = true; timer.start(); return; }
                if (!timer.fired) return;
                timer.join();
                if (++ticks > 40) throw std::runtime_error("Stockfish did not reply from direct play-on idle");
                const auto& game = app.devGame();
                if (playerReady) {
                    assertDraws(settledDraws, "Free-play board kept redrawing while awaiting the player");
                    key(SDLK_ESCAPE); return;
                }
                if (game.state().playOn && !game.busy()) {
                    if (app.devEvaluation().empty() || app.devEvaluation() == "Engine error" ||
                        game.state().session.ply != 1 || !game.state().mistaken)
                        throw std::runtime_error("Direct play-on lost its assessment or altered puzzle progress");
                    playerReady = true; settledDraws = app.stats().draws;
                } else {
                    const auto phase = game.state().playOn && game.state().playOn->assessing ? "assessment" : "opponent";
                    if (previousPhase == phase) assertDraws(waitingDraws, "A play-on search kept repainting");
                    previousPhase = phase; waitingDraws = app.stats().draws;
                }
                timer.start();
            });
            if (!playerReady) throw std::runtime_error("Free-play opponent never completed its reply");
            if (app.stats().streakFailureSounds != 0)
                throw std::runtime_error("Normal play-on mistakes must not play a dedicated failure sound");
            std::cout << "Direct play-on idle-wake test passed, " << app.stats().draws << " draws\n";
            return 0;
        }
        const std::vector<SDL_Keycode> anotherWrongMove = {
            SDLK_LEFT, SDLK_DOWN, SDLK_RETURN, SDLK_RIGHT, SDLK_UP, SDLK_RETURN};
        app.run([&] {
            if (stage == 0) {
                baselineDraws = app.stats().draws;
                timer.start();
            } else if (stage == 1) {
                if (!timer.fired) return;
                timer.join();
                assertDraws(baselineDraws, "Static board rendered during an event-free idle interval");
                key(SDLK_z); key(SDLK_e); // Removed E must not start work or dirty the screen.
                SDL_Event ignored{}; ignored.type = SDL_MOUSEMOTION; SDL_PushEvent(&ignored);
                ignored = {}; ignored.type = SDL_CONTROLLERAXISMOTION;
                ignored.caxis.axis = SDL_CONTROLLER_AXIS_LEFTX; ignored.caxis.value = 10;
                SDL_PushEvent(&ignored);
                ignored.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERRIGHT; ignored.caxis.value = 32000;
                 SDL_PushEvent(&ignored); // Removed ZR must also be inert.
                ignored.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERLEFT;
                SDL_PushEvent(&ignored); // Removed ZL difficulty binding must be inert too.
                ignored = {}; ignored.type = SDL_WINDOWEVENT;
                ignored.window.event = SDL_WINDOWEVENT_MOVED; SDL_PushEvent(&ignored);
            } else if (stage == 2) {
                assertDraws(baselineDraws, "Irrelevant input events caused a redraw");
                if (!app.devEvaluation().empty()) throw std::runtime_error("Removed E/ZR triggered analysis");
                inputStep = 0; stage = 3;
                key(setup.at(inputStep++)); return;
            } else if (stage == 3) {
                if (inputStep < setup.size()) { key(setup.at(inputStep++)); return; }
                if (engineFailure && app.devEvaluation() == "Engine error") {
                    if (app.devGame().busy() || app.devGame().state().rejected.active())
                        throw std::runtime_error("Engine launch failure stranded the explanation hold");
                    SDL_Event quit{}; quit.type = SDL_QUIT;
                    if (SDL_PushEvent(&quit) != 1) throw std::runtime_error(SDL_GetError());
                    stage = 10;
                    return;
                }
                if (app.devEvaluation() != "Analyzing...") throw std::runtime_error("Wrong move did not start comparison: " + app.devEvaluation());
                waitingDraws = app.stats().draws;
                // Do not inject any event. The engine must wake the indefinite
                // wait itself and cause a fresh draw, unlike continuous replays.
            } else if (stage == 4) {
                // Unrelated native window events may also wake the loop while
                // the worker is still searching; they must not invalidate this test.
                if (app.devEvaluation() == "Analyzing...") return;
                if (engineFailure) {
                    if (app.devEvaluation() != "Engine error" || app.devGame().busy() ||
                        app.devGame().state().rejected.active())
                        throw std::runtime_error("Engine launch failure stranded the explanation hold");
                    SDL_Event quit{}; quit.type = SDL_QUIT;
                    if (SDL_PushEvent(&quit) != 1) throw std::runtime_error(SDL_GetError());
                    stage = 10;
                    return;
                }
                if (app.devEvaluation().empty() || app.devEvaluation() == "Engine error" || app.stats().draws <= waitingDraws)
                    throw std::runtime_error("Engine completion did not redraw from idle: " + app.devEvaluation());
                // One result draw, one reading boundary, and the short return
                // animation—not a frame loop throughout the search/reading hold.
                if (options.software && app.stats().draws > waitingDraws+20)
                    throw std::runtime_error("Comparison search/reading hold kept repainting");
                settledDraws = app.stats().draws; timer.start();
            } else if (stage == 5) {
                if (!timer.fired) return;
                timer.join();
                assertDraws(settledDraws, "Completed analysis kept redrawing while idle");
                inputStep = 0; stage = 6;
                key(anotherWrongMove.at(inputStep++)); return;
            } else if (stage == 6) {
                if (inputStep < anotherWrongMove.size()) { key(anotherWrongMove.at(inputStep++)); return; }
                if (app.devEvaluation() != "Analyzing...") throw std::runtime_error("Second comparison did not start");
                key(SDLK_TAB);
            } else if (stage == 7) {
                menuDraws = app.stats().draws;
                if (app.devEvaluation() != "Analyzing...") {
                    if (app.devEvaluation().empty() || app.devEvaluation() == "Engine error")
                        throw std::runtime_error("Comparison failed before Options settled");
                    key(SDLK_TAB); stage = 9; return;
                }
            } else if (stage == 8) {
                if (app.devEvaluation() == "Analyzing...") return;
                if (app.devEvaluation().empty() || app.devEvaluation() == "Engine error") throw std::runtime_error("Engine failed behind Options");
                assertDraws(menuDraws, "Hidden engine result unnecessarily redrew Options");
                key(SDLK_TAB);
            } else {
                if (options.software && app.stats().draws > menuDraws+20)
                    throw std::runtime_error("Returning from Options caused reading-hold repainting");
                SDL_Event quit{}; quit.type = SDL_QUIT;
                if (SDL_PushEvent(&quit) != 1) throw std::runtime_error(SDL_GetError());
            }
            ++stage;
        });
        if (stage != 10) throw std::runtime_error("Unexpected idle sequence");
        std::cout << "Engine idle-wake test passed: " << app.devEvaluation() << ", " << app.stats().draws << " draws\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

#pragma once
#include "options.hpp"
#include "controller.hpp"
#include "view.hpp"
#include "replay.hpp"
#include "keyboard.hpp"
#include <memory>
#include "dev_engine.hpp"
#include "engine_coordinator.hpp"
#include "audio.hpp"

namespace pocket {
struct AppStats {
    size_t draws = 0, idleWaits = 0, movingFrames = 0, moveSounds = 0, solutionSounds = 0, streakFailureSounds = 0;
};
// SDL/event adapter. Game owns rules, PuzzleController owns history/navigation,
// MoreScreen owns menu navigation;
// drawing lives in View; replay assertions live in replay.cpp.
class App {
  public:
    explicit App(const AppOptions& options);
    ~App();
    // Optional observation at an indefinite wait; input still enters via SDL.
    int run(const std::function<void()>& onIdle = {});
    const AppStats& stats() const { return stats_; }
    const std::string& devEvaluation() const { return analysis.label(); }
    const Game& devGame() const { return puzzle.game(); }

  private:
    void openController(int index);
    void processEvent(const SDL_Event& event);
    void dispatch(Action action);
    void syncMenuPreferences();
    void flushDirections();
    void playSounds(const UpdateResult& result);
    void captureScreenshot();
    void replayFrame();
    bool replayFinished() const;
    AppOptions options;
    PuzzleController puzzle;
    std::unique_ptr<View> view;
    std::unique_ptr<Audio> audio;
    std::vector<SDL_GameController*> controllers;
    DirectionInput directions;
    KeyboardInput keyboard;
    std::string frameSnapshot;
    bool dirty = true;
    bool screenshotPending = false;
    double inputTime = 0;
    std::vector<ReplayCommand> replay;
    size_t replayStep = 0;
    int replayWait = 0;
    AppStats stats_;
    MoreScreen more;
    bool pickerThemesLoaded = false;
    void clearAnalysis(bool keepExplanation = false);
    void syncAnalysis();
    void compareWrongMove();
    void consumeEngineResult();
    std::function<void()> engineWake() const;
    DevEngine engine;
    Uint32 engineEvent = 0;
    std::string enginePath;
    EngineCoordinator analysis;
};
} // namespace pocket

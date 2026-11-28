#pragma once
#include "engine_feedback.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace pocket {
// Bundled UCI subprocess. No chess/session/history mutation and no SDL.
enum class EngineTaskKind { Comparison, Reply };
struct DevEngineResult {
    EngineTaskKind kind;
    EngineFeedback feedback;
};
std::optional<EngineEvaluation> parseEngineScore(const std::string& line, bool blackToMove);
EngineSearch analyzeContinuation(const std::string& executable, const std::string& fen,
                                 const std::atomic<bool>& cancelled, int timeoutMs = 5000, int moveTimeMs = 500);
std::pair<EngineSearch, EngineSearch> analyzeCandidates(const std::string& executable, const std::string& fen,
                                                        const std::string& solutionMove, const std::string& wrongMove,
                                                        const std::atomic<bool>& cancelled, int timeoutMs = 5000);
class DevEngine {
  public:
    ~DevEngine();
    bool compare(const std::string& executable, const std::string& decisionFen, const std::string& solutionMove,
                 const std::string& wrongMove, std::function<void()> wake);
    bool reply(const std::string& executable, const std::string& fen, std::function<void()> wake);
    void cancel();
    std::optional<DevEngineResult> take();

  private:
    bool startTask(EngineTaskKind kind, std::function<EngineFeedback(const std::atomic<bool>&)> task,
                   std::function<void()> wake);
    std::thread worker;
    std::atomic<bool> cancelled{false}, running{false};
    std::mutex mutex;
    std::optional<DevEngineResult> result;
};
} // namespace pocket

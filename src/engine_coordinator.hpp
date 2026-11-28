#pragma once
#include "game.hpp"
#include <utility>

namespace pocket {
// SDL-free request identities, stale-result rejection and retained feedback.
// The adapter owns the worker and wake event, not the validity policy.
class EngineCoordinator {
  public:
    void clear(bool keepExplanation = false) {
        comparison_.reset();
        replyFen_.clear();
        if (!keepExplanation) {
            explanation_.clear();
            explanationPuzzle_.clear();
        }
        label_ = explanation_;
    }
    std::optional<bool> invalidation(const Game& game) const {
        if (!explanation_.empty() && (explanationPuzzle_ != game.puzzle().id || game.themesVisible()))
            return false;
        if (comparison_ &&
            (comparison_->decisionFen != game.state().session.board.getFen() || comparisonPuzzle_ != game.puzzle().id))
            return explanationPuzzle_ == game.puzzle().id;
        return {};
    }
    std::optional<ExplanationRequest> beginComparison(const Game& game) {
        const auto request = game.explanationPositions();
        if (!request)
            return {};
        clear();
        comparison_ = request;
        comparisonPuzzle_ = game.puzzle().id;
        label_ = "Analyzing...";
        return request;
    }
    std::optional<EngineFeedback> comparisonResult(const Game& game, EngineFeedback feedback) const {
        if (!comparison_ || comparisonPuzzle_ != game.puzzle().id ||
            comparison_->decisionFen != game.state().session.board.getFen())
            return {};
        const auto current = game.explanationPositions();
        if (!current || current->wrongMove != comparison_->wrongMove ||
            current->solutionMove != comparison_->solutionMove)
            return {};
        if (feedback.decisionFen.empty()) { // A worker error must release the hold too.
            feedback.decisionFen = comparison_->decisionFen;
            feedback.solutionMove = comparison_->solutionMove;
            feedback.wrongMove = comparison_->wrongMove;
        }
        if (feedback.decisionFen != comparison_->decisionFen || feedback.solutionMove != comparison_->solutionMove ||
            feedback.wrongMove != comparison_->wrongMove)
            return {};
        return feedback;
    }
    void retain(const Game& game, const EngineFeedback& feedback) {
        explanation_ = label_ = feedback.text;
        explanationPuzzle_ = game.puzzle().id;
    }
    void beginReply(const std::string& fen) {
        comparison_.reset();
        replyFen_ = fen;
    }
    std::string takeReply() { return std::exchange(replyFen_, {}); }
    bool replyPending() const { return !replyFen_.empty(); }
    bool hasFeedback() const { return comparison_.has_value() || !explanation_.empty(); }
    const std::string& label() const { return label_; }
    bool explanationVisible() const { return !explanation_.empty() && label_ == explanation_; }

  private:
    std::optional<ExplanationRequest> comparison_;
    std::string comparisonPuzzle_, replyFen_, explanation_, explanationPuzzle_, label_;
};
} // namespace pocket

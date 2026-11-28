#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace pocket {
enum class SelectionMode { AutoAdjust, Random };
inline std::string selectionModeLabel(SelectionMode mode) {
    return mode == SelectionMode::Random ? "Random" : "Auto Adjust";
}
enum class Difficulty { VeryHard, Hard, Normal, Easy, Easiest };
inline Difficulty nextDifficulty(Difficulty difficulty) {
    // Persisted enum values stay stable; cycle from easier toward harder.
    return static_cast<Difficulty>((static_cast<int>(difficulty) + 4) % 5);
}
inline double successProbability(Difficulty difficulty) {
    constexpr double probabilities[] = {0.20, 0.50, 0.70, 0.85, 0.90};
    return probabilities[static_cast<int>(difficulty)];
}
inline std::string difficultyLabel(Difficulty difficulty) {
    constexpr const char* labels[] = {"harder", "hard", "normal", "easy", "easier"};
    return labels[static_cast<int>(difficulty)];
}

// Each attempt adds a fractional active Glicko-2 period, separate from elapsed inactivity.
// Fixed puzzle opponents have RD=0.
struct PlayerRating {
    double rating = 1500, rd = 350, volatility = 0.06;
    bool calibrating = true;
    static constexpr double scale = 173.7178, tau = 0.5, calibrationEnd = 150;
    static constexpr double activePeriod = 0.1, ratingPeriodSeconds = 86400;
    static constexpr int64_t maxInactivitySeconds = 3LL * 365 * 86400;
    static int64_t inactivitySeconds(int64_t lastUpdate, int64_t now) {
        if (now <= lastUpdate)
            return 0;
        // Unsigned subtraction avoids overflow even across extreme clock values.
        const auto elapsed = uint64_t(now) - uint64_t(lastUpdate);
        return int64_t(std::min(elapsed, uint64_t(maxInactivitySeconds)));
    }
    PlayerRating aged(int64_t elapsedSeconds) const {
        const double periods =
            double(std::clamp(elapsedSeconds, int64_t(0), maxInactivitySeconds)) / ratingPeriodSeconds;
        PlayerRating result = *this;
        result.rd = std::hypot(rd, scale * volatility * std::sqrt(periods));
        return result; // Inactivity never changes strength, volatility or calibration.
    }
    std::string label() const { return std::to_string(std::lround(rating)); }
    double targetRating(Difficulty difficulty = Difficulty::Normal) const {
        const double probability = successProbability(difficulty);
        return rating - scale * std::log(probability / (1 - probability));
    }
    PlayerRating updated(double opponent, bool success, int64_t elapsedSeconds = 0) const {
        // Age the prior before the volatility solver. The active-period allowance
        // below remains separate; elapsed inactivity is incorporated exactly once.
        const double mu = (rating - 1500) / scale, phi = aged(elapsedSeconds).rd / scale;
        const double expected = 1 / (1 + std::exp((opponent - rating) / scale));
        const double variance = 1 / (expected * (1 - expected));
        const double delta = variance * (double(success) - expected);
        const double a = std::log(volatility * volatility);
        auto f = [&](double x) {
            const double ex = activePeriod * std::exp(x), d = phi * phi + variance + ex;
            return ex * (delta * delta - phi * phi - variance - ex) / (2 * d * d) - (x - a) / (tau * tau);
        };
        double A = a, B;
        if (delta * delta > phi * phi + variance)
            B = std::log((delta * delta - phi * phi - variance) / activePeriod);
        else {
            int k = 1;
            while (f(a - k * tau) < 0)
                ++k;
            B = a - k * tau;
        }
        double fA = f(A), fB = f(B);
        while (std::abs(B - A) > 0.000001) {
            const double C = A + (A - B) * fA / (fB - fA), fC = f(C);
            if (fC * fB <= 0) {
                A = B;
                fA = fB;
            } else
                fA /= 2;
            B = C;
            fB = fC;
        }
        PlayerRating result = *this;
        result.volatility = std::exp(A / 2);
        const double pre = std::sqrt(phi * phi + activePeriod * result.volatility * result.volatility);
        const double nextPhi = 1 / std::sqrt(1 / (pre * pre) + 1 / variance);
        result.rating = 1500 + scale * (mu + nextPhi * nextPhi * (double(success) - expected));
        result.rd = scale * nextPhi;
        result.calibrating = calibrating && result.rd > calibrationEnd;
        return result;
    }
};
} // namespace pocket

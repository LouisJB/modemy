#pragma once

#include <chrono>
#include <optional>

namespace rtty {

class TransmitTimer {
public:
    using Clock = std::chrono::steady_clock;

    std::optional<std::chrono::seconds> update(
            bool active, bool requested, Clock::time_point now) {
        const bool running = active || (running_ && requested);
        if (running) {
            if (!running_) {
                started_ = now;
            }
            running_ = true;
            stopped_.reset();
            elapsed_ = std::chrono::duration_cast<std::chrono::seconds>(
                now - started_);
            return elapsed_;
        }
        if (running_) {
            elapsed_ = std::chrono::duration_cast<std::chrono::seconds>(
                now - started_);
            stopped_ = now;
            running_ = false;
        }
        if (stopped_ && now - *stopped_ < std::chrono::seconds(3)) {
            return elapsed_;
        }
        stopped_.reset();
        return std::nullopt;
    }

private:
    bool running_ = false;
    Clock::time_point started_{};
    std::optional<Clock::time_point> stopped_;
    std::chrono::seconds elapsed_{0};
};

inline std::chrono::seconds secondsUntil(TransmitTimer::Clock::time_point deadline,
                                         TransmitTimer::Clock::time_point now) {
    if (deadline <= now) return std::chrono::seconds::zero();
    return std::chrono::ceil<std::chrono::seconds>(deadline - now);
}

}  // namespace rtty

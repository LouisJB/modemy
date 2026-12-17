#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace rtty {

class TransmitProgress {
public:
    void appendUnits(std::size_t count) {
        std::lock_guard<std::mutex> lock(mutex_);
        queuedUnits_ += count;
    }

    void appendCharacter(std::size_t additionalUnits = 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        boundaries_.push_back(queuedUnits_ + additionalUnits);
        ++queuedCharacters_;
    }

    void queueDeferredCharacter() {
        ++queuedCharacters_;
    }

    void completeDeferredCharacters(std::size_t count) {
        completedCharacters_ += count;
    }

    void completeUnit() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++completedUnits_;
        while (!boundaries_.empty()
                && boundaries_.front() <= completedUnits_) {
            boundaries_.pop_front();
            ++completedCharacters_;
        }
    }

    void cancelPending() {
        std::lock_guard<std::mutex> lock(mutex_);
        boundaries_.clear();
    }

    std::uint64_t queuedCharacters() const {
        return queuedCharacters_.load();
    }

    std::uint64_t completedCharacters() const {
        return completedCharacters_.load();
    }

private:
    std::mutex mutex_;
    std::uint64_t queuedUnits_ = 0;
    std::uint64_t completedUnits_ = 0;
    std::deque<std::uint64_t> boundaries_;
    std::atomic<std::uint64_t> queuedCharacters_{0};
    std::atomic<std::uint64_t> completedCharacters_{0};
};

}  // namespace rtty

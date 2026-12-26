#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace rtty {

bool validFlrigEndpoint(const std::string& endpoint);

class FlrigVfo {
public:
    explicit FlrigVfo(std::string endpoint);
    ~FlrigVfo();
    FlrigVfo(const FlrigVfo&) = delete;
    FlrigVfo& operator=(const FlrigVfo&) = delete;

    std::optional<std::uint64_t> frequency() const;
    std::optional<std::uint64_t> frequencyForSlot(std::int64_t start, int seconds) const;
    std::string error() const;

private:
    struct Sample {
        std::chrono::system_clock::time_point time;
        std::uint64_t frequency;
    };
    void run();

    std::string endpoint_;
    mutable std::mutex mutex_;
    mutable std::condition_variable ready_;
    std::deque<Sample> samples_;
    std::string error_ = "Connecting to flrig";
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace rtty

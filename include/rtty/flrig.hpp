#pragma once

#include "rtty/ptt.hpp"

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

enum class FlrigVfoId { A, B };

struct FlrigMeter {
    bool transmitting;  // value is SWR when true, otherwise the S-meter
    int value;          // 0-100
};

class FlrigVfo : public Ptt {
public:
    explicit FlrigVfo(std::string endpoint, FlrigVfoId vfo = FlrigVfoId::A);
    ~FlrigVfo();
    FlrigVfo(const FlrigVfo&) = delete;
    FlrigVfo& operator=(const FlrigVfo&) = delete;

    std::optional<std::uint64_t> frequency() const;
    std::optional<std::uint64_t> lastFrequency() const;
    std::optional<std::uint64_t> frequencyForSlot(std::int64_t start, int seconds) const;
    std::optional<std::string> mode() const;
    std::string modeError() const;
    std::string transceiver() const;
    std::optional<FlrigMeter> meter() const;
    std::optional<double> powerWatts() const;
    // Forces TX meter polling when PTT is keyed outside flrig's knowledge.
    void setTransmitting(bool transmitting);
    bool key(std::string& error) override;
    bool unkey(std::string& error) override;
    FlrigVfoId vfo() const { return vfo_; }
    std::string error() const;

private:
    struct Sample {
        std::chrono::system_clock::time_point time;
        std::uint64_t frequency;
    };
    void run();

    std::string endpoint_;
    const FlrigVfoId vfo_;
    mutable std::mutex mutex_;
    mutable std::condition_variable ready_;
    std::deque<Sample> samples_;
    std::string error_ = "Connecting to flrig";
    std::optional<std::string> mode_;
    std::string transceiver_;
    std::string modeError_ = "Connecting to flrig";
    std::chrono::system_clock::time_point modeTime_{};
    std::optional<FlrigMeter> meter_;
    std::chrono::system_clock::time_point meterTime_{};
    std::optional<double> powerWatts_;
    std::chrono::system_clock::time_point powerTime_{};
    bool transmitting_ = false;
    std::uint64_t transmitGeneration_ = 0;
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace rtty

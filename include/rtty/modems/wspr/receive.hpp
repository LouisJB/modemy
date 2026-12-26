#pragma once

#include "rtty/modem.hpp"
#include "rtty/decoded_spot.hpp"
#include "rtty/modems/wspr/decode.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace rtty::modems::wspr {

std::optional<DecodedSpot> decodedSpot(const Decode& decode, std::int64_t slot);

class ReceiveModem final : public ::rtty::ReceiveModem {
public:
    explicit ReceiveModem(double sampleRate);
    ~ReceiveModem() override;

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    void setSpotCallback(std::function<void(const DecodedSpot&)> callback);
    void setSlotCallback(std::function<void(std::int64_t)> callback);

    // The timestamp is the estimated UTC time at the end of this audio block.
    void processAt(const float* samples, std::size_t count,
                   std::chrono::system_clock::time_point endTime);

private:
    struct Slot {
        std::int64_t number;
        std::uint64_t generation;
        std::vector<float> samples;
    };

    void decodeLoop();
    void clearCapture();

    const int sampleRate_;
    const std::int64_t slotLength_;
    std::int64_t nextSample_ = 0;
    std::int64_t slotNumber_ = 0;
    bool havePosition_ = false;
    bool captureSlot_ = false;
    std::vector<float> current_;
    std::atomic<std::uint64_t> generation_{0};
    std::atomic<bool> stopping_{false};
    TextCallback callback_;
    std::function<void(const DecodedSpot&)> spotCallback_;
    std::function<void(std::int64_t)> slotCallback_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Slot> slots_;
    unsigned droppedSlots_ = 0;
    std::thread worker_;
};

}  // namespace rtty::modems::wspr

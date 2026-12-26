#pragma once

#include "rtty/modem.hpp"
#include "rtty/decoded_spot.hpp"

#include <common/monitor.h>
#include <ft8/message.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace rtty::modems::ft8 {

std::string formatSlotOutput(
    std::int64_t slot, const std::vector<std::string>& decodedLines,
    std::optional<std::size_t> previousCount = std::nullopt);

class SlotOutput {
public:
    std::string format(std::int64_t slot, const std::vector<std::string>& decodedLines);
    void reset();

private:
    std::optional<std::int64_t> previousSlot_;
    std::size_t previousCount_ = 0;
};

double candidateFrequencyHz(const monitor_t& monitor, const ftx_candidate_t& candidate);
std::optional<double> estimateSnrDb(const monitor_t& monitor,
                                    const ftx_candidate_t& candidate,
                                    const ftx_message_t& message);
std::string formatDecodedLine(double frequencyHz, std::optional<double> snrDb,
                              const std::string& text);
std::optional<DecodedSpot> decodedSpot(const ftx_message_t& message,
                                       double frequencyHz, std::int64_t slot,
                                       std::optional<double> snrDb = std::nullopt);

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

private:
    void decodeLoop();
    void decodeSlot(std::int64_t slot, std::uint64_t generation,
                    const std::vector<float>& samples, SlotOutput& output);

    struct SlotSamples {
        std::int64_t slot;
        std::uint64_t generation;
        std::vector<float> samples;
    };

    double sampleRate_;
    std::int64_t currentSlot_ = 0;
    bool haveSlot_ = false;
    std::vector<float> currentSamples_;
    TextCallback callback_;
    std::function<void(const DecodedSpot&)> spotCallback_;
    std::function<void(std::int64_t)> slotCallback_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<SlotSamples> slots_;
    std::uint64_t generation_ = 0;
    bool stopping_ = false;
    std::thread worker_;
    monitor_t monitor_{};
};

}  // namespace rtty::modems::ft8

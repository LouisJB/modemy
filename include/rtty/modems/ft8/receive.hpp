#pragma once

#include "rtty/modem.hpp"
#include "rtty/decoded_spot.hpp"

#include <common/monitor.h>
#include <ft8/message.h>

#include <condition_variable>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace rtty::modems::ft8 {

enum class Protocol { Ft8, Ft4 };

std::string formatSlotOutput(
    std::int64_t slot, const std::vector<std::string>& decodedLines,
    std::optional<std::size_t> previousCount = std::nullopt,
    Protocol protocol = Protocol::Ft8);

class SlotOutput {
public:
    explicit SlotOutput(Protocol protocol = Protocol::Ft8) : protocol_(protocol) {}
    std::string format(std::int64_t slot, const std::vector<std::string>& decodedLines);
    void reset();

private:
    Protocol protocol_;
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
                                       std::optional<double> snrDb = std::nullopt,
                                       Protocol protocol = Protocol::Ft8);

class ReceiveModem final : public ::rtty::ReceiveModem {
public:
    explicit ReceiveModem(double sampleRate, Protocol protocol = Protocol::Ft8);
    ~ReceiveModem() override;

    void process(const float* samples, std::size_t count) override;
    void processAt(const float* samples, std::size_t count,
                   std::chrono::system_clock::time_point endTime);
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    void setSpotCallback(std::function<void(const DecodedSpot&)> callback);
    void setSlotCallback(std::function<void(std::int64_t)> callback);

private:
    void decodeLoop();
    void decodeSlot(std::int64_t slot, std::uint64_t generation,
                    const std::vector<float>& samples, SlotOutput& output,
                    unsigned droppedSlots);

    struct SlotSamples {
        std::int64_t slot;
        std::uint64_t generation;
        std::vector<float> samples;
    };

    double sampleRate_;
    Protocol protocol_;
    std::int64_t slotLength_ = 0;
    std::int64_t nextSample_ = 0;
    bool havePosition_ = false;
    bool captureSlot_ = false;
    std::int64_t currentSlot_ = 0;
    bool haveSlot_ = false;
    std::vector<float> currentSamples_;
    TextCallback callback_;
    std::function<void(const DecodedSpot&)> spotCallback_;
    std::function<void(std::int64_t)> slotCallback_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<SlotSamples> slots_;
    unsigned droppedSlots_ = 0;
    std::uint64_t generation_ = 0;
    bool stopping_ = false;
    std::thread worker_;
    monitor_t monitor_{};
};

}  // namespace rtty::modems::ft8

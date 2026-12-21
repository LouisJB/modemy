#pragma once

#include "rtty/modem.hpp"

#include <common/monitor.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rtty::modems::ft8 {

std::string formatSlotOutput(
    std::int64_t slot, const std::vector<std::string>& decodedLines);
double candidateFrequencyHz(const monitor_t& monitor, const ftx_candidate_t& candidate);

class ReceiveModem final : public ::rtty::ReceiveModem {
public:
    explicit ReceiveModem(double sampleRate);
    ~ReceiveModem() override;

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;

private:
    void decodeLoop();
    void decodeSlot(std::int64_t slot, const std::vector<float>& samples);

    struct SlotSamples {
        std::int64_t slot;
        std::vector<float> samples;
    };

    double sampleRate_;
    std::int64_t currentSlot_ = 0;
    bool haveSlot_ = false;
    std::vector<float> currentSamples_;
    TextCallback callback_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<SlotSamples> slots_;
    bool stopping_ = false;
    std::thread worker_;
    monitor_t monitor_{};
};

}  // namespace rtty::modems::ft8

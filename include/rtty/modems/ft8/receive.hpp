#pragma once

#include "rtty/modem.hpp"

#include <common/monitor.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace rtty::modems::ft8 {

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
    void decodeSlot(const std::vector<float>& samples);

    double sampleRate_;
    int currentSlot_ = 0;
    bool haveSlot_ = false;
    std::vector<float> currentSamples_;
    TextCallback callback_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::vector<float>> slots_;
    bool stopping_ = false;
    std::thread worker_;
    monitor_t monitor_{};
};

}  // namespace rtty::modems::ft8

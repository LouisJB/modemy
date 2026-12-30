#pragma once

#include "rtty/modem.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace rtty::modems::cw {

class TransmitModem final : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double frequency, double wordsPerMinute);

    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    struct Element {
        bool tone;
        unsigned int units;
    };

    double sampleRate_;
    double frequency_;
    double samplesPerUnit_;
    std::size_t rampSamples_;
    std::deque<Element> queue_;
    std::mutex mutex_;
    bool previousSpace_ = true;
    bool stopRequested_ = false;
    bool finishRequested_ = false;
    bool finished_ = false;
    bool stopping_ = false;
    std::uint64_t totalUnits_ = 0;
    std::size_t remaining_ = 0;
    std::size_t elementLength_ = 0;
    std::size_t stopRemaining_ = 0;
    bool tone_ = false;
    double phase_ = 0.0;
    double envelope_ = 0.0;
    double stopEnvelope_ = 0.0;
};

}  // namespace rtty::modems::cw

#pragma once

#include "rtty/modem.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace rtty::modems::rtty {

class RttyTransmitModem : public ::rtty::TransmitModem {
public:
    RttyTransmitModem(double sampleRate, double baudRate,
                      double centerFrequency, double shift,
                      bool reversePolarity = false);

    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    struct Symbol {
        bool mark;
        unsigned int halfBits;
    };

    static bool findCode(const std::array<char, 32>& table, char character,
                         std::uint8_t& code);
    void enqueueFrame(std::uint8_t code);
    std::size_t samplesForHalfBits(unsigned int halfBits);
    void renderTone(float* samples, std::size_t count, bool mark);

    double sampleRate_;
    double baudRate_;
    double lowerFrequency_;
    double upperFrequency_;
    bool reversePolarity_;
    bool figuresMode_ = false;
    std::deque<Symbol> symbols_;
    std::mutex mutex_;
    bool stopRequested_ = false;
    bool finishRequested_ = false;
    bool idleMarkPending_ = false;

    std::uint64_t totalHalfBits_ = 0;
    std::size_t preambleSamplesRemaining_;
    std::size_t symbolSamplesRemaining_ = 0;
    std::size_t stopTailSamplesRemaining_ = 0;
    bool currentSymbolMark_ = true;
    bool currentSymbolCounts_ = false;
    bool stopTailStarted_ = false;
    bool finished_ = false;
    double phase_ = 0.0;
};

}  // namespace rtty::modems::rtty

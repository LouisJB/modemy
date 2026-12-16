#pragma once

#include "rtty/modem.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>

namespace rtty::modems::dominoex {

class TransmitModem : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency);

    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    void encodeCode(std::string_view symbols);
    void encodeIdle();
    std::size_t samplesForSymbol();
    void renderTone(float* samples, std::size_t count, unsigned int tone);

    double sampleRate_;
    double centerFrequency_;
    double phase_ = 0.0;
    unsigned int previousTone_ = 0;
    unsigned int currentTone_ = 0;
    std::uint64_t totalSymbols_ = 0;
    std::deque<unsigned int> tones_;
    mutable std::mutex mutex_;
    bool finishRequested_ = false;
    bool stopRequested_ = false;
    bool finished_ = false;
    unsigned int tailSymbolsRemaining_ = 0;
    std::size_t symbolSamplesRemaining_ = 0;
};

}  // namespace rtty::modems::dominoex

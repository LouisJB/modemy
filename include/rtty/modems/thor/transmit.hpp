#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/thor/wire.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace rtty::modems::thor {

class TransmitModem : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency,
                  Parameters parameters = kThor16Parameters);
    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    void encodeBit(unsigned int bit);
    void encodeCode(std::string_view code);
    void appendSymbol(unsigned int symbol);
    void renderTone(float* samples, std::size_t count, unsigned int tone);
    std::size_t samplesForSymbol();

    double sampleRate_;
    double centerFrequency_;
    Parameters parameters_;
    double phase_ = 0.0;
    std::uint8_t encoderState_ = 0;
    unsigned int pendingBits_ = 0;
    unsigned int pendingBitCount_ = 0;
    unsigned int previousTone_ = 0;
    mfsk::DiagonalInterleaver interleaver_{false};
    std::deque<unsigned int> tones_;
    mutable std::mutex mutex_;
    bool finishRequested_ = false;
    bool stopRequested_ = false;
    bool finished_ = false;
    unsigned int currentTone_ = 0;
    std::size_t symbolSamplesRemaining_ = 0;
    std::size_t tailSymbolsRemaining_ = 0;
    double totalSymbols_ = 0.0;
};

}  // namespace rtty::modems::thor

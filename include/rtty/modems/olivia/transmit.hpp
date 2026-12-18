#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/olivia/wire.hpp"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace rtty::modems::olivia {

class TransmitModem : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency,
                  Parameters parameters = kOlivia8_250Parameters);
    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    void startSymbol();
    double pulse(unsigned int tone, std::size_t position, double phase) const;

    double sampleRate_;
    double centerFrequency_;
    Parameters parameters_;
    std::size_t symbolSamples_;
    std::vector<double> window_;
    std::mutex mutex_;
    std::deque<std::uint8_t> characters_;
    std::array<unsigned int, kBlockSymbols> tones_{};
    std::size_t toneIndex_ = kBlockSymbols;
    std::size_t position_ = 0;
    std::size_t blockCharacters_ = 0;
    std::size_t completedBlockCharacters_ = 0;
    unsigned int currentTone_ = 0;
    unsigned int previousTone_ = 0;
    double currentPhase_ = 0.0;
    double previousPhase_ = 0.0;
    bool currentActive_ = false;
    bool previousActive_ = false;
    bool finishRequested_ = false;
    std::atomic<bool> stopRequested_{false};
    bool tail_ = false;
    bool finished_ = false;
};

}  // namespace rtty::modems::olivia

#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/mt63/wire.hpp"

#include <array>
#include <atomic>
#include <complex>
#include <deque>
#include <mutex>
#include <vector>

namespace rtty::modems::mt63 {

class TransmitModem : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency);
    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    void startSymbol();

    std::size_t symbolSamples_;
    std::vector<float> pulse_;
    std::array<std::complex<double>, kCarriers> oscillator_{};
    std::array<std::complex<double>, kCarriers> step_{};
    std::array<int, kCarriers> signs_{};
    std::array<std::array<int, kCarriers>, 4> signHistory_{};
    std::array<std::uint8_t, 64> characterHistory_{};
    std::array<bool, 68> completionHistory_{};
    std::mutex mutex_;
    std::deque<std::uint8_t> characters_;
    std::atomic<bool> stopRequested_{false};
    bool finishRequested_ = false;
    bool finished_ = false;
    std::size_t position_ = 0;
    std::size_t symbol_ = 0;
    std::size_t lastCharacterSymbol_ = 0;
    bool hasCharacters_ = false;
};

}  // namespace rtty::modems::mt63

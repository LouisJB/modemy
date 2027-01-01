#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/wspr/wire.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace rtty::modems::wspr {

class TransmitModem final : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency,
                  const std::array<std::uint8_t, kSymbolCount>& tones);
    bool enqueueCharacter(char, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    double sampleRate_;
    double centerFrequency_;
    std::array<std::uint8_t, kSymbolCount> tones_;
    std::uint64_t sample_ = 0;
    double phase_ = 0.0;
    std::atomic<bool> stop_{false};
};

}  // namespace rtty::modems::wspr

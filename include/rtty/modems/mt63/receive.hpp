#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/mt63/wire.hpp"

#include <array>
#include <atomic>
#include <complex>
#include <cstdint>

namespace rtty::modems::mt63 {

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency);
    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    static constexpr std::size_t kFftSize = 512;
    static constexpr std::size_t kPhases = 8;
    static constexpr std::size_t kHistory = 66;
    using Complex = std::complex<float>;
    struct Candidate {
        std::array<Complex, kCarriers> previous{};
        std::array<std::array<float, kCarriers>, kHistory> soft{};
        std::size_t frames = 0;
        float score = 0;
        float quality = 0;
        float rotation = 0;
        unsigned int code = 0;
    };
    void analyzeWindow(std::size_t phase);

    double sampleRate_;
    std::atomic<double> centerFrequency_;
    double activeCenter_;
    double mixerPhase_ = 0;
    double resamplePosition_ = 0;
    std::complex<double> resampleSum_{};
    std::size_t resampleCount_ = 0;
    std::array<Complex, kFftSize> samples_{};
    std::array<Complex, kFftSize> fft_{};
    std::array<Complex, kFftSize / 2> twiddle_{};
    std::array<float, kFftSize> window_{};
    std::array<Complex, kCarriers> correction_{};
    std::array<Candidate, kPhases> candidates_{};
    std::size_t position_ = 0;
    std::uint64_t sampleCount_ = 0;
    unsigned int goodFrames_ = 0;
    unsigned int badFrames_ = 0;
    std::size_t selectedPhase_ = 0;
    std::atomic<bool> synchronized_{false};
    TextCallback callback_;
};

}  // namespace rtty::modems::mt63

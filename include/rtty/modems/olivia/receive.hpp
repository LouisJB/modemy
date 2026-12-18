#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/olivia/wire.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace rtty::modems::olivia {

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency,
                 Parameters parameters = kOlivia8_250Parameters);
    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    struct Candidate {
        std::array<unsigned int, kBlockSymbols> tones{};
        std::size_t count = 0;
        std::size_t next = 0;
    };
    void configureFilters();
    void analyzeWindow();
    void acceptBlock(const Candidate& candidate);

    double sampleRate_;
    Parameters parameters_;
    std::size_t windowSize_;
    std::size_t hopSize_;
    std::atomic<double> centerFrequency_;
    double activeCenter_;
    std::array<std::array<double, 512>, 8> cosine_{};
    std::array<std::array<double, 512>, 8> sine_{};
    std::array<double, 512> window_{};
    std::array<float, 512> samplesI_{};
    std::array<float, 512> samplesQ_{};
    std::array<Candidate, 4> candidates_{};
    std::size_t samplePosition_ = 0;
    std::uint64_t sampleCount_ = 0;
    double resamplePosition_ = 0.0;
    double resampleI_ = 0.0;
    double resampleQ_ = 0.0;
    std::size_t resampleCount_ = 0;
    double mixerPhase_ = 0.0;
    int lockedCandidate_ = -1;
    std::size_t sinceBlock_ = 0;
    std::size_t silentWindows_ = 0;
    std::atomic<bool> synchronized_{false};
    TextCallback callback_;
};

}  // namespace rtty::modems::olivia

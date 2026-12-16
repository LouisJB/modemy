#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/mfsk/wire.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rtty::modems::mfsk {

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency,
                 Parameters parameters);

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    std::array<double, kToneCount> analyze(std::uint64_t start) const;
    double tonePower(std::uint64_t start, unsigned int tone) const;
    unsigned int processSymbol(std::uint64_t start);
    void decodeBit(unsigned int bit);
    void emitCodepoint(char character);
    void pruneSamples();

    double sampleRate_;
    std::atomic<double> centerFrequency_;
    Parameters parameters_;
    std::size_t symbolSamples_;
    std::size_t scanStep_;
    std::vector<float> samples_;
    std::uint64_t samplesBase_ = 0;
    std::uint64_t totalSamples_ = 0;
    std::uint64_t nextScanStart_ = 0;
    double nextSymbolStart_ = 0.0;
    std::uint64_t lowToneRunSamples_ = 0;
    double symbolPeriodSamples_ = 0.0;
    std::atomic<bool> synchronized_{false};
    unsigned int previousTone_ = 0;
    bool hasPreviousTone_ = false;
    DiagonalInterleaver deinterleaver_{true};
    ViterbiDecoder decoder_;
    std::string varicodeBuffer_;
    bool pendingCarriageReturn_ = false;
    bool suppressNextCarriageReturn_ = false;
    TextCallback textCallback_;
};

}  // namespace rtty::modems::mfsk

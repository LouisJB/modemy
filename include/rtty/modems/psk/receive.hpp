#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/psk/wire.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace rtty::modems::psk {

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency,
                 double baudRate = kBaudRate);

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    void processSample(float sample, std::uint64_t sampleIndex);
    void detectPreambleMinimum(double power, std::uint64_t sampleIndex);
    void finishSymbolWindow();
    void decodeBit(unsigned int bit);
    void resetSignalState();

    double sampleRate_;
    double baudRate_;
    std::atomic<double> centerFrequency_;
    double activeCenterFrequency_;
    double mixerPhase_ = 0.0;
    double lowPassI_ = 0.0;
    double lowPassQ_ = 0.0;
    double lowPassAlpha_;
    double peakPower_ = 0.0;
    double olderPower_ = 0.0;
    double previousPower_ = 0.0;
    bool havePowerHistory_ = false;
    std::uint64_t totalSamples_ = 0;
    std::uint64_t lastPreambleMinimum_ = 0;
    unsigned int preambleMinimumCount_ = 0;
    double preamblePeriodSamples_ = 0.0;
    double symbolPeriodSamples_ = 0.0;
    double nextSymbolCenter_ = 0.0;
    std::uint64_t symbolIndex_ = 0;
    std::uint64_t lastDataZeroSample_ = 0;
    std::uint64_t lastDataZeroSymbol_ = 0;
    bool haveLastDataZero_ = false;
    double windowLeftAmplitude_ = 0.0;
    double windowRightAmplitude_ = 0.0;
    std::size_t windowLeftSamples_ = 0;
    std::size_t windowRightSamples_ = 0;
    double windowMinimumPower_ = 0.0;
    double windowMaximumPower_ = 0.0;
    std::uint64_t windowMinimumSample_ = 0;
    bool symbolWindowActive_ = false;
    std::uint64_t lowSignalSamples_ = 0;
    std::atomic<bool> synchronized_{false};
    std::string varicodeBuffer_;
    bool previousBitWasZero_ = false;
    TextCallback textCallback_;
};

}  // namespace rtty::modems::psk

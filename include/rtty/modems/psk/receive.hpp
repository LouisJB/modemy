#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/mfsk/wire.hpp"
#include "rtty/modems/psk/robust.hpp"
#include "rtty/modems/psk/wire.hpp"

#include <atomic>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace rtty::modems::psk {

struct AfcStatus {
    bool tracking = false;
    bool limited = false;
    double correctionHz = 0.0;
    double frequencyOffsetHz = 0.0;
};

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency,
                 double baudRate = kBaudRate, bool robust = false);

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setAfcEnabled(bool enabled);
    double effectiveCenterFrequency() const;
    AfcStatus afcStatus() const;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    void processSample(float sample, std::uint64_t sampleIndex);
    void detectPreambleMinimum(double power, std::uint64_t sampleIndex);
    void finishSymbolWindow();
    void decodeBit(unsigned int bit);
    void decodeRobustSymbol(float softBit);
    void decodeRobustBit(std::size_t candidate, unsigned int bit);
    void resetSignalState();
    void resetAfcEstimator();
    void processAfc(std::uint64_t sampleIndex);

    double sampleRate_;
    double baudRate_;
    bool robust_;
    mutable std::mutex tuningMutex_;
    double centerFrequency_;
    bool afcEnabled_ = false;
    AfcStatus afcStatus_;
    std::uint64_t tuningRevision_ = 0;
    std::uint64_t activeTuningRevision_ = 0;
    std::uint64_t afcRevision_ = 0;
    std::uint64_t activeAfcRevision_ = 0;
    double activeCenterFrequency_;
    double activeCorrectionHz_ = 0.0;
    bool activeAfcEnabled_ = false;
    std::vector<std::complex<double>> afcDelay_;
    std::size_t afcDelayPosition_ = 0;
    std::size_t afcDelaySamples_ = 0;
    std::complex<double> afcCorrelation_{};
    std::complex<double> afcShortCorrelation_{};
    double afcWeight_ = 0.0;
    std::size_t afcMeasurements_ = 0;
    std::size_t afcReversals_ = 0;
    std::uint64_t lastAfcReversal_ = 0;
    std::uint64_t lastAfcReliable_ = 0;
    bool haveAfcReliable_ = false;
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
    struct RobustCandidate {
        RobustDelay<float> deinterleaver;
        mfsk::ViterbiDecoder decoder;
        std::string code = "1";
        std::string recentBits;
        std::string pendingText;
        float pending = 0.0F;
        double cost = 0.0;
        std::size_t pairs = 0;
        bool havePending = false;
    };
    std::array<RobustCandidate, 2> robustCandidates_;
    int selectedRobustCandidate_ = -1;
    TextCallback textCallback_;
};

}  // namespace rtty::modems::psk

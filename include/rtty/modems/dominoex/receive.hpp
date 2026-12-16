#pragma once

#include "rtty/modem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rtty::modems::dominoex {

class ReceiveModem : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency);

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override;
    bool synchronized() const;

private:
    void processSample(float sample);
    void searchPreamble();
    bool estimatePreambleTiming(std::uint64_t start, std::size_t symbolCount,
                                double& refinedStart,
                                double& refinedPeriod) const;
    bool scorePreamble(double start, double period, bool reverse,
                       std::size_t firstHeaderSymbol,
                       std::size_t symbolCount,
                       double& frequencyOffset, double& score) const;
    bool meanFrequency(double start, double period, double& frequency,
                       double& magnitude) const;
    void decodeAvailableSymbols();
    unsigned int decodeSymbol(double start);
    void decodeNibble(unsigned int symbol);
    void emitCharacter(char character);
    void resetSignalState();
    void pruneHistory();

    double sampleRate_;
    std::atomic<double> centerFrequency_;
    double activeCenterFrequency_;
    double symbolPeriodNominal_;
    double symbolPeriod_;
    double mixerPhase_ = 0.0;
    double lowPassI_ = 0.0;
    double lowPassQ_ = 0.0;
    double filteredI_ = 0.0;
    double filteredQ_ = 0.0;
    double lowPassAlpha_;
    double previousI_ = 0.0;
    double previousQ_ = 0.0;
    bool havePreviousBaseband_ = false;
    double frequencyOffset_ = 0.0;
    std::vector<float> frequencyHistory_;
    std::vector<float> magnitudeHistory_;
    std::uint64_t historyBase_ = 0;
    std::uint64_t totalSamples_ = 0;
    std::uint64_t nextSearchStart_ = 0;
    double nextSymbolStart_ = 0.0;
    unsigned int previousTone_ = 0;
    bool reverse_ = false;
    std::uint64_t lowSignalSamples_ = 0;
    std::atomic<bool> synchronized_{false};
    std::string varicodeBuffer_;
    bool pendingCarriageReturn_ = false;
    bool suppressNextCarriageReturn_ = false;
    TextCallback textCallback_;
};

}  // namespace rtty::modems::dominoex

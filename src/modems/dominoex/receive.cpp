#include "rtty/modems/dominoex/receive.hpp"

#include "rtty/modems/dominoex/wire.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace rtty::modems::dominoex {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kLowPassCutoffHz = 250.0;
constexpr double kPreambleTolerance = 0.22;
constexpr double kMinimumMagnitude = 1.0e-5;
constexpr double kTimingSearchFraction = 0.12;
constexpr double kPreambleBoundarySearchFraction = 0.20;
constexpr std::size_t kMaxMissingPreambleSymbols = 2;

double wrapTone(double tone) {
    while (tone < 0.0) {
        tone += kToneCount;
    }
    while (tone >= kToneCount) {
        tone -= kToneCount;
    }
    return tone;
}

}  // namespace

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate),
      centerFrequency_(centerFrequency),
      activeCenterFrequency_(centerFrequency),
      symbolPeriodNominal_(sampleRate / kBaudRate),
      symbolPeriod_(symbolPeriodNominal_),
      lowPassAlpha_(1.0 - std::exp(
          -2.0 * kPi * kLowPassCutoffHz / sampleRate)) {}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr) {
        return;
    }
    const double requestedCenter = centerFrequency_.load();
    if (requestedCenter != activeCenterFrequency_) {
        activeCenterFrequency_ = requestedCenter;
        resetSignalState();
    }
    for (std::size_t i = 0; i < count; ++i) {
        processSample(samples[i]);
    }
    searchPreamble();
    decodeAvailableSymbols();
    pruneHistory();
}

void ReceiveModem::reset() {
    activeCenterFrequency_ = centerFrequency_.load();
    resetSignalState();
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    if (std::isfinite(centerFrequency) && centerFrequency > 0.0
            && centerFrequency < sampleRate_ / 2.0) {
        centerFrequency_.store(centerFrequency);
    }
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

void ReceiveModem::processSample(float sample) {
    const double phaseStep =
        2.0 * kPi * activeCenterFrequency_ / sampleRate_;
    const double inPhase = 2.0 * static_cast<double>(sample)
        * std::cos(mixerPhase_);
    const double quadrature = -2.0 * static_cast<double>(sample)
        * std::sin(mixerPhase_);
    mixerPhase_ += phaseStep;
    if (mixerPhase_ >= 2.0 * kPi) {
        mixerPhase_ -= 2.0 * kPi;
    }

    lowPassI_ += lowPassAlpha_ * (inPhase - lowPassI_);
    lowPassQ_ += lowPassAlpha_ * (quadrature - lowPassQ_);
    filteredI_ += lowPassAlpha_ * (lowPassI_ - filteredI_);
    filteredQ_ += lowPassAlpha_ * (lowPassQ_ - filteredQ_);
    const double magnitude = std::hypot(filteredI_, filteredQ_);
    double frequency = 0.0;
    if (havePreviousBaseband_ && magnitude > kMinimumMagnitude) {
        const double cross = filteredQ_ * previousI_
            - filteredI_ * previousQ_;
        const double dot = filteredI_ * previousI_
            + filteredQ_ * previousQ_;
        frequency = std::atan2(cross, dot) * sampleRate_ / (2.0 * kPi);
    }
    previousI_ = filteredI_;
    previousQ_ = filteredQ_;
    havePreviousBaseband_ = true;
    frequencyHistory_.push_back(static_cast<float>(frequency));
    magnitudeHistory_.push_back(static_cast<float>(magnitude));
    ++totalSamples_;

    if (synchronized_.load()) {
        if (magnitude < kMinimumMagnitude) {
            ++lowSignalSamples_;
        } else {
            lowSignalSamples_ = 0;
        }
        if (lowSignalSamples_
                > static_cast<std::uint64_t>(sampleRate_ * 0.25)) {
            resetSignalState();
        }
    }
}

void ReceiveModem::searchPreamble() {
    if (synchronized_.load()) {
        return;
    }

    const std::uint64_t minimumSymbolSpan = static_cast<std::uint64_t>(
        std::ceil((kHeaderSymbols - kMaxMissingPreambleSymbols)
                  * symbolPeriodNominal_));
    const std::uint64_t scanStep = std::max<std::uint64_t>(
        1, static_cast<std::uint64_t>(std::llround(
               symbolPeriodNominal_ / 16.0)));
    while (nextSearchStart_ + minimumSymbolSpan <= totalSamples_) {
        for (std::size_t missingSymbols = 0;
             missingSymbols <= kMaxMissingPreambleSymbols;
             ++missingSymbols) {
            const std::size_t symbolCount =
                kHeaderSymbols - missingSymbols;
            const std::uint64_t symbolSpan = static_cast<std::uint64_t>(
                std::ceil(symbolCount * symbolPeriodNominal_));
            if (nextSearchStart_ + symbolSpan > totalSamples_) {
                continue;
            }
            for (const bool reverse : {false, true}) {
                double coarseOffset = 0.0;
                double coarseScore = 0.0;
                if (scorePreamble(
                            static_cast<double>(nextSearchStart_),
                            symbolPeriodNominal_, reverse, missingSymbols,
                            symbolCount, coarseOffset, coarseScore)
                        && coarseScore
                            <= kToneSpacing * kPreambleTolerance) {
                    double refinedStart = 0.0;
                    double refinedPeriod = 0.0;
                    double refinedOffset = 0.0;
                    double refinedScore = 0.0;
                    if (estimatePreambleTiming(
                                nextSearchStart_, symbolCount,
                                refinedStart, refinedPeriod)
                            && scorePreamble(
                                refinedStart, refinedPeriod, reverse,
                                missingSymbols, symbolCount,
                                refinedOffset, refinedScore)
                            && refinedScore
                                <= kToneSpacing * kPreambleTolerance) {
                        frequencyOffset_ = refinedOffset;
                        symbolPeriod_ = refinedPeriod;
                        nextSymbolStart_ =
                            refinedStart + symbolCount * symbolPeriod_;
                        previousTone_ = kHeaderTones.back();
                        reverse_ = reverse;
                        varicodeBuffer_.clear();
                        pendingCarriageReturn_ = false;
                        suppressNextCarriageReturn_ = false;
                        lowSignalSamples_ = 0;
                        synchronized_.store(true);
                        return;
                    }
                }
            }
        }
        nextSearchStart_ += scanStep;
    }
}

bool ReceiveModem::estimatePreambleTiming(
        std::uint64_t start, std::size_t symbolCount, double& refinedStart,
        double& refinedPeriod) const {
    const std::size_t boundaryCount = symbolCount - 1;
    std::array<double, kHeaderSymbols - 1> boundaries{};
    const std::int64_t radius = static_cast<std::int64_t>(std::llround(
        symbolPeriodNominal_ * kPreambleBoundarySearchFraction));

    for (std::size_t boundaryIndex = 0;
         boundaryIndex < boundaryCount; ++boundaryIndex) {
        const std::size_t symbol = boundaryIndex + 1;
        const std::int64_t expected = static_cast<std::int64_t>(
            std::llround(static_cast<double>(start)
                         + symbol * symbolPeriodNominal_));
        const std::int64_t first = std::max<std::int64_t>(
            static_cast<std::int64_t>(historyBase_) + 1,
            expected - radius);
        const std::int64_t last = std::min<std::int64_t>(
            static_cast<std::int64_t>(totalSamples_) - 1,
            expected + radius);
        double maximumChange = 0.0;
        std::int64_t observed = expected;
        for (std::int64_t sample = first; sample <= last; ++sample) {
            const std::size_t index = static_cast<std::size_t>(
                sample - historyBase_);
            const double change = std::abs(
                frequencyHistory_[index] - frequencyHistory_[index - 1]);
            if (change > maximumChange) {
                maximumChange = change;
                observed = sample;
            }
        }
        if (maximumChange <= 0.01) {
            return false;
        }
        boundaries[boundaryIndex] = static_cast<double>(observed);
    }

    double sumIndex = 0.0;
    double sumBoundary = 0.0;
    double sumIndexSquared = 0.0;
    double sumIndexBoundary = 0.0;
    for (std::size_t index = 0; index < boundaryCount; ++index) {
        const double symbol = static_cast<double>(index + 1);
        sumIndex += symbol;
        sumBoundary += boundaries[index];
        sumIndexSquared += symbol * symbol;
        sumIndexBoundary += symbol * boundaries[index];
    }
    const double count = static_cast<double>(boundaryCount);
    const double denominator =
        count * sumIndexSquared - sumIndex * sumIndex;
    refinedPeriod =
        (count * sumIndexBoundary - sumIndex * sumBoundary) / denominator;
    refinedStart = (sumBoundary - refinedPeriod * sumIndex) / count;

    double residualPower = 0.0;
    for (std::size_t index = 0; index < boundaryCount; ++index) {
        const double predicted =
            refinedStart + (index + 1) * refinedPeriod;
        const double residual = boundaries[index] - predicted;
        residualPower += residual * residual;
    }
    const double rmsResidual = std::sqrt(residualPower / count);
    return refinedPeriod >= symbolPeriodNominal_ * 0.98
        && refinedPeriod <= symbolPeriodNominal_ * 1.02
        && rmsResidual <= symbolPeriodNominal_ * 0.03;
}

bool ReceiveModem::scorePreamble(double start, double period, bool reverse,
                                std::size_t firstHeaderSymbol,
                                std::size_t symbolCount,
                                double& frequencyOffset,
                                double& score) const {
    std::array<double, kHeaderSymbols> residuals{};
    double residualSum = 0.0;
    for (std::size_t symbol = 0; symbol < symbolCount; ++symbol) {
        double frequency = 0.0;
        double magnitude = 0.0;
        const double symbolStart = start + symbol * period;
        if (!meanFrequency(symbolStart, period, frequency, magnitude)
                || magnitude < kMinimumMagnitude) {
            return false;
        }
        const unsigned int headerTone =
            kHeaderTones[firstHeaderSymbol + symbol];
        const unsigned int expectedTone = reverse
            ? kToneCount - 1U - headerTone : headerTone;
        const double expected =
            (static_cast<double>(expectedTone) - 8.5) * kToneSpacing;
        residuals[symbol] = frequency - expected;
        residualSum += residuals[symbol];
    }

    frequencyOffset = residualSum / symbolCount;
    double errorPower = 0.0;
    for (const double residual : residuals) {
        const double error = residual - frequencyOffset;
        errorPower += error * error;
    }
    score = std::sqrt(errorPower / symbolCount);
    return true;
}

bool ReceiveModem::meanFrequency(double start, double period,
                                 double& frequency,
                                 double& magnitude) const {
    const std::uint64_t first = static_cast<std::uint64_t>(
        std::max(0.0, std::ceil(start + 0.2 * period)));
    const std::uint64_t last = static_cast<std::uint64_t>(
        std::max(0.0, std::floor(start + 0.8 * period)));
    if (last <= first || first < historyBase_ || last > totalSamples_) {
        return false;
    }

    double weightedFrequency = 0.0;
    double totalWeight = 0.0;
    for (std::uint64_t sample = first; sample < last; ++sample) {
        const std::size_t index = static_cast<std::size_t>(
            sample - historyBase_);
        const double sampleMagnitude = magnitudeHistory_[index];
        const double weight = sampleMagnitude * sampleMagnitude;
        weightedFrequency += frequencyHistory_[index] * weight;
        totalWeight += weight;
    }
    if (totalWeight <= 1.0e-12) {
        return false;
    }
    frequency = weightedFrequency / totalWeight;
    magnitude = std::sqrt(totalWeight / (last - first));
    return true;
}

void ReceiveModem::decodeAvailableSymbols() {
    while (synchronized_.load()
            && nextSymbolStart_ + symbolPeriod_ <= totalSamples_) {
        const double symbolStart = nextSymbolStart_;
        const unsigned int measuredTone = decodeSymbol(symbolStart);
        const unsigned int currentTone = reverse_
            ? kToneCount - 1U - measuredTone : measuredTone;
        const unsigned int symbol = symbolFromTones(previousTone_, currentTone);
        if (symbol < 16U) {
            decodeNibble(symbol);
        } else {
            varicodeBuffer_.clear();
        }

        double nextStart = symbolStart + symbolPeriod_;
        if (currentTone != previousTone_) {
            const std::int64_t expectedBoundary =
                static_cast<std::int64_t>(std::llround(symbolStart));
            const std::int64_t radius = static_cast<std::int64_t>(
                std::llround(symbolPeriod_ * kTimingSearchFraction));
            double maximumChange = 0.0;
            std::int64_t observedBoundary = expectedBoundary;
            const std::int64_t first = std::max<std::int64_t>(
                static_cast<std::int64_t>(historyBase_) + 1,
                expectedBoundary - radius);
            const std::int64_t last = std::min<std::int64_t>(
                static_cast<std::int64_t>(totalSamples_) - 1,
                expectedBoundary + radius);
            for (std::int64_t sample = first; sample <= last; ++sample) {
                const std::size_t index = static_cast<std::size_t>(
                    sample - historyBase_);
                const double change = std::abs(
                    frequencyHistory_[index]
                    - frequencyHistory_[index - 1]);
                if (change > maximumChange) {
                    maximumChange = change;
                    observedBoundary = sample;
                }
            }
            if (maximumChange > 0.01) {
                const double timingError =
                    static_cast<double>(observedBoundary) - symbolStart;
                symbolPeriod_ = std::clamp(
                    symbolPeriod_ + 0.02 * timingError,
                    symbolPeriodNominal_ * 0.98,
                    symbolPeriodNominal_ * 1.02);
                nextStart = static_cast<double>(observedBoundary)
                    + symbolPeriod_;
            }
        }
        previousTone_ = currentTone;
        nextSymbolStart_ = nextStart;
    }
}

unsigned int ReceiveModem::decodeSymbol(double start) {
    double frequency = 0.0;
    double magnitude = 0.0;
    if (!meanFrequency(start, symbolPeriod_, frequency, magnitude)
            || magnitude < kMinimumMagnitude) {
        return previousTone_;
    }
    const double tone = (frequency - frequencyOffset_) / kToneSpacing + 8.5;
    return static_cast<unsigned int>(wrapTone(std::round(tone)));
}

void ReceiveModem::decodeNibble(unsigned int symbol) {
    if ((symbol & 0x8U) == 0) {
        if (!varicodeBuffer_.empty()) {
            char character = '\0';
            if (characterForVaricode(varicodeBuffer_, character)) {
                if (character == '\x02' || character == '\x04') {
                    pendingCarriageReturn_ = false;
                    suppressNextCarriageReturn_ = true;
                } else if (character == '\r') {
                    if (suppressNextCarriageReturn_) {
                        suppressNextCarriageReturn_ = false;
                    } else {
                        if (pendingCarriageReturn_) {
                            emitCharacter('\r');
                        }
                        pendingCarriageReturn_ = true;
                    }
                } else if (character != '\0') {
                    suppressNextCarriageReturn_ = false;
                    if (pendingCarriageReturn_) {
                        emitCharacter('\r');
                        pendingCarriageReturn_ = false;
                    }
                    emitCharacter(character);
                }
            }
        }
        varicodeBuffer_.clear();
    }

    varicodeBuffer_.push_back(
        "0123456789ABCDEF"[symbol & 0x0fU]);
    if (varicodeBuffer_.size() > 3) {
        varicodeBuffer_.clear();
    }
}

void ReceiveModem::emitCharacter(char character) {
    if (textCallback_) {
        textCallback_(character);
    }
}

void ReceiveModem::resetSignalState() {
    mixerPhase_ = 0.0;
    lowPassI_ = 0.0;
    lowPassQ_ = 0.0;
    filteredI_ = 0.0;
    filteredQ_ = 0.0;
    previousI_ = 0.0;
    previousQ_ = 0.0;
    havePreviousBaseband_ = false;
    frequencyOffset_ = 0.0;
    frequencyHistory_.clear();
    magnitudeHistory_.clear();
    historyBase_ = 0;
    totalSamples_ = 0;
    nextSearchStart_ = 0;
    nextSymbolStart_ = 0.0;
    symbolPeriod_ = symbolPeriodNominal_;
    previousTone_ = 0;
    reverse_ = false;
    lowSignalSamples_ = 0;
    synchronized_.store(false);
    varicodeBuffer_.clear();
    pendingCarriageReturn_ = false;
    suppressNextCarriageReturn_ = false;
}

void ReceiveModem::pruneHistory() {
    const std::uint64_t keepFrom = synchronized_.load()
        ? static_cast<std::uint64_t>(std::max(
              0.0, std::floor(nextSymbolStart_ - 2.0 * symbolPeriod_)))
        : nextSearchStart_;
    if (keepFrom <= historyBase_ + sampleRate_ / 2.0) {
        return;
    }
    const std::size_t discard = static_cast<std::size_t>(
        std::min<std::uint64_t>(
            keepFrom - historyBase_, frequencyHistory_.size()));
    frequencyHistory_.erase(
        frequencyHistory_.begin(),
        frequencyHistory_.begin() + static_cast<std::ptrdiff_t>(discard));
    magnitudeHistory_.erase(
        magnitudeHistory_.begin(),
        magnitudeHistory_.begin() + static_cast<std::ptrdiff_t>(discard));
    historyBase_ += discard;
}

}  // namespace rtty::modems::dominoex

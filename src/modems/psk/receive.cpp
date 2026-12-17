#include "rtty/modems/psk/receive.hpp"

#include "rtty/modems/psk/wire.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rtty::modems::psk {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kLowPassCutoffHz = 120.0;
constexpr double kMinimumPowerRatio = 0.18;
constexpr double kBitZeroThreshold = 0.35;
constexpr double kSignalPresenceRatio = 0.05;
constexpr double kSymbolWindowHalfWidth = 0.4;
constexpr double kTimingShapeGain = 0.4;
constexpr std::uint64_t kTimingMetricDecimation = 16;

}  // namespace

ReceiveModem::ReceiveModem(
        double sampleRate, double centerFrequency, double baudRate)
    : sampleRate_(sampleRate),
      baudRate_(baudRate),
      centerFrequency_(centerFrequency),
      activeCenterFrequency_(centerFrequency),
      lowPassAlpha_(1.0 - std::exp(
          -2.0 * kPi * kLowPassCutoffHz / sampleRate)) {
    resetSignalState();
}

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
        processSample(samples[i], totalSamples_);
        ++totalSamples_;
    }
}

void ReceiveModem::reset() {
    activeCenterFrequency_ = centerFrequency_.load();
    resetSignalState();
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    centerFrequency_.store(centerFrequency);
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

void ReceiveModem::processSample(float sample, std::uint64_t sampleIndex) {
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
    const double power = lowPassI_ * lowPassI_ + lowPassQ_ * lowPassQ_;
    peakPower_ = std::max(power, peakPower_ * 0.99995);

    detectPreambleMinimum(power, sampleIndex);

    if (synchronized_.load()) {
        if (power < peakPower_ * 0.01) {
            ++lowSignalSamples_;
        } else {
            lowSignalSamples_ = 0;
        }
        if (lowSignalSamples_ > static_cast<std::uint64_t>(sampleRate_ * 0.25)) {
            resetSignalState();
        }
    }

    if (synchronized_.load()) {
        const double halfWindow =
            symbolPeriodSamples_ * kSymbolWindowHalfWidth;
        if (!symbolWindowActive_
                && static_cast<double>(sampleIndex)
                    >= nextSymbolCenter_ - halfWindow) {
            symbolWindowActive_ = true;
            windowLeftAmplitude_ = 0.0;
            windowRightAmplitude_ = 0.0;
            windowLeftSamples_ = 0;
            windowRightSamples_ = 0;
            windowMinimumPower_ = power;
            windowMaximumPower_ = power;
            windowMinimumSample_ = sampleIndex;
        }
        if (symbolWindowActive_) {
            if (sampleIndex % kTimingMetricDecimation == 0) {
                if (static_cast<double>(sampleIndex) < nextSymbolCenter_) {
                    windowLeftAmplitude_ += std::sqrt(power);
                    ++windowLeftSamples_;
                } else {
                    windowRightAmplitude_ += std::sqrt(power);
                    ++windowRightSamples_;
                }
            }
            if (power < windowMinimumPower_) {
                windowMinimumPower_ = power;
                windowMinimumSample_ = sampleIndex;
            }
            windowMaximumPower_ = std::max(windowMaximumPower_, power);
            if (static_cast<double>(sampleIndex)
                    >= nextSymbolCenter_ + halfWindow) {
                finishSymbolWindow();
            }
        }
    }

    if (havePowerHistory_) {
        olderPower_ = previousPower_;
        previousPower_ = power;
    } else {
        previousPower_ = power;
        havePowerHistory_ = true;
    }
}

void ReceiveModem::detectPreambleMinimum(
        double power, std::uint64_t sampleIndex) {
    if (synchronized_.load() || sampleIndex == 0 || peakPower_ <= 1.0e-12) {
        return;
    }
    if (previousPower_ >= olderPower_ || previousPower_ > power
            || previousPower_ >= peakPower_ * kMinimumPowerRatio) {
        return;
    }

    const std::uint64_t minimumSample = sampleIndex - 1;
    const double nominalPeriod = sampleRate_ / baudRate_;
    if (preambleMinimumCount_ == 0) {
        preambleMinimumCount_ = 1;
        preamblePeriodSamples_ = nominalPeriod;
        lastPreambleMinimum_ = minimumSample;
        return;
    }

    const double interval = static_cast<double>(
        minimumSample - lastPreambleMinimum_);
    if (interval < nominalPeriod * 0.65) {
        return;
    }
    if (interval > preamblePeriodSamples_ * 1.35) {
        preambleMinimumCount_ = 1;
        preamblePeriodSamples_ = nominalPeriod;
        lastPreambleMinimum_ = minimumSample;
        return;
    }

    preamblePeriodSamples_ = 0.85 * preamblePeriodSamples_ + 0.15 * interval;
    lastPreambleMinimum_ = minimumSample;
    ++preambleMinimumCount_;
    if (preambleMinimumCount_ >= kPreambleBits) {
        symbolPeriodSamples_ = preamblePeriodSamples_;
        nextSymbolCenter_ = static_cast<double>(minimumSample)
            + symbolPeriodSamples_;
        symbolIndex_ = 0;
        haveLastDataZero_ = false;
        symbolWindowActive_ = false;
        lowSignalSamples_ = 0;
        synchronized_.store(true);
    }
}

void ReceiveModem::finishSymbolWindow() {
    if (windowMaximumPower_ < peakPower_ * kSignalPresenceRatio) {
        varicodeBuffer_.clear();
        previousBitWasZero_ = false;
        ++symbolIndex_;
        nextSymbolCenter_ += symbolPeriodSamples_;
        symbolWindowActive_ = false;
        return;
    }

    const unsigned int bit = windowMinimumPower_
            < peakPower_ * kBitZeroThreshold
        ? 0U : 1U;
    const double predictedCenter = nextSymbolCenter_;
    const std::uint64_t actualCenter = windowMinimumSample_;
    const double leftMean = windowLeftSamples_ == 0 ? 0.0
        : windowLeftAmplitude_ / windowLeftSamples_;
    const double rightMean = windowRightSamples_ == 0 ? 0.0
        : windowRightAmplitude_ / windowRightSamples_;
    const double meanSum = leftMean + rightMean;
    const double envelopeTimingError = meanSum > 1.0e-12
        ? (rightMean - leftMean) / meanSum : 0.0;

    if (bit == 0) {
        if (haveLastDataZero_ && symbolIndex_ > lastDataZeroSymbol_) {
            const std::uint64_t symbolDistance =
                symbolIndex_ - lastDataZeroSymbol_;
            const double measuredPeriod = static_cast<double>(
                actualCenter - lastDataZeroSample_) / symbolDistance;
            const double nominalPeriod = sampleRate_ / baudRate_;
            if (measuredPeriod > nominalPeriod * 0.8
                    && measuredPeriod < nominalPeriod * 1.2) {
                symbolPeriodSamples_ = 0.9 * symbolPeriodSamples_
                    + 0.1 * measuredPeriod;
            }
        }
        lastDataZeroSample_ = actualCenter;
        lastDataZeroSymbol_ = symbolIndex_;
        haveLastDataZero_ = true;
    }

    decodeBit(bit);
    ++symbolIndex_;
    const double minimumTimingError =
        static_cast<double>(actualCenter) - predictedCenter;
    const double timingCorrection = bit == 0
        ? 0.35 * (0.5 * minimumTimingError
            + 0.5 * kTimingShapeGain * symbolPeriodSamples_
                * envelopeTimingError)
        : 0.0;
    nextSymbolCenter_ = predictedCenter + symbolPeriodSamples_
        + timingCorrection;
    symbolWindowActive_ = false;
}

void ReceiveModem::decodeBit(unsigned int bit) {
    if (bit == 0) {
        if (previousBitWasZero_) {
            if (!varicodeBuffer_.empty()
                    && varicodeBuffer_.back() == '0') {
                varicodeBuffer_.pop_back();
            }
            char character = '\0';
            if (characterForVaricode(varicodeBuffer_, character)
                    && textCallback_) {
                textCallback_(character);
            }
            varicodeBuffer_.clear();
            previousBitWasZero_ = false;
            return;
        }
        varicodeBuffer_.push_back('0');
        previousBitWasZero_ = true;
    } else {
        varicodeBuffer_.push_back('1');
        previousBitWasZero_ = false;
    }

    if (varicodeBuffer_.size() > 12) {
        varicodeBuffer_.clear();
        previousBitWasZero_ = false;
    }
}

void ReceiveModem::resetSignalState() {
    mixerPhase_ = 0.0;
    lowPassI_ = 0.0;
    lowPassQ_ = 0.0;
    peakPower_ = 0.0;
    olderPower_ = 0.0;
    previousPower_ = 0.0;
    havePowerHistory_ = false;
    totalSamples_ = 0;
    lastPreambleMinimum_ = 0;
    preambleMinimumCount_ = 0;
    preamblePeriodSamples_ = sampleRate_ / baudRate_;
    symbolPeriodSamples_ = preamblePeriodSamples_;
    nextSymbolCenter_ = 0.0;
    symbolIndex_ = 0;
    lastDataZeroSample_ = 0;
    lastDataZeroSymbol_ = 0;
    haveLastDataZero_ = false;
    windowLeftAmplitude_ = 0.0;
    windowRightAmplitude_ = 0.0;
    windowLeftSamples_ = 0;
    windowRightSamples_ = 0;
    windowMinimumPower_ = 0.0;
    windowMaximumPower_ = 0.0;
    windowMinimumSample_ = 0;
    symbolWindowActive_ = false;
    lowSignalSamples_ = 0;
    varicodeBuffer_.clear();
    previousBitWasZero_ = false;
    synchronized_.store(false);
}

}  // namespace rtty::modems::psk

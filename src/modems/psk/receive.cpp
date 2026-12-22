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
constexpr std::uint64_t kAfcDecimation = 16;
constexpr double kAfcDelaySeconds = 0.004;
constexpr double kAfcIntervalSeconds = 0.05;
constexpr double kAfcRangeHz = 40.0;
constexpr double kAfcMinCoherence = 0.75;

}  // namespace

ReceiveModem::ReceiveModem(
        double sampleRate, double centerFrequency, double baudRate, bool robust)
    : sampleRate_(sampleRate),
      baudRate_(baudRate),
      robust_(robust),
      centerFrequency_(centerFrequency),
      activeCenterFrequency_(centerFrequency),
      afcDelay_(std::max<std::size_t>(1, static_cast<std::size_t>(
          std::round(sampleRate * kAfcDelaySeconds / kAfcDecimation)))),
      lowPassAlpha_(1.0 - std::exp(
          -2.0 * kPi * (robust ? std::max(kLowPassCutoffHz, baudRate * 1.5)
                               : kLowPassCutoffHz) / sampleRate)) {
    resetSignalState();
}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr) {
        return;
    }
    bool retuned;
    bool afcChanged;
    {
        std::lock_guard<std::mutex> lock(tuningMutex_);
        retuned = tuningRevision_ != activeTuningRevision_;
        afcChanged = activeAfcRevision_ != afcRevision_;
        activeTuningRevision_ = tuningRevision_;
        activeAfcRevision_ = afcRevision_;
        activeCenterFrequency_ = centerFrequency_;
        activeCorrectionHz_ = afcStatus_.correctionHz;
        activeAfcEnabled_ = afcEnabled_;
    }
    if (retuned) {
        resetSignalState();
    } else if (afcChanged) {
        resetAfcEstimator();
    }
    for (std::size_t i = 0; i < count; ++i) {
        processSample(samples[i], totalSamples_);
        ++totalSamples_;
    }
}

void ReceiveModem::reset() {
    {
        std::lock_guard<std::mutex> lock(tuningMutex_);
        activeCenterFrequency_ = centerFrequency_;
        afcStatus_ = {};
        activeCorrectionHz_ = 0.0;
        activeTuningRevision_ = tuningRevision_;
    }
    resetSignalState();
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    if (!std::isfinite(centerFrequency) || centerFrequency <= 0.0
            || centerFrequency >= sampleRate_ / 2.0) {
        return;
    }
    std::lock_guard<std::mutex> lock(tuningMutex_);
    centerFrequency_ = centerFrequency;
    afcStatus_ = {};
    ++tuningRevision_;
}

void ReceiveModem::setAfcEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(tuningMutex_);
    if (afcEnabled_ != enabled) {
        if (!enabled) {
            centerFrequency_ += afcStatus_.correctionHz;
        }
        afcStatus_ = {};
        afcEnabled_ = enabled;
        ++afcRevision_;
    }
}

double ReceiveModem::effectiveCenterFrequency() const {
    std::lock_guard<std::mutex> lock(tuningMutex_);
    return centerFrequency_ + afcStatus_.correctionHz;
}

AfcStatus ReceiveModem::afcStatus() const {
    std::lock_guard<std::mutex> lock(tuningMutex_);
    return afcStatus_;
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

void ReceiveModem::processSample(float sample, std::uint64_t sampleIndex) {
    const double phaseStep =
        2.0 * kPi * (activeCenterFrequency_ + activeCorrectionHz_) / sampleRate_;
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

    if (activeAfcEnabled_ && sampleIndex % kAfcDecimation == 0) {
        processAfc(sampleIndex);
    }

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

void ReceiveModem::processAfc(std::uint64_t sampleIndex) {
    const std::complex<double> sample(lowPassI_, lowPassQ_);
    const auto delayed = afcDelay_[afcDelayPosition_];
    const auto adjacent =
        afcDelay_[(afcDelayPosition_ + afcDelay_.size() - 1) % afcDelay_.size()];
    afcDelay_[afcDelayPosition_] = sample;
    afcDelayPosition_ = (afcDelayPosition_ + 1) % afcDelay_.size();
    if (afcDelaySamples_ < afcDelay_.size()) {
        ++afcDelaySamples_;
        return;
    }
    // Squaring the delayed phase difference removes BPSK's 180-degree reversals.
    const auto difference = sample * std::conj(delayed);
    const auto shortDifference = sample * std::conj(adjacent);
    afcShortCorrelation_ += shortDifference * shortDifference;
    if (difference.real() < 0.0
            && std::norm(sample) > peakPower_ * 0.01
            && std::norm(delayed) > peakPower_ * 0.01
            && sampleIndex - lastAfcReversal_
                >= static_cast<std::uint64_t>(sampleRate_ / (2.0 * baudRate_))) {
        ++afcReversals_;
        lastAfcReversal_ = sampleIndex;
    }
    afcCorrelation_ += difference * difference;
    afcWeight_ += std::norm(difference);
    ++afcMeasurements_;
    const auto interval = std::max<std::size_t>(1, static_cast<std::size_t>(
        sampleRate_ * std::max(kAfcIntervalSeconds, 2.5 / baudRate_)
        / kAfcDecimation));
    if (afcMeasurements_ < interval) {
        return;
    }
    const double coherence = afcWeight_ > 1.0e-18
        ? std::abs(afcCorrelation_) / afcWeight_ : 0.0;
    const double delaySeconds = afcDelay_.size() * kAfcDecimation / sampleRate_;
    const double offset = std::arg(afcCorrelation_) / (4.0 * kPi * delaySeconds);
    const double shortOffset = std::arg(afcShortCorrelation_)
        * sampleRate_ / (4.0 * kPi * kAfcDecimation);
    // The short delay distinguishes aliases of the longer phase measurement.
    const bool reliable = (synchronized_.load() || preambleMinimumCount_ >= 8)
        && afcReversals_ >= 2 && peakPower_ > 1.0e-9
        && coherence >= kAfcMinCoherence
        && std::abs(offset) <= kAfcRangeHz
        && std::abs(offset - shortOffset) <= 10.0;
    {
        std::lock_guard<std::mutex> lock(tuningMutex_);
        if (afcEnabled_ && tuningRevision_ == activeTuningRevision_
                && afcRevision_ == activeAfcRevision_) {
            if (reliable) {
                lastAfcReliable_ = sampleIndex;
                haveAfcReliable_ = true;
                afcStatus_.tracking = true;
                const double lower = std::clamp(
                    (baudRate_ / 2.0 - centerFrequency_) / 2.0, -kAfcRangeHz, 0.0);
                const double upper = std::clamp(
                    (sampleRate_ / 2.0 - baudRate_ / 2.0 - centerFrequency_) / 2.0,
                    0.0, kAfcRangeHz);
                const double adjustment = std::clamp(offset * 0.5, -5.0, 5.0);
                afcStatus_.correctionHz = std::clamp(
                    afcStatus_.correctionHz + adjustment, lower, upper);
                afcStatus_.frequencyOffsetHz = offset;
                afcStatus_.limited =
                    (afcStatus_.correctionHz <= lower + 0.01 && offset < -0.5)
                    || (afcStatus_.correctionHz >= upper - 0.01 && offset > 0.5);
                activeCorrectionHz_ = afcStatus_.correctionHz;
            } else if (!haveAfcReliable_ || sampleIndex - lastAfcReliable_
                       > static_cast<std::uint64_t>(sampleRate_ * 0.3)) {
                afcStatus_.tracking = false;
                afcStatus_.limited = false;
            }
        }
    }
    afcCorrelation_ = {};
    afcShortCorrelation_ = {};
    afcWeight_ = 0.0;
    afcMeasurements_ = 0;
    afcReversals_ = 0;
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
    const double periods = robust_ ? std::round(interval / preamblePeriodSamples_) : 1.0;
    const double measuredPeriod = interval / std::max(1.0, periods);
    if ((!robust_ && interval > preamblePeriodSamples_ * 1.35)
            || (robust_ && (periods > 8.0
                || std::abs(measuredPeriod - preamblePeriodSamples_)
                    > nominalPeriod * 0.20))) {
        preambleMinimumCount_ = 1;
        preamblePeriodSamples_ = nominalPeriod;
        lastPreambleMinimum_ = minimumSample;
        return;
    }

    preamblePeriodSamples_ = 0.85 * preamblePeriodSamples_ + 0.15 * measuredPeriod;
    lastPreambleMinimum_ = minimumSample;
    ++preambleMinimumCount_;
    if ((robust_ && preambleMinimumCount_ >= 16)
            || (!robust_ && preambleMinimumCount_ >= kPreambleBits)
            || (activeAfcEnabled_ && haveAfcReliable_
                && preambleMinimumCount_ >= (robust_ ? 12 : kPreambleBits - 8))) {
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
        if (robust_) {
            decodeRobustSymbol(0.0F);
        } else {
            varicodeBuffer_.clear();
            previousBitWasZero_ = false;
        }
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

    if (robust_) {
        const double ratio = windowMaximumPower_ > 1.0e-12
            ? windowMinimumPower_ / windowMaximumPower_ : 1.0;
        decodeRobustSymbol(static_cast<float>(
            std::clamp((ratio - kBitZeroThreshold) * 4.0, -1.0, 1.0)));
    } else {
        decodeBit(bit);
    }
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

void ReceiveModem::decodeRobustSymbol(float softBit) {
    for (std::size_t i = 0; i < robustCandidates_.size(); ++i) {
        auto& candidate = robustCandidates_[i];
        if (!candidate.havePending) {
            candidate.pending = softBit;
            candidate.havePending = true;
            continue;
        }
        candidate.havePending = false;
        const float second = candidate.deinterleaver.process(softBit);
        unsigned int bit = 0;
        const bool decoded = candidate.decoder.process(candidate.pending, second, bit);
        ++candidate.pairs;
        if (candidate.pairs > kPsk125rInterleaverDepth + 45) {
            candidate.cost = candidate.cost * 0.95
                + candidate.decoder.lastCost() * 0.05;
        }
        if (decoded && candidate.pairs > kPsk125rInterleaverDepth + 45) {
            decodeRobustBit(i, bit);
        }
    }
    if (selectedRobustCandidate_ < 0
            && robustCandidates_[0].pairs > kPsk125rInterleaverDepth + 75
            && robustCandidates_[1].pairs > kPsk125rInterleaverDepth + 75
            && (std::abs(robustCandidates_[0].cost - robustCandidates_[1].cost) > 0.02
                || robustCandidates_[0].pairs > 320)) {
        selectedRobustCandidate_ = robustCandidates_[0].cost <= robustCandidates_[1].cost
            ? 0 : 1;
        auto& selected = robustCandidates_[static_cast<std::size_t>(selectedRobustCandidate_)];
        if (textCallback_) for (char character : selected.pendingText) textCallback_(character);
        selected.pendingText.clear();
        robustCandidates_[1 - selectedRobustCandidate_].pendingText.clear();
    }
}

void ReceiveModem::decodeRobustBit(std::size_t index, unsigned int bit) {
    auto& candidate = robustCandidates_[index];
    // Acquisition can start inside a code; recognize the next complete null.
    candidate.recentBits.push_back(bit == 0 ? '0' : '1');
    if (candidate.recentBits.size() > mfsk::kNullCode.size() + 1) {
        candidate.recentBits.erase(0, 1);
    }
    if (candidate.recentBits.size() == mfsk::kNullCode.size() + 1
            && candidate.recentBits.back() == '1'
            && std::string_view(candidate.recentBits.data(), mfsk::kNullCode.size())
                == mfsk::kNullCode) {
        candidate.code = "1";
        return;
    }
    candidate.code.push_back(bit == 0 ? '0' : '1');
    if (candidate.code.size() >= 3
            && candidate.code.compare(candidate.code.size() - 3, 3, "001") == 0) {
        const std::string_view code(candidate.code.data(), candidate.code.size() - 1);
        char character = '\0';
        bool found = true;
        if (code == mfsk::kBackspaceCode) character = '\b';
        else if (code == mfsk::kCarriageReturnCode) character = '\r';
        else if (code == mfsk::kLineFeedCode) character = '\n';
        else if (code == mfsk::kNullCode) character = '\0';
        else {
            const auto entry = std::find_if(mfsk::kVaricode.begin(), mfsk::kVaricode.end(),
                [code](const auto& value) { return value.bits == code; });
            found = entry != mfsk::kVaricode.end();
            if (found) character = entry->character;
        }
        if (found && character != '\0') {
            if (selectedRobustCandidate_ < 0) {
                candidate.pendingText.push_back(character);
            } else if (static_cast<std::size_t>(selectedRobustCandidate_) == index
                       && textCallback_) {
                textCallback_(character);
            }
        }
        candidate.code = "1";
    } else if (candidate.code.size() > 20) {
        candidate.code.clear();
    }
}

void ReceiveModem::decodeBit(unsigned int bit) {
    if (bit == 0) {
        if (varicodeBuffer_.empty()) {
            return;
        }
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

void ReceiveModem::resetAfcEstimator() {
    std::fill(afcDelay_.begin(), afcDelay_.end(), std::complex<double>{});
    afcDelayPosition_ = 0;
    afcDelaySamples_ = 0;
    afcCorrelation_ = {};
    afcShortCorrelation_ = {};
    afcWeight_ = 0.0;
    afcMeasurements_ = 0;
    afcReversals_ = 0;
    lastAfcReversal_ = 0;
    lastAfcReliable_ = 0;
    haveAfcReliable_ = false;
}

void ReceiveModem::resetSignalState() {
    resetAfcEstimator();
    {
        std::lock_guard<std::mutex> lock(tuningMutex_);
        afcStatus_.tracking = false;
        afcStatus_.limited = false;
    }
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
    robustCandidates_ = {};
    robustCandidates_[1].havePending = true;
    selectedRobustCandidate_ = -1;
    synchronized_.store(false);
}

}  // namespace rtty::modems::psk

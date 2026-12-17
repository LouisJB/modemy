#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/ita2.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rtty::modems::rtty {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinimumTonePower = 1.0e-9;
constexpr double kToneSeparationRatio = 1.12;
constexpr double kTuningProbeHz = 25.0;
constexpr double kTuningRangeHz = 40.0;
constexpr double kTuningCoherence = 0.025;

double goertzelCoefficient(double frequency, double sampleRate) {
    return 2.0 * std::cos(2.0 * kPi * frequency / sampleRate);
}

double goertzelPower(const std::vector<float>& samples, std::size_t offset,
                     const std::vector<double>& window, double coefficient) {
    double previous = 0.0;
    double previousPrevious = 0.0;

    for (std::size_t i = 0; i < window.size(); ++i) {
        const double current = samples[offset + i] * window[i]
            + coefficient * previous - previousPrevious;
        previousPrevious = previous;
        previous = current;
    }

    const double power = previous * previous
        + previousPrevious * previousPrevious
        - coefficient * previous * previousPrevious;
    const double normalization = static_cast<double>(window.size());
    return std::max(0.0, power) / (normalization * normalization);
}

}  // namespace

RttyReceiveModem::RttyReceiveModem(double sampleRate, double baudRate,
                                   double markFrequency, double shift,
                                   bool reversePolarity)
    : sampleRate_(sampleRate),
      shift_(shift),
      windowSize_(static_cast<std::size_t>(std::round(sampleRate * 0.012))),
      hopSize_(static_cast<std::size_t>(std::round(sampleRate * 0.005))),
      window_(windowSize_),
      markCoefficient_(goertzelCoefficient(markFrequency, sampleRate_)),
      spaceCoefficient_(goertzelCoefficient(markFrequency + shift, sampleRate_)),
      markFrequency_(markFrequency),
      spaceFrequency_(markFrequency + shift),
      baudRate_(baudRate),
      reversePolarity_(reversePolarity) {
    for (std::size_t i = 0; i < windowSize_; ++i) {
        window_[i] = 0.5 - 0.5 * std::cos(
            2.0 * kPi * static_cast<double>(i) /
            static_cast<double>(windowSize_ - 1));
    }
    reset();
}

void RttyReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) {
        return;
    }

    samples_.insert(samples_.end(), samples, samples + count);
    totalSamples_ += count;
    const auto halfWindow = static_cast<std::uint64_t>(windowSize_ / 2);

    while (nextAnalysisCenter_ + halfWindow <= totalSamples_) {
        const auto windowStart = nextAnalysisCenter_ - halfWindow;
        const auto offset = static_cast<std::size_t>(
            windowStart - bufferStartSample_);
        SignalStatus status;
        {
            std::lock_guard<std::mutex> lock(toneMutex_);
            status = analyzeWindow(offset);
        }
        if (signalCallback_) {
            signalCallback_(status);
        }

        Tone logicalTone = status.tone;
        if (reversePolarity_.load(std::memory_order_relaxed)) {
            if (logicalTone == Tone::Mark) {
                logicalTone = Tone::Space;
            } else if (logicalTone == Tone::Space) {
                logicalTone = Tone::Mark;
            }
        }

        if (logicalTone != Tone::None) {
            consumeTone(logicalTone, static_cast<double>(nextAnalysisCenter_));
            previousTone_ = logicalTone;
        }
        nextAnalysisCenter_ += hopSize_;
    }

    const auto keepFrom = nextAnalysisCenter_ - halfWindow;
    if (keepFrom > bufferStartSample_) {
        const auto removeCount = static_cast<std::size_t>(
            keepFrom - bufferStartSample_);
        samples_.erase(samples_.begin(), samples_.begin() + removeCount);
        bufferStartSample_ = keepFrom;
    }
}

void RttyReceiveModem::reset() {
    samples_.clear();
    bufferStartSample_ = 0;
    totalSamples_ = 0;
    nextAnalysisCenter_ = windowSize_ / 2;
    frameState_ = FrameState::Idle;
    previousTone_ = Tone::None;
    frameStartSample_ = 0.0;
    nextSymbolCenter_ = 0.0;
    symbolPeriodSamples_ = 0.0;
    dataCode_ = 0;
    dataBit_ = 0;
    figuresMode_ = false;
    std::lock_guard<std::mutex> lock(toneMutex_);
    afcCorrectionHz_ = 0.0;
    updateCoefficients();
    resetTuningState();
}

void RttyReceiveModem::setBaudRate(double baudRate) {
    if (baudRate > 0.0) {
        baudRate_.store(baudRate, std::memory_order_relaxed);
    }
}

void RttyReceiveModem::setCenterFrequency(double centerFrequency) {
    setToneFrequencies(
        centerFrequency - shift_ / 2.0,
        centerFrequency + shift_ / 2.0);
}

bool RttyReceiveModem::setToneFrequencies(double markFrequency,
                                          double spaceFrequency) {
    if (!std::isfinite(markFrequency) || !std::isfinite(spaceFrequency)
            || markFrequency <= 0.0 || spaceFrequency <= markFrequency
            || spaceFrequency >= sampleRate_ / 2.0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(toneMutex_);
    markFrequency_ = markFrequency;
    spaceFrequency_ = spaceFrequency;
    afcCorrectionHz_ = 0.0;
    updateCoefficients();
    resetTuningState();
    return true;
}

void RttyReceiveModem::setReversePolarity(bool reverse) {
    reversePolarity_.store(reverse, std::memory_order_relaxed);
}

void RttyReceiveModem::setAfcEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(toneMutex_);
    if (afcEnabled_ != enabled) {
        afcEnabled_ = enabled;
        afcCorrectionHz_ = 0.0;
        updateCoefficients();
        resetTuningState();
    }
}

double RttyReceiveModem::baudRate() const {
    return baudRate_.load(std::memory_order_relaxed);
}

double RttyReceiveModem::effectiveCenterFrequency() const {
    std::lock_guard<std::mutex> lock(toneMutex_);
    return (markFrequency_ + spaceFrequency_) / 2.0 + afcCorrectionHz_;
}

bool RttyReceiveModem::reversePolarity() const {
    return reversePolarity_.load(std::memory_order_relaxed);
}

void RttyReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

void RttyReceiveModem::setSignalCallback(SignalCallback callback) {
    signalCallback_ = std::move(callback);
}

SignalStatus RttyReceiveModem::analyzeWindow(std::size_t offset) {
    SignalStatus result;
    result.markPower = goertzelPower(
        samples_, offset, window_, markCoefficient_);
    result.spacePower = goertzelPower(
        samples_, offset, window_, spaceCoefficient_);

    const double stronger = std::max(result.markPower, result.spacePower);
    const double weaker = std::min(result.markPower, result.spacePower);
    result.detected = stronger > kMinimumTonePower;
    if (stronger > kMinimumTonePower
            && stronger > weaker * kToneSeparationRatio) {
        result.tone = result.markPower > result.spacePower
            ? Tone::Mark : Tone::Space;
    }

    double meanSquare = 0.0;
    for (std::size_t i = 0; i < windowSize_; ++i) {
        const double sample = samples_[offset + i];
        meanSquare += sample * sample;
    }
    meanSquare /= static_cast<double>(windowSize_);
    const double frequency = (result.tone == Tone::Mark
        ? markFrequency_ : spaceFrequency_) + afcCorrectionHz_;
    bool goodEstimate = result.tone != Tone::None
        && stronger > weaker * 2.0
        && stronger > meanSquare * kTuningCoherence
        && frequency > kTuningProbeHz
        && frequency + kTuningProbeHz < sampleRate_ / 2.0;
    double referenceOffset = 0.0;
    const double lowerLimit = std::max(-kTuningRangeHz, -markFrequency_ * 0.5);
    const double upperLimit = std::min(kTuningRangeHz,
        (sampleRate_ / 2.0 - spaceFrequency_) * 0.5);
    if (goodEstimate) {
        // Interpolate the Hann-windowed spectral peak in log-power space.
        const double lowerPower = goertzelPower(samples_, offset, window_,
            goertzelCoefficient(frequency - kTuningProbeHz, sampleRate_));
        const double upperPower = goertzelPower(samples_, offset, window_,
            goertzelCoefficient(frequency + kTuningProbeHz, sampleRate_));
        const double lowerLog = std::log(std::max(lowerPower, 1.0e-30));
        const double centerLog = std::log(std::max(stronger, 1.0e-30));
        const double upperLog = std::log(std::max(upperPower, 1.0e-30));
        const double curvature = lowerLog - 2.0 * centerLog + upperLog;
        goodEstimate = curvature < -0.01;
        if (goodEstimate) {
            const double errorHz = 0.5 * kTuningProbeHz
                * (lowerLog - upperLog) / curvature;
            referenceOffset = errorHz + afcCorrectionHz_;
            goodEstimate = std::abs(errorHz) <= kTuningRangeHz;
        }
    }
    if (goodEstimate) {
        if (result.tone == tuningTone_
                && std::abs(referenceOffset - previousTuningOffset_) < 10.0) {
            ++stableTuningWindows_;
        } else {
            stableTuningWindows_ = 1;
            tuningTone_ = result.tone;
        }
        previousTuningOffset_ = referenceOffset;
        if (stableTuningWindows_ >= 3) {
            smoothedTuningOffset_ = haveTuningEstimate_
                ? 0.95 * smoothedTuningOffset_ + 0.05 * referenceOffset
                : referenceOffset;
            haveTuningEstimate_ = true;
            lastTuningSample_ = nextAnalysisCenter_;
            if (result.tone == Tone::Mark) {
                markTuningOffset_ = referenceOffset;
                lastMarkSample_ = nextAnalysisCenter_;
                haveMarkEstimate_ = true;
            } else {
                spaceTuningOffset_ = referenceOffset;
                lastSpaceSample_ = nextAnalysisCenter_;
                haveSpaceEstimate_ = true;
            }
            const auto evidenceAge = static_cast<std::uint64_t>(sampleRate_);
            // A single carrier is not enough evidence to retune an FSK receiver.
            result.afcTracking = afcEnabled_ && haveMarkEstimate_ && haveSpaceEstimate_
                && nextAnalysisCenter_ - lastMarkSample_ < evidenceAge
                && nextAnalysisCenter_ - lastSpaceSample_ < evidenceAge
                && std::abs(markTuningOffset_ - spaceTuningOffset_) < 10.0;
            if (result.afcTracking) {
                lastAfcSample_ = nextAnalysisCenter_;
                haveAfcTracking_ = true;
                const double change = std::clamp(
                    (smoothedTuningOffset_ - afcCorrectionHz_) * 0.08, -0.25, 0.25);
                afcCorrectionHz_ = std::clamp(
                    afcCorrectionHz_ + change, lowerLimit, upperLimit);
                updateCoefficients();
            }
        }
    } else {
        tuningTone_ = Tone::None;
        stableTuningWindows_ = 0;
    }
    result.tuningValid = haveTuningEstimate_
        && nextAnalysisCenter_ - lastTuningSample_
            < static_cast<std::uint64_t>(sampleRate_ * 0.15);
    result.afcTracking = afcEnabled_ && result.tuningValid && haveAfcTracking_
        && nextAnalysisCenter_ - lastAfcSample_
            < static_cast<std::uint64_t>(sampleRate_ * 0.15);
    result.frequencyOffsetHz = smoothedTuningOffset_ - afcCorrectionHz_;
    result.afcCorrectionHz = afcCorrectionHz_;
    result.afcLimited = result.tuningValid && afcEnabled_
        && ((afcCorrectionHz_ <= lowerLimit + 0.01
                && result.frequencyOffsetHz < -0.5)
            || (afcCorrectionHz_ >= upperLimit - 0.01
                && result.frequencyOffsetHz > 0.5));
    return result;
}

void RttyReceiveModem::resetTuningState() {
    tuningTone_ = Tone::None;
    stableTuningWindows_ = 0;
    previousTuningOffset_ = 0.0;
    smoothedTuningOffset_ = 0.0;
    haveTuningEstimate_ = false;
    lastTuningSample_ = 0;
    lastAfcSample_ = 0;
    lastMarkSample_ = 0;
    lastSpaceSample_ = 0;
    haveMarkEstimate_ = false;
    haveSpaceEstimate_ = false;
    haveAfcTracking_ = false;
}

void RttyReceiveModem::updateCoefficients() {
    markCoefficient_ = goertzelCoefficient(markFrequency_ + afcCorrectionHz_, sampleRate_);
    spaceCoefficient_ = goertzelCoefficient(spaceFrequency_ + afcCorrectionHz_, sampleRate_);
}

void RttyReceiveModem::consumeTone(Tone tone, double centerSample) {
    if (frameState_ == FrameState::Idle) {
        if (previousTone_ == Tone::Mark && tone == Tone::Space) {
            frameState_ = FrameState::Start;
            frameStartSample_ = centerSample;
            symbolPeriodSamples_ = sampleRate_ / baudRate();
            nextSymbolCenter_ = frameStartSample_ + symbolPeriodSamples_ * 0.5;
            dataCode_ = 0;
            dataBit_ = 0;
        }
        return;
    }

    if (centerSample < nextSymbolCenter_) {
        return;
    }

    if (frameState_ == FrameState::Start) {
        if (tone == Tone::Space) {
            frameState_ = FrameState::Data;
            nextSymbolCenter_ += symbolPeriodSamples_;
        } else {
            frameState_ = FrameState::Idle;
        }
        return;
    }

    if (frameState_ == FrameState::Data) {
        if (tone == Tone::Mark) {
            dataCode_ |= static_cast<std::uint8_t>(1U << dataBit_);
        }
        ++dataBit_;
        nextSymbolCenter_ += symbolPeriodSamples_;
        if (dataBit_ == 5) {
            frameState_ = FrameState::Stop;
        }
        return;
    }

    if (frameState_ == FrameState::Stop) {
        if (tone == Tone::Mark) {
            decodeCharacter(dataCode_);
        }
        frameState_ = FrameState::Idle;
    }
}

void RttyReceiveModem::decodeCharacter(std::uint8_t code) {
    if (code == 27) {
        figuresMode_ = true;
        return;
    }
    if (code == 31) {
        figuresMode_ = false;
        return;
    }

    const char character = figuresMode_
        ? ita2::figures[code] : ita2::letters[code];
    if (character != '\0') {
        emitCharacter(character);
    }
}

void RttyReceiveModem::emitCharacter(char character) {
    if (textCallback_) {
        textCallback_(character);
    }
}

}  // namespace rtty::modems::rtty

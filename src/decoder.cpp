#include "rtty/decoder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace rtty {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinimumTonePower = 1.0e-9;
constexpr double kToneSeparationRatio = 1.12;

const std::array<char, 32> kLetters = {
    '\0', 'E', '\n', 'A', ' ', 'S', 'I', 'U',
    '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
    'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q',
    'O', 'B', 'G', '\0', 'M', 'X', 'V', '\0'
};

const std::array<char, 32> kFigures = {
    '\0', '3', '\n', '-', ' ', '\'', '8', '7',
    '\r', '$', '4', '\'', ',', '!', ':', '(',
    '5', '"', ')', '2', '#', '6', '0', '1',
    '9', '?', '&', '\0', '.', '/', ';', '\0'
};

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

RttyDecoder::RttyDecoder(double sampleRate, double baudRate,
                         double markFrequency, double shift,
                         bool reversePolarity)
    : sampleRate_(sampleRate),
      windowSize_(static_cast<std::size_t>(std::round(sampleRate * 0.012))),
      hopSize_(static_cast<std::size_t>(std::round(sampleRate * 0.005))),
      window_(windowSize_),
      markCoefficient_(goertzelCoefficient(markFrequency, sampleRate_)),
      spaceCoefficient_(goertzelCoefficient(markFrequency + shift, sampleRate_)),
      baudRate_(baudRate),
      reversePolarity_(reversePolarity) {
    for (std::size_t i = 0; i < windowSize_; ++i) {
        window_[i] = 0.5 - 0.5 * std::cos(
            2.0 * kPi * static_cast<double>(i) /
            static_cast<double>(windowSize_ - 1));
    }
    reset();
}

void RttyDecoder::process(const float* samples, std::size_t count) {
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
        const SignalStatus status = analyzeWindow(offset);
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

void RttyDecoder::reset() {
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
}

void RttyDecoder::setBaudRate(double baudRate) {
    if (baudRate > 0.0) {
        baudRate_.store(baudRate, std::memory_order_relaxed);
    }
}

bool RttyDecoder::setToneFrequencies(double markFrequency,
                                     double spaceFrequency) {
    if (!std::isfinite(markFrequency) || !std::isfinite(spaceFrequency)
            || markFrequency <= 0.0 || spaceFrequency <= markFrequency
            || spaceFrequency >= sampleRate_ / 2.0) {
        return false;
    }

    const double markCoefficient =
        goertzelCoefficient(markFrequency, sampleRate_);
    const double spaceCoefficient =
        goertzelCoefficient(spaceFrequency, sampleRate_);
    std::lock_guard<std::mutex> lock(toneMutex_);
    markCoefficient_ = markCoefficient;
    spaceCoefficient_ = spaceCoefficient;
    return true;
}

void RttyDecoder::setReversePolarity(bool reverse) {
    reversePolarity_.store(reverse, std::memory_order_relaxed);
}

double RttyDecoder::baudRate() const {
    return baudRate_.load(std::memory_order_relaxed);
}

bool RttyDecoder::reversePolarity() const {
    return reversePolarity_.load(std::memory_order_relaxed);
}

void RttyDecoder::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

void RttyDecoder::setSignalCallback(SignalCallback callback) {
    signalCallback_ = std::move(callback);
}

SignalStatus RttyDecoder::analyzeWindow(std::size_t offset) const {
    SignalStatus result;
    double markCoefficient;
    double spaceCoefficient;
    {
        std::lock_guard<std::mutex> lock(toneMutex_);
        markCoefficient = markCoefficient_;
        spaceCoefficient = spaceCoefficient_;
    }
    result.markPower = goertzelPower(
        samples_, offset, window_, markCoefficient);
    result.spacePower = goertzelPower(
        samples_, offset, window_, spaceCoefficient);

    const double stronger = std::max(result.markPower, result.spacePower);
    const double weaker = std::min(result.markPower, result.spacePower);
    result.detected = stronger > kMinimumTonePower;
    if (stronger > kMinimumTonePower
            && stronger > weaker * kToneSeparationRatio) {
        result.tone = result.markPower > result.spacePower
            ? Tone::Mark : Tone::Space;
    }
    return result;
}

void RttyDecoder::consumeTone(Tone tone, double centerSample) {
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

void RttyDecoder::decodeCharacter(std::uint8_t code) {
    if (code == 27) {
        figuresMode_ = true;
        return;
    }
    if (code == 31) {
        figuresMode_ = false;
        return;
    }

    const char character = figuresMode_ ? kFigures[code] : kLetters[code];
    if (character != '\0') {
        emitCharacter(character);
    }
}

void RttyDecoder::emitCharacter(char character) {
    if (textCallback_) {
        textCallback_(character);
    }
}

}  // namespace rtty

#include "rtty/audio_spectrum.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rtty {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr float kFloorDb = -100.0F;
}

AudioSpectrum::AudioSpectrum(double sampleRate) : sampleRate_(sampleRate) {
    if (!std::isfinite(sampleRate_) || sampleRate_ <= 0.0) {
        throw std::invalid_argument("Invalid spectrum sample rate");
    }
    for (std::size_t i = 0; i < kFftSize; ++i) {
        window_[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (kFftSize - 1));
        windowSum_ += window_[i];
    }
}

void AudioSpectrum::process(const float* samples, std::size_t count,
                            const std::function<void(const Frame&, std::size_t)>& onAnalysis) {
    if (samples == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < count; ++i) {
        samples_[nextSample_] = samples[i];
        nextSample_ = (nextSample_ + 1) % kFftSize;
        if (samplesSeen_ < kFftSize) {
            ++samplesSeen_;
            if (samplesSeen_ == kFftSize) {
                calculateFrame(onAnalysis, kFftSize, true);
                sinceFrame_ = 0;
                sinceHistory_ = 0;
            }
        } else {
            ++sinceFrame_;
            ++sinceHistory_;
            const auto historyInterval = std::max<std::size_t>(
                1, static_cast<std::size_t>(sampleRate_ / 3.0));
            const auto frameInterval = onAnalysis ? kFftSize / 8 : historyInterval;
            if (sinceFrame_ >= frameInterval || sinceHistory_ >= historyInterval) {
                const bool saveHistory = sinceHistory_ >= historyInterval;
                calculateFrame(onAnalysis, sinceFrame_, saveHistory);
                sinceFrame_ = 0;
                if (saveHistory) {
                    sinceHistory_ = 0;
                }
            }
        }
    }
}

void AudioSpectrum::reset() {
    samples_.fill(0.0F);
    nextSample_ = 0;
    samplesSeen_ = 0;
    sinceFrame_ = 0;
    sinceHistory_ = 0;
    std::lock_guard<std::mutex> lock(mutex_);
    history_.clear();
}

AudioSpectrum::History AudioSpectrum::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {history_.begin(), history_.end()};
}

void AudioSpectrum::calculateFrame(
        const std::function<void(const Frame&, std::size_t)>& onAnalysis,
        std::size_t elapsedSamples, bool saveHistory) {
    for (std::size_t i = 0; i < kFftSize; ++i) {
        fft_[i] = samples_[(nextSample_ + i) % kFftSize] * window_[i];
    }
    for (std::size_t i = 1, reversed = 0; i < kFftSize; ++i) {
        std::size_t bit = kFftSize >> 1;
        while (reversed & bit) {
            reversed ^= bit;
            bit >>= 1;
        }
        reversed ^= bit;
        if (i < reversed) {
            std::swap(fft_[i], fft_[reversed]);
        }
    }
    for (std::size_t size = 2; size <= kFftSize; size *= 2) {
        const double angle = -2.0 * kPi / static_cast<double>(size);
        const std::complex<double> step(std::cos(angle), std::sin(angle));
        for (std::size_t base = 0; base < kFftSize; base += size) {
            std::complex<double> weight(1.0, 0.0);
            for (std::size_t i = 0; i < size / 2; ++i) {
                const auto a = fft_[base + i];
                const auto b = fft_[base + i + size / 2] * weight;
                fft_[base + i] = a + b;
                fft_[base + i + size / 2] = a - b;
                weight *= step;
            }
        }
    }
    Frame frame{};
    for (std::size_t i = 0; i < kBinCount; ++i) {
        const double scale = i == 0 || i == kFftSize / 2 ? 1.0 : 2.0;
        const double magnitude = scale * std::abs(fft_[i]) / windowSum_;
        frame[i] = magnitude > 1.0e-5
            ? static_cast<float>(std::max<double>(kFloorDb, 20.0 * std::log10(magnitude)))
            : kFloorDb;
    }
    if (onAnalysis) {
        onAnalysis(frame, elapsedSamples);
    }
    if (saveHistory) {
        std::lock_guard<std::mutex> lock(mutex_);
        history_.push_front(std::move(frame));
        if (history_.size() > kHistorySize) {
            history_.pop_back();
        }
    }
}

SpectrumBandLevels spectrumBandLevels(const AudioSpectrum::Frame& frame,
                                      double sampleRate, double centerHz,
                                      double halfWidthHz) {
    if (!std::isfinite(sampleRate) || sampleRate <= 0.0
            || !std::isfinite(centerHz) || !std::isfinite(halfWidthHz)
            || centerHz <= 0.0 || centerHz >= sampleRate / 2.0
            || halfWidthHz <= 0.0) {
        throw std::invalid_argument("Invalid squelch analysis band");
    }
    const double binHz = sampleRate / AudioSpectrum::kFftSize;
    const double nyquist = sampleRate / 2.0;
    const double low = std::max(0.0, centerHz - halfWidthHz);
    const double high = std::min(nyquist, centerHz + halfWidthHz);
    const double width = high - low;
    const auto power = [&](double start, double end) {
        if (end <= start) {
            return 0.0;
        }
        double sum = 0.0;
        const auto first = static_cast<std::size_t>(
            std::max(1.0, std::ceil(start / binHz - 0.5)));
        const auto last = std::min(frame.size() - 2, static_cast<std::size_t>(
            std::floor(end / binHz + 0.5)));
        for (std::size_t i = first; i <= last; ++i) {
            const double binCenter = i * binHz;
            const double overlap = std::max(0.0, std::min(end, binCenter + binHz / 2)
                                                   - std::max(start, binCenter - binHz / 2));
            if (overlap > 0.0) {
                sum += overlap / binHz * std::pow(10.0, frame[i] / 10.0);
            }
        }
        // The one-sided Hann spectrum sums to three times the signal's RMS power.
        return sum / 3.0;
    };
    const double lowerEnd = std::max(0.0, low - 2.0 * binHz);
    const double lowerStart = std::max(0.0, lowerEnd - width);
    const double upperStart = std::min(nyquist, high + 2.0 * binHz);
    const double upperEnd = std::min(nyquist, upperStart + width);
    const double referenceWidth = lowerEnd - lowerStart + upperEnd - upperStart;
    SpectrumBandLevels result;
    result.signalRms = std::sqrt(power(low, high));
    if (referenceWidth >= binHz) {
        result.referenceRms = std::sqrt(
            (power(lowerStart, lowerEnd) + power(upperStart, upperEnd))
            * width / referenceWidth);
        result.referenceAvailable = true;
    }
    return result;
}

std::vector<float> spectrumColumns(const AudioSpectrum::Frame& frame,
                                  double sampleRate, double lowHz,
                                  double highHz, std::size_t columns) {
    if (!std::isfinite(sampleRate) || sampleRate <= 0.0
            || !std::isfinite(lowHz) || !std::isfinite(highHz)
            || lowHz < 0.0 || highHz <= lowHz || highHz > sampleRate / 2.0) {
        throw std::invalid_argument("Invalid spectrum display range");
    }
    std::vector<float> result(columns, kFloorDb);
    if (columns == 0) {
        return result;
    }
    const double binHz = sampleRate / AudioSpectrum::kFftSize;
    const double width = (highHz - lowHz) / static_cast<double>(columns);
    for (std::size_t column = 0; column < columns; ++column) {
        const double start = lowHz + column * width;
        const double end = lowHz + (column + 1) * width;
        const auto first = static_cast<std::size_t>(std::ceil(start / binHz));
        const auto last = std::min(AudioSpectrum::kBinCount - 1,
            static_cast<std::size_t>(std::floor(end / binHz)));
        if (first <= last) {
            result[column] = *std::max_element(
                frame.begin() + first, frame.begin() + last + 1);
        } else {
            const auto nearest = std::min(AudioSpectrum::kBinCount - 1,
                static_cast<std::size_t>(std::llround((start + end) / (2 * binHz))));
            result[column] = frame[nearest];
        }
    }
    return result;
}

}  // namespace rtty

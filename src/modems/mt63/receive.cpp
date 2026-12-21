#include "rtty/modems/mt63/receive.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace rtty::modems::mt63 {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kAnalysisRate = 2000.0;
constexpr std::size_t kHop = 25;

bool valid(double rate, double center) {
    return std::isfinite(rate) && rate >= 8000 && std::isfinite(center)
        && center > kBandwidth / 2 && center + kBandwidth / 2 < rate / 2;
}
}

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      activeCenter_(centerFrequency) {
    if (!valid(sampleRate, centerFrequency)) {
        throw std::invalid_argument("Invalid MT63 audio parameters");
    }
    for (std::size_t i = 0; i < kFftSize; ++i) {
        window_[i] = static_cast<float>(pulse(static_cast<double>(i)));
    }
    for (std::size_t i = 0; i < twiddle_.size(); ++i) {
        twiddle_[i] = std::polar(1.0F, static_cast<float>(-2 * kPi * i / kFftSize));
    }
    for (std::size_t c = 0; c < kCarriers; ++c) {
        const int bin = 4 * static_cast<int>(c) - 128;
        correction_[c] = std::polar(1.0F, static_cast<float>(
            -2 * kPi * bin * 200 / kFftSize));
    }
}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr) return;
    const double requested = centerFrequency_.load();
    if (requested != activeCenter_) {
        activeCenter_ = requested;
        reset();
    }
    for (std::size_t i = 0; i < count; ++i) {
        resampleSum_ += static_cast<double>(samples[i])
            * std::complex<double>(std::cos(mixerPhase_), -std::sin(mixerPhase_));
        mixerPhase_ += 2 * kPi * activeCenter_ / sampleRate_;
        if (mixerPhase_ >= 2 * kPi) mixerPhase_ -= 2 * kPi;
        ++resampleCount_;
        resamplePosition_ += kAnalysisRate;
        if (resamplePosition_ < sampleRate_) continue;
        resamplePosition_ -= sampleRate_;
        samples_[position_] = static_cast<Complex>(resampleSum_ / static_cast<double>(resampleCount_));
        resampleSum_ = {};
        resampleCount_ = 0;
        position_ = (position_ + 1) % kFftSize;
        ++sampleCount_;
        if (sampleCount_ >= kFftSize && (sampleCount_ - kFftSize) % kHop == 0) {
            analyzeWindow(((sampleCount_ - kFftSize) / kHop) % kPhases);
        }
    }
}

void ReceiveModem::reset() {
    samples_.fill({});
    candidates_ = {};
    position_ = 0;
    sampleCount_ = 0;
    mixerPhase_ = 0;
    resamplePosition_ = 0;
    resampleSum_ = {};
    resampleCount_ = 0;
    goodFrames_ = badFrames_ = 0;
    selectedPhase_ = 0;
    synchronized_.store(false);
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    if (valid(sampleRate_, centerFrequency)) centerFrequency_.store(centerFrequency);
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    callback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

void ReceiveModem::analyzeWindow(std::size_t phase) {
    for (std::size_t i = 0, reversed = 0; i < kFftSize; ++i) {
        fft_[reversed] = samples_[(position_ + i) % kFftSize] * window_[i];
        std::size_t bit = kFftSize / 2;
        while (reversed & bit) {
            reversed ^= bit;
            bit >>= 1;
        }
        reversed ^= bit;
    }
    for (std::size_t length = 2; length <= kFftSize; length *= 2) {
        const std::size_t half = length / 2;
        for (std::size_t base = 0; base < kFftSize; base += length) {
            for (std::size_t j = 0; j < half; ++j) {
                const Complex even = fft_[base + j];
                const Complex odd = fft_[base + j + half] * twiddle_[j * kFftSize / length];
                fft_[base + j] = even + odd;
                fft_[base + j + half] = even - odd;
            }
        }
    }
    Candidate& candidate = candidates_[phase];
    std::array<Complex, kCarriers> differences{};
    Complex squared{};
    for (std::size_t c = 0; c < kCarriers; ++c) {
        const std::size_t bin = (4 * c + kFftSize - 128) % kFftSize;
        const Complex current = fft_[bin];
        differences[c] = current * std::conj(candidate.previous[c]) * correction_[c];
        candidate.previous[c] = current;
        squared += differences[c] * differences[c];
    }
    float angle = 0.5F * std::arg(squared);
    while (angle - candidate.rotation > kPi / 2) angle -= static_cast<float>(kPi);
    while (angle - candidate.rotation < -kPi / 2) angle += static_cast<float>(kPi);
    if (std::abs(squared) > 1e-12F) {
        candidate.rotation += 0.1F * (angle - candidate.rotation);
        if (!synchronized_.load() && candidate.score < 0.4F) {
            // Squaring removes data polarity but leaves a pi ambiguity.
            candidate.rotation = std::remainder(candidate.rotation, static_cast<float>(kPi));
        }
    }
    const Complex rotation = std::polar(1.0F, -candidate.rotation);
    auto& soft = candidate.soft[candidate.frames % kHistory];
    for (std::size_t c = 0; c < kCarriers; ++c) {
        soft[c] = -(differences[c] * rotation).real();
    }
    if (candidate.frames >= 65) {
        std::array<float, kCarriers> values{};
        float energy = 0;
        for (std::size_t c = 0; c < kCarriers; ++c) {
            // Alternate carriers are staggered by half a symbol.
            const std::size_t d = delay(c) + c % 2;
            const std::size_t age = 64 - d;
            const float value = candidate.soft[(candidate.frames - age) % kHistory][c];
            values[63 - c] = value;
            energy += value * value;
        }
        for (std::size_t width = 1; width < kCarriers; width *= 2) {
            for (std::size_t base = 0; base < kCarriers; base += 2 * width) {
                for (std::size_t j = 0; j < width; ++j) {
                    const float a = values[base + j];
                    const float b = values[base + j + width];
                    values[base + j] = a + b;
                    values[base + j + width] = a - b;
                }
            }
        }
        std::size_t best = 0;
        for (std::size_t i = 1; i < kCarriers; ++i) {
            if (std::abs(values[i]) > std::abs(values[best])) best = i;
        }
        candidate.code = static_cast<unsigned int>(best) + (values[best] < 0 ? 64U : 0U);
        candidate.quality = energy > 1e-12F
            ? std::abs(values[best]) / (8 * std::sqrt(energy)) : 0;
        candidate.score += 0.1F * (candidate.quality - candidate.score);
    }
    ++candidate.frames;
    if (phase != kPhases - 1 || candidate.frames < 66) return;
    const auto best = std::max_element(candidates_.begin(), candidates_.end(),
        [](const Candidate& a, const Candidate& b) { return a.score < b.score; });
    const std::size_t bestPhase = static_cast<std::size_t>(best - candidates_.begin());
    // A jump across the timing wrap would repeat or skip a character.
    if (!synchronized_.load()
            || std::abs(static_cast<int>(bestPhase) - static_cast<int>(selectedPhase_)) <= 4) {
        selectedPhase_ = bestPhase;
    }
    const Candidate& selected = candidates_[selectedPhase_];
    if (selected.score > 0.46F && selected.quality > 0.38F) {
        badFrames_ = 0;
        if (++goodFrames_ >= 4) synchronized_.store(true);
        const unsigned int code = selected.code;
        if (synchronized_.load() && callback_
                && ((code >= 32 && code <= 126) || code == '\r' || code == '\n')) {
            callback_(static_cast<char>(code));
        }
    } else {
        goodFrames_ = 0;
        if (++badFrames_ >= 10) synchronized_.store(false);
    }
}

}  // namespace rtty::modems::mt63

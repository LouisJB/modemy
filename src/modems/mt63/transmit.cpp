#include "rtty/modems/mt63/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rtty::modems::mt63 {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kPreambleSymbols = 80;
constexpr std::size_t kCharacterDrainSymbols = 68;
// Keep transmitting idle carriers for the independent decoder's buffering.
constexpr std::size_t kDrainSymbols = 105;
constexpr std::size_t kMaxQueue = 65536;

std::size_t validate(double rate, double center) {
    if (!std::isfinite(rate) || rate < 8000 || !std::isfinite(center)
            || center <= kBandwidth / 2 || center + kBandwidth / 2 >= rate / 2) {
        throw std::invalid_argument("Invalid MT63 audio parameters");
    }
    return static_cast<std::size_t>(std::llround(rate / kBaudRate));
}
}

TransmitModem::TransmitModem(double sampleRate, double centerFrequency)
    : symbolSamples_(validate(sampleRate, centerFrequency)),
      pulse_(3 * symbolSamples_) {
    for (std::size_t i = 0; i < pulse_.size(); ++i) {
        pulse_[i] = static_cast<float>(
            pulse(static_cast<double>(i) * 200.0 / symbolSamples_));
    }
    for (std::size_t c = 0; c < kCarriers; ++c) {
        const double frequency = centerFrequency - 500.0 + c * 15.625;
        oscillator_[c] = std::polar(1.0, kPi * c * (c + 1) / kCarriers);
        step_[c] = std::polar(1.0, 2 * kPi * frequency / sampleRate);
        signs_[c] = 1;
    }
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    const auto value = static_cast<unsigned char>(character);
    if (!(value >= 32 && value <= 126) && value != '\r' && value != '\n') {
        error = "MT63 supports printable ASCII and line breaks only";
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (finishRequested_ || stopRequested_.load()) {
        error = "Transmission is stopping";
        return false;
    }
    if (characters_.size() >= kMaxQueue) {
        error = "Transmit queue is full";
        return false;
    }
    characters_.push_back(value);
    progress_.queueDeferredCharacter();
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    finishRequested_ = true;
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_.store(true);
    characters_.clear();
}

void TransmitModem::startSymbol() {
    std::uint8_t code = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (symbol_ >= kPreambleSymbols && !characters_.empty()) {
            code = characters_.front();
            characters_.pop_front();
            completionHistory_[symbol_ % kCharacterDrainSymbols] = true;
            lastCharacterSymbol_ = symbol_;
            hasCharacters_ = true;
        } else if (finishRequested_ && characters_.empty()
                && (!hasCharacters_ || symbol_ > lastCharacterSymbol_ + kDrainSymbols)) {
            finished_ = true;
            return;
        }
    }
    characterHistory_[symbol_ % characterHistory_.size()] = code;
    for (std::size_t c = 0; c < kCarriers; ++c) {
        const std::size_t d = delay(c);
        const auto source = symbol_ >= d
            ? characterHistory_[(symbol_ - d) % characterHistory_.size()] : 0;
        if (chip(source, c) > 0) signs_[c] = -signs_[c];
        signHistory_[symbol_ % signHistory_.size()][c] = signs_[c];
    }
}

bool TransmitModem::render(float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) return finished_;
    for (std::size_t i = 0; i < count; ++i) {
        if (stopRequested_.load()) finished_ = true;
        if (!finished_ && position_ == 0) startSymbol();
        if (finished_) {
            std::fill(samples + i, samples + count, 0.0F);
            return true;
        }
        double value = 0.0;
        for (std::size_t c = 0; c < kCarriers; ++c) {
            const std::size_t stagger = c % 2 == 0 ? 0 : symbolSamples_ / 2;
            const bool before = position_ < stagger;
            const std::size_t p = before ? position_ + symbolSamples_ - stagger
                                         : position_ - stagger;
            double envelope = 0.0;
            for (std::size_t back = 0; back < 3; ++back) {
                const std::size_t age = back + (before ? 1 : 0);
                if (symbol_ >= age) {
                    envelope += signHistory_[(symbol_ - age) % signHistory_.size()][c]
                        * pulse_[p + back * symbolSamples_];
                }
            }
            value += envelope * oscillator_[c].real();
            oscillator_[c] *= step_[c];
        }
        samples[i] = static_cast<float>(value / 72.0);
        if (++position_ == symbolSamples_) {
            position_ = 0;
            ++symbol_;
            if (symbol_ >= kCharacterDrainSymbols
                    && completionHistory_[symbol_ % kCharacterDrainSymbols]) {
                progress_.completeDeferredCharacters(1);
                completionHistory_[symbol_ % kCharacterDrainSymbols] = false;
            }
        }
    }
    return false;
}

}  // namespace rtty::modems::mt63

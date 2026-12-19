#include "rtty/modems/olivia/transmit.hpp"
#include "rtty/modems/olivia/contestia.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rtty::modems::olivia {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaxQueue = 65536;

std::size_t samplesPerSymbol(double sampleRate, double centerFrequency,
                             Parameters parameters) {
    const double halfBandwidth = 4.0 * parameters.baudRate;
    if (!validParameters(parameters) || !std::isfinite(sampleRate) || sampleRate < 8000.0
            || !std::isfinite(centerFrequency) || centerFrequency <= halfBandwidth
            || centerFrequency + halfBandwidth >= sampleRate / 2.0) {
        throw std::invalid_argument("Invalid Olivia audio parameters");
    }
    return static_cast<std::size_t>(std::llround(sampleRate / parameters.baudRate));
}
}

TransmitModem::TransmitModem(double sampleRate, double centerFrequency,
                             Parameters parameters)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency), parameters_(parameters),
      symbolSamples_(samplesPerSymbol(sampleRate, centerFrequency, parameters)),
      window_(2 * symbolSamples_) {
    for (std::size_t i = 0; i < window_.size(); ++i) {
        const double x = kPi * (static_cast<double>(i) / symbolSamples_ - 1.0);
        window_[i] = (1.0 + 1.1913785723 * std::cos(x)
            - 0.0793018558 * std::cos(2 * x)
            - 0.2171442026 * std::cos(3 * x)
            - 0.0014526076 * std::cos(4 * x)) / 4.4;
    }
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (parameters_.contestia) {
        std::uint8_t code = 0;
        if (!contestia::encodeCharacter(value, code) || value == 0) {
            error = "Character is not available in Contestia";
            return false;
        }
    } else if (!(value >= 32 && value <= 126) && value != '\r' && value != '\n') {
        error = "Olivia supports printable ASCII and line breaks only";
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
    previousTone_ = currentTone_;
    previousPhase_ = currentPhase_;
    previousActive_ = currentActive_;
    const std::size_t blockSymbols = parameters_.contestia
        ? contestia::kBlockSymbols : kBlockSymbols;
    if (toneIndex_ >= blockSymbols) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (finishRequested_ && characters_.empty()) {
            currentActive_ = false;
            tail_ = true;
            return;
        }
        std::array<std::uint8_t, 3> block{};
        blockCharacters_ = std::min(block.size(), characters_.size());
        for (std::size_t i = 0; i < blockCharacters_; ++i) {
            block[i] = characters_.front();
            characters_.pop_front();
        }
        if (parameters_.contestia) {
            const auto contestiaTones = contestia::encodeBlock(block);
            std::copy(contestiaTones.begin(), contestiaTones.end(), tones_.begin());
        } else {
            tones_ = encodeBlock(block);
        }
        toneIndex_ = 0;
    }
    currentTone_ = tones_[toneIndex_++];
    currentPhase_ += kPi / 2.0;
    if (currentPhase_ >= 2.0 * kPi) {
        currentPhase_ -= 2.0 * kPi;
    }
    currentActive_ = true;
}

double TransmitModem::pulse(unsigned int tone, std::size_t position, double phase) const {
    const double frequency = centerFrequency_
        + (static_cast<double>(tone) - 3.5) * parameters_.baudRate;
    return window_[position]
        * std::cos(2 * kPi * frequency * position / sampleRate_ + phase);
}

bool TransmitModem::render(float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) {
        return finished_;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (stopRequested_.load()) {
            finished_ = true;
        }
        if (finished_) {
            std::fill(samples + i, samples + count, 0.0F);
            return true;
        }
        if (position_ == 0) {
            startSymbol();
        }
        double value = 0.0;
        if (currentActive_) {
            value += pulse(currentTone_, position_, currentPhase_);
        }
        if (previousActive_) {
            value += pulse(previousTone_, position_ + symbolSamples_, previousPhase_);
        }
        samples[i] = static_cast<float>(value);
        if (++position_ == symbolSamples_) {
            position_ = 0;
            if (completedBlockCharacters_ != 0) {
                progress_.completeDeferredCharacters(completedBlockCharacters_);
                completedBlockCharacters_ = 0;
            }
            if (tail_) {
                finished_ = true;
            } else if (toneIndex_ == (parameters_.contestia
                                          ? contestia::kBlockSymbols : kBlockSymbols)) {
                completedBlockCharacters_ = blockCharacters_;
            }
        }
    }
    return finished_;
}

}  // namespace rtty::modems::olivia

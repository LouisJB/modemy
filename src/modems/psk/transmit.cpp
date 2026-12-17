#include "rtty/modems/psk/transmit.hpp"

#include "rtty/modems/psk/wire.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rtty::modems::psk {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaximumQueuedBits = 65536;

}  // namespace

TransmitModem::TransmitModem(
        double sampleRate, double centerFrequency, double baudRate)
    : sampleRate_(sampleRate), baudRate_(baudRate),
      centerFrequency_(centerFrequency) {
    bits_.insert(bits_.end(), kPreambleBits, 0);
    progress_.appendUnits(kPreambleBits);
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    std::string_view code;
    if (!varicode(character, code)) {
        error = "Character is not available in PSK31 varicode";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        error = "Transmission is stopping";
        return false;
    }
    if (bits_.size() + code.size() + 2 > kMaximumQueuedBits) {
        error = "Transmit queue is full";
        return false;
    }
    encodeCode(code);
    bits_.push_back(0);
    bits_.push_back(0);
    progress_.appendUnits(code.size() + 2);
    progress_.appendCharacter();
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        return;
    }
    finishRequested_ = true;
    tailBitsRemaining_ = kTailBits;
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_ = true;
    finishRequested_ = false;
    progress_.cancelPending();
    bits_.clear();
    tailBitsRemaining_ = 2;
}

bool TransmitModem::render(float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) {
        return finished_;
    }

    std::size_t offset = 0;
    while (offset < count) {
        if (finished_) {
            std::fill(samples + offset, samples + count, 0.0F);
            return true;
        }
        if (symbolSamplesRemaining_ == 0 && !startNextSymbol()) {
            std::fill(samples + offset, samples + count, 0.0F);
            return true;
        }

        const std::size_t generated = std::min(
            count - offset, symbolSamplesRemaining_);
        const double phaseStep = 2.0 * kPi * centerFrequency_ / sampleRate_;
        for (std::size_t i = 0; i < generated; ++i) {
            const double progress = static_cast<double>(
                symbolSamplePosition_ + 1) / symbolSamplesTotal_;
            const double transition =
                0.5 - 0.5 * std::cos(kPi * progress);
            const double level = symbolStartLevel_
                + (symbolTargetLevel_ - symbolStartLevel_) * transition;
            samples[offset + i] = static_cast<float>(
                level * std::cos(phase_));
            phase_ += phaseStep;
            if (phase_ >= 2.0 * kPi) {
                phase_ -= 2.0 * kPi;
            }
            ++symbolSamplePosition_;
        }
        offset += generated;
        symbolSamplesRemaining_ -= generated;
        if (symbolSamplesRemaining_ == 0) {
            previousLevel_ = symbolTargetLevel_;
            progress_.completeUnit();
        }
    }
    return finished_;
}

void TransmitModem::encodeCode(std::string_view code) {
    for (const char bit : code) {
        bits_.push_back(static_cast<unsigned char>(bit == '1'));
    }
}

std::size_t TransmitModem::samplesForSymbol() {
    const auto before = static_cast<std::uint64_t>(
        std::llround(static_cast<double>(totalSymbols_) * sampleRate_
                     / baudRate_));
    ++totalSymbols_;
    const auto after = static_cast<std::uint64_t>(
        std::llround(static_cast<double>(totalSymbols_) * sampleRate_
                     / baudRate_));
    return static_cast<std::size_t>(after - before);
}

bool TransmitModem::startNextSymbol() {
    unsigned int bit = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopRequested_ || finishRequested_) {
            if (bits_.empty()) {
                if (tailBitsRemaining_ == 0) {
                    finished_ = true;
                    return false;
                }
                --tailBitsRemaining_;
                bit = 1;
                progress_.appendUnits(1);
            } else {
                bit = bits_.front();
                bits_.pop_front();
            }
        } else if (!bits_.empty()) {
            bit = bits_.front();
            bits_.pop_front();
        } else {
            bit = 0;
            progress_.appendUnits(1);
        }
    }

    symbolStartLevel_ = previousLevel_;
    symbolTargetLevel_ = bit == 0 ? -previousLevel_ : previousLevel_;
    symbolSamplesTotal_ = samplesForSymbol();
    symbolSamplesRemaining_ = symbolSamplesTotal_;
    symbolSamplePosition_ = 0;
    return true;
}

}  // namespace rtty::modems::psk

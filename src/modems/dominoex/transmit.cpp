#include "rtty/modems/dominoex/transmit.hpp"

#include "rtty/modems/dominoex/wire.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rtty::modems::dominoex {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaximumQueuedTones = 65536;
constexpr std::size_t kFinishSequenceTones = 19;
constexpr std::string_view kSecondaryNullCode = "6F9";

}  // namespace

TransmitModem::TransmitModem(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency) {
    encodeCode(kSecondaryNullCode);
    std::string_view code;
    varicode('\r', code);
    encodeCode(code);
    varicode('\x02', code);
    encodeCode(code);
    varicode('\r', code);
    encodeCode(code);
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    std::string_view code;
    if (!varicode(character, code)
            || (static_cast<unsigned char>(character) < 32
                && character != '\r' && character != '\n'
                && character != '\b')) {
        error = "Character is not available in DominoEX varicode";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        error = "Transmission is stopping";
        return false;
    }
    if (tones_.size() + code.size() + kFinishSequenceTones
            > kMaximumQueuedTones) {
        error = "Transmit queue is full";
        return false;
    }
    encodeCode(code);
    progress_.appendCharacter();
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        return;
    }
    finishRequested_ = true;
    std::string_view code;
    varicode('\r', code);
    encodeCode(code);
    varicode('\x04', code);
    encodeCode(code);
    varicode('\r', code);
    encodeCode(code);
    for (unsigned int i = 0; i < 4; ++i) {
        encodeCode(kSecondaryNullCode);
    }
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_ = true;
    finishRequested_ = false;
    progress_.cancelPending();
    tones_.clear();
    tailSymbolsRemaining_ = 1;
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

        if (symbolSamplesRemaining_ == 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopRequested_) {
                if (tailSymbolsRemaining_ == 0) {
                    finished_ = true;
                    continue;
                }
                --tailSymbolsRemaining_;
                symbolSamplesRemaining_ = samplesForSymbol();
            } else if (!tones_.empty()) {
                currentTone_ = tones_.front();
                tones_.pop_front();
                symbolSamplesRemaining_ = samplesForSymbol();
            } else if (finishRequested_) {
                finished_ = true;
                continue;
            } else {
                encodeIdle();
                currentTone_ = tones_.front();
                tones_.pop_front();
                symbolSamplesRemaining_ = samplesForSymbol();
            }
        }

        const std::size_t generated = std::min(
            count - offset, symbolSamplesRemaining_);
        renderTone(samples + offset, generated, currentTone_);
        offset += generated;
        symbolSamplesRemaining_ -= generated;
        if (symbolSamplesRemaining_ == 0) {
            progress_.completeUnit();
        }
    }
    return finished_;
}

void TransmitModem::encodeCode(std::string_view symbols) {
    for (const char symbol : symbols) {
        const unsigned int value = symbolValue(symbol);
        previousTone_ = toneFromSymbol(previousTone_, value);
        tones_.push_back(previousTone_);
        progress_.appendUnits(1);
    }
}

void TransmitModem::encodeIdle() {
    encodeCode(kSecondaryNullCode);
}

std::size_t TransmitModem::samplesForSymbol() {
    const auto before = static_cast<std::uint64_t>(
        std::llround(static_cast<double>(totalSymbols_) * sampleRate_
                     / kBaudRate));
    ++totalSymbols_;
    const auto after = static_cast<std::uint64_t>(
        std::llround(static_cast<double>(totalSymbols_) * sampleRate_
                     / kBaudRate));
    return static_cast<std::size_t>(after - before);
}

void TransmitModem::renderTone(float* samples, std::size_t count,
                               unsigned int tone) {
    const double frequency = centerFrequency_
        + (static_cast<double>(tone) - 8.5) * kToneSpacing;
    const double phaseStep = 2.0 * kPi * frequency / sampleRate_;
    for (std::size_t i = 0; i < count; ++i) {
        samples[i] = static_cast<float>(std::cos(phase_));
        phase_ += phaseStep;
        if (phase_ >= 2.0 * kPi) {
            phase_ = std::fmod(phase_, 2.0 * kPi);
        } else if (phase_ < 0.0) {
            phase_ = std::fmod(phase_, 2.0 * kPi) + 2.0 * kPi;
        }
    }
}

}  // namespace rtty::modems::dominoex

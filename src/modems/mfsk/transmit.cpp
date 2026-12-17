#include "rtty/modems/mfsk/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rtty::modems::mfsk {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaximumQueuedTones = 65536;

}  // namespace

TransmitModem::TransmitModem(double sampleRate, double centerFrequency,
                             Parameters parameters)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      parameters_(parameters) {
    tones_.insert(tones_.end(), kPreambleSymbols, 0);
    progress_.appendUnits(kPreambleSymbols);
    encodeCode(kCarriageReturnCode);
    encodeCode(kStartTextCode);
    encodeCode(kCarriageReturnCode);
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    std::string_view code;
    if (!varicode(character, code)) {
        error = "Character is not available in MFSK varicode";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        error = "Transmission is stopping";
        return false;
    }
    if (tones_.size() + (code.size() + 1) * 2 > kMaximumQueuedTones) {
        error = "Transmit queue is full";
        return false;
    }
    encodeCode(code);
    // Interleaving and convolutional memory spread a bit across later tones.
    progress_.appendCharacter((pendingBitCount_ != 0 ? 1 : 0)
                              + 3 * kInterleaverDepth + 3);
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        return;
    }
    finishRequested_ = true;
    encodeCode(kCarriageReturnCode);
    encodeCode(kEndTextCode);
    encodeCode(kCarriageReturnCode);
    encodeBit(1);
    for (unsigned int i = 0; i < 107; ++i) {
        encodeBit(0);
    }
    if (pendingBitCount_ != 0) {
        while (pendingBitCount_ != 0) {
            encodeBit(0);
        }
    }
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_ = true;
    finishRequested_ = false;
    progress_.cancelPending();
    tones_.clear();
    tailSymbolsRemaining_ = 2;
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
                currentTone_ = 0;
                --tailSymbolsRemaining_;
                symbolSamplesRemaining_ = samplesForSymbol();
                progress_.appendUnits(1);
            } else if (!tones_.empty()) {
                currentTone_ = tones_.front();
                tones_.pop_front();
                symbolSamplesRemaining_ = samplesForSymbol();
            } else if (finishRequested_) {
                if (tailSymbolsRemaining_ == 0) {
                    tailSymbolsRemaining_ = 4;
                } else {
                    --tailSymbolsRemaining_;
                    if (tailSymbolsRemaining_ == 0) {
                        finished_ = true;
                        continue;
                    }
                }
                currentTone_ = 0;
                symbolSamplesRemaining_ = samplesForSymbol();
                progress_.appendUnits(1);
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

void TransmitModem::encodeBit(unsigned int bit) {
    const auto coded = convolutionalBits(encoderState_, bit);
    for (const unsigned int codedBit : coded) {
        pendingBits_ = ((pendingBits_ << 1) | codedBit) & 0x0fU;
        ++pendingBitCount_;
        if (pendingBitCount_ == 4) {
            const unsigned int interleaved = interleaver_.process(pendingBits_);
            tones_.push_back(mfskToneFromSymbol(interleaved));
            progress_.appendUnits(1);
            pendingBits_ = 0;
            pendingBitCount_ = 0;
        }
    }
}

void TransmitModem::encodeCode(std::string_view code) {
    for (const char bit : code) {
        encodeBit(static_cast<unsigned int>(bit == '1'));
    }
}

void TransmitModem::encodeIdle() {
    encodeCode(kNullCode);
    encodeBit(1);
    for (unsigned int i = 0; i < 32; ++i) {
        encodeBit(0);
    }
}

void TransmitModem::renderTone(float* samples, std::size_t count,
                               unsigned int tone) {
    const double lowestTone = centerFrequency_
        - 7.5 * parameters_.toneSpacing;
    const double frequency = lowestTone
        + static_cast<double>(tone) * parameters_.toneSpacing;
    const double phaseStep = 2.0 * kPi * frequency / sampleRate_;
    for (std::size_t i = 0; i < count; ++i) {
        samples[i] = static_cast<float>(std::sin(phase_));
        phase_ += phaseStep;
        if (phase_ >= 2.0 * kPi) {
            phase_ = std::fmod(phase_, 2.0 * kPi);
        }
    }
}

std::size_t TransmitModem::samplesForSymbol() {
    const auto before = static_cast<std::uint64_t>(
        std::llround(totalSymbols_ * sampleRate_ / parameters_.baudRate));
    totalSymbols_ += 1.0;
    const auto after = static_cast<std::uint64_t>(
        std::llround(totalSymbols_ * sampleRate_ / parameters_.baudRate));
    return static_cast<std::size_t>(after - before);
}

}  // namespace rtty::modems::mfsk

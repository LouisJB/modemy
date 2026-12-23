#include "rtty/modems/thor/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rtty::modems::thor {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaximumQueuedTones = 65536;
constexpr std::string_view kStartTextCode = "11101101000";
constexpr std::string_view kEndTextCode = "11101110000";
constexpr std::string_view kNullCode = "11101011100";
}

TransmitModem::TransmitModem(double sampleRate, double centerFrequency,
                             Parameters parameters)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      parameters_(parameters) {
    // The 16-symbol, two-tone-step preamble is THOR's acquisition sequence.
    for (unsigned int i = 0; i < 16; ++i) appendSymbol(0);
    encodeCode(kNullCode);
    std::string_view code;
    mfsk::varicode('\r', code);
    encodeCode(code);
    encodeCode(kStartTextCode);
    encodeCode(code);
}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    std::string_view code;
    if (!mfsk::varicode(character, code)) {
        error = "Character is not available in THOR primary varicode";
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
    progress_.appendCharacter((pendingBitCount_ != 0 ? 1 : 0)
                              + 3 * mfsk::kInterleaverDepth + 3);
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) return;
    finishRequested_ = true;
    std::string_view code;
    mfsk::varicode('\r', code);
    encodeCode(code);
    encodeCode(kEndTextCode);
    encodeCode(code);
    for (unsigned int i = 0; i < 4; ++i) encodeCode(kNullCode);
    encodeBit(1);
    for (unsigned int i = 0; i < 107; ++i) encodeBit(0);
    while (pendingBitCount_ != 0) encodeBit(0);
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
    if (samples == nullptr || count == 0) return finished_;
    std::size_t offset = 0;
    while (offset < count) {
        if (finished_) {
            std::fill(samples + offset, samples + count, 0.0F);
            return true;
        }
        if (symbolSamplesRemaining_ == 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopRequested_) {
                if (tailSymbolsRemaining_ == 0) { finished_ = true; continue; }
                currentTone_ = 0;
                --tailSymbolsRemaining_;
                symbolSamplesRemaining_ = samplesForSymbol();
                progress_.appendUnits(1);
            } else if (!tones_.empty()) {
                currentTone_ = tones_.front();
                tones_.pop_front();
                symbolSamplesRemaining_ = samplesForSymbol();
            } else if (finishRequested_) {
                finished_ = true;
                continue;
            } else {
                encodeCode(kNullCode);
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
        if (symbolSamplesRemaining_ == 0) progress_.completeUnit();
    }
    return finished_;
}

void TransmitModem::encodeBit(unsigned int bit) {
    const auto coded = mfsk::convolutionalBits(encoderState_, bit);
    for (const unsigned int value : coded) {
        pendingBits_ = ((pendingBits_ << 1) | value) & 0x0fU;
        if (++pendingBitCount_ == 4) {
            appendSymbol(interleaver_.process(pendingBits_));
            pendingBits_ = pendingBitCount_ = 0;
        }
    }
}

void TransmitModem::encodeCode(std::string_view code) {
    for (const char bit : code) encodeBit(static_cast<unsigned int>(bit == '1'));
}

void TransmitModem::appendSymbol(unsigned int symbol) {
    previousTone_ = toneFromSymbol(previousTone_, symbol);
    tones_.push_back(previousTone_);
    progress_.appendUnits(1);
}

std::size_t TransmitModem::samplesForSymbol() {
    const auto before = static_cast<std::uint64_t>(
        std::llround(totalSymbols_ * sampleRate_ / parameters_.baudRate));
    totalSymbols_ += 1.0;
    const auto after = static_cast<std::uint64_t>(
        std::llround(totalSymbols_ * sampleRate_ / parameters_.baudRate));
    return static_cast<std::size_t>(after - before);
}

void TransmitModem::renderTone(float* samples, std::size_t count,
                               unsigned int tone) {
    const double frequency = centerFrequency_
        + (static_cast<double>(tone) - 8.5) * parameters_.toneSpacing;
    const double step = 2.0 * kPi * frequency / sampleRate_;
    for (std::size_t i = 0; i < count; ++i) {
        samples[i] = static_cast<float>(std::cos(phase_));
        phase_ += step;
        phase_ = std::fmod(phase_, 2.0 * kPi);
    }
}
}  // namespace rtty::modems::thor

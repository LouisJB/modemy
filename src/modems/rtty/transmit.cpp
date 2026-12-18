#include "rtty/modems/rtty/transmit.hpp"

#include "rtty/modems/rtty/ita2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

namespace rtty::modems::rtty {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kAmplitude = 1.0;
constexpr std::size_t kMaximumQueuedSymbols = 262144;

}  // namespace

RttyTransmitModem::RttyTransmitModem(double sampleRate, double baudRate,
                                     double centerFrequency, double shift,
                                     bool reversePolarity)
    : sampleRate_(sampleRate),
      baudRate_(baudRate),
      lowerFrequency_(centerFrequency - shift / 2.0),
      upperFrequency_(centerFrequency + shift / 2.0),
      reversePolarity_(reversePolarity),
      preambleSamplesRemaining_(static_cast<std::size_t>(
          std::round(sampleRate * 0.25))) {}

bool RttyTransmitModem::findCode(const std::array<char, 32>& table,
                                 char character, std::uint8_t& code) {
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (table[i] == character && table[i] != '\0') {
            code = static_cast<std::uint8_t>(i);
            return true;
        }
    }
    return false;
}

bool RttyTransmitModem::enqueueCharacter(char character, std::string& error) {
    const unsigned char input = static_cast<unsigned char>(character);
    if (input > 127) {
        error = "Only ASCII characters can be sent in ITA2";
        return false;
    }
    if (input >= 'a' && input <= 'z') {
        character = static_cast<char>(std::toupper(input));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_) {
        error = "Transmission is stopping";
        return false;
    }
    if (finishRequested_) {
        error = "Transmission is finishing";
        return false;
    }

    std::uint8_t code = 0;
    bool targetFigures = figuresMode_;
    const auto& currentTable =
        figuresMode_ ? ita2::figures : ita2::letters;
    if (!findCode(currentTable, character, code)) {
        const auto& otherTable =
            figuresMode_ ? ita2::letters : ita2::figures;
        if (!findCode(otherTable, character, code)) {
            error = "Character is not available in ITA2";
            return false;
        }
        targetFigures = !figuresMode_;
    }

    const std::size_t framesToQueue = targetFigures == figuresMode_ ? 1 : 2;
    if (symbols_.size() + framesToQueue * 7 > kMaximumQueuedSymbols) {
        error = "Transmit queue is full";
        return false;
    }
    if (targetFigures != figuresMode_) {
        enqueueFrame(targetFigures ? 27 : 31);
        figuresMode_ = targetFigures;
    }
    enqueueFrame(code);
    progress_.appendCharacter();
    return true;
}

void RttyTransmitModem::enqueueFrame(std::uint8_t code) {
    symbols_.push_back({false, 2});
    for (unsigned int bit = 0; bit < 5; ++bit) {
        symbols_.push_back({((code >> bit) & 1U) != 0, 2});
    }
    symbols_.push_back({true, 3});
    progress_.appendUnits(7);
}

void RttyTransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_ = true;
    finishRequested_ = false;
    progress_.cancelPending();
    symbols_.clear();
}

void RttyTransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopRequested_) {
        finishRequested_ = true;
    }
}

std::size_t RttyTransmitModem::samplesForHalfBits(unsigned int halfBits) {
    const double samplesPerHalfBit = sampleRate_ / (2.0 * baudRate_);
    const auto before = static_cast<std::uint64_t>(
        std::llround(totalHalfBits_ * samplesPerHalfBit));
    totalHalfBits_ += halfBits;
    const auto after = static_cast<std::uint64_t>(
        std::llround(totalHalfBits_ * samplesPerHalfBit));
    return static_cast<std::size_t>(after - before);
}

void RttyTransmitModem::renderTone(float* samples, std::size_t count,
                                   bool mark) {
    const bool useLowerFrequency = mark != reversePolarity_;
    const double frequency =
        useLowerFrequency ? lowerFrequency_ : upperFrequency_;
    const double phaseStep = 2.0 * kPi * frequency / sampleRate_;
    for (std::size_t i = 0; i < count; ++i) {
        samples[i] = static_cast<float>(kAmplitude * std::sin(phase_));
        phase_ += phaseStep;
        if (phase_ >= 2.0 * kPi) {
            phase_ -= 2.0 * kPi;
        }
    }
}

bool RttyTransmitModem::render(float* samples, std::size_t count) {
    if (samples == nullptr || count == 0 || finished_) {
        return finished_;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopRequested_ && !stopTailStarted_) {
            symbols_.clear();
            preambleSamplesRemaining_ = 0;
            symbolSamplesRemaining_ = 0;
            stopTailSamplesRemaining_ = static_cast<std::size_t>(
                std::round(2.0 * sampleRate_ / baudRate_));
            stopTailStarted_ = true;
        }
    }

    std::size_t offset = 0;
    while (offset < count) {
        if (preambleSamplesRemaining_ > 0) {
            const std::size_t generated = std::min(
                count - offset, preambleSamplesRemaining_);
            renderTone(samples + offset, generated, true);
            offset += generated;
            preambleSamplesRemaining_ -= generated;
            continue;
        }

        if (stopTailStarted_) {
            if (stopTailSamplesRemaining_ == 0) {
                std::fill(samples + offset, samples + count, 0.0F);
                finished_ = true;
                return true;
            }
            const std::size_t generated = std::min(
                count - offset, stopTailSamplesRemaining_);
            renderTone(samples + offset, generated, true);
            offset += generated;
            stopTailSamplesRemaining_ -= generated;
            continue;
        }

        if (symbolSamplesRemaining_ == 0) {
            Symbol symbol{};
            bool countsProgress = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (idleMarkPending_) {
                    symbol = {true, 13};
                    idleMarkPending_ = false;
                } else if (!symbols_.empty()) {
                    symbol = symbols_.front();
                    symbols_.pop_front();
                    countsProgress = true;
                } else if (finishRequested_) {
                    stopTailSamplesRemaining_ = static_cast<std::size_t>(
                        std::round(2.0 * sampleRate_ / baudRate_));
                    stopTailStarted_ = true;
                } else {
                    // Idle is an ITA2 letters shift: start bit, five mark bits, stop.
                    symbol = {false, 2};
                    idleMarkPending_ = true;
                    figuresMode_ = false;
                }
            }
            if (stopTailStarted_) {
                continue;
            }
            currentSymbolMark_ = symbol.mark;
            currentSymbolCounts_ = countsProgress;
            symbolSamplesRemaining_ = samplesForHalfBits(symbol.halfBits);
        }

        const std::size_t generated =
            std::min(count - offset, symbolSamplesRemaining_);
        renderTone(samples + offset, generated, currentSymbolMark_);
        offset += generated;
        symbolSamplesRemaining_ -= generated;
        if (symbolSamplesRemaining_ == 0 && currentSymbolCounts_) {
            progress_.completeUnit();
        }
    }
    return false;
}

}  // namespace rtty::modems::rtty

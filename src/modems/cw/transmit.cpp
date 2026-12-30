#include "rtty/modems/cw/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace rtty::modems::cw {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kMaxElements = 262144;

double checkedSampleRate(double sampleRate, double frequency, double wordsPerMinute) {
    if (!std::isfinite(sampleRate) || !std::isfinite(frequency)
            || !std::isfinite(wordsPerMinute) || sampleRate < 1000.0
            || frequency <= 0.0 || frequency >= sampleRate / 2.0
            || wordsPerMinute < 5.0 || wordsPerMinute > 60.0) {
        throw std::invalid_argument("Invalid CW sample rate, frequency or WPM");
    }
    return sampleRate;
}

std::string_view codeFor(char character) {
    constexpr std::string_view letters[] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..",
        ".---", "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.",
        "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.."
    };
    constexpr std::string_view digits[] = {
        "-----", ".----", "..---", "...--", "....-", ".....",
        "-....", "--...", "---..", "----."
    };
    if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
    if (character >= 'A' && character <= 'Z') return letters[character - 'A'];
    if (character >= '0' && character <= '9') return digits[character - '0'];
    switch (character) {
    case '.': return ".-.-.-";
    case ',': return "--..--";
    case '?': return "..--..";
    case '/': return "-..-.";
    case '=': return "-...-";
    case '+': return ".-.-.";
    case '-': return "-....-";
    case '@': return ".--.-.";
    case '(': return "-.--.";
    case ')': return "-.--.-";
    case ':': return "---...";
    case ';': return "-.-.-.";
    case '\'': return ".----.";
    case '"': return ".-..-.";
    case '!': return "-.-.--";
    default: return {};
    }
}
}

TransmitModem::TransmitModem(double sampleRate, double frequency, double wordsPerMinute)
    : sampleRate_(checkedSampleRate(sampleRate, frequency, wordsPerMinute)),
      frequency_(frequency), samplesPerUnit_(sampleRate_ * 1.2 / wordsPerMinute),
      rampSamples_(static_cast<std::size_t>(std::max(1.0, std::round(sampleRate_ * 0.005)))) {}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    const bool space = character == ' ' || character == '\r' || character == '\n';
    const auto code = space ? std::string_view{} : codeFor(character);
    if (!space && code.empty()) {
        error = "Character is not available in CW";
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopRequested_ || finishRequested_) {
        error = stopRequested_ ? "Transmission is stopping" : "Transmission is finishing";
        return false;
    }
    const std::size_t count = space ? 1 : code.size() * 2;
    if (queue_.size() + count > kMaxElements) {
        error = "Transmit queue is full";
        return false;
    }
    if (space) {
        queue_.push_back({false, previousSpace_ ? 0U : 4U});
        previousSpace_ = true;
    } else {
        for (std::size_t i = 0; i < code.size(); ++i) {
            queue_.push_back({true, code[i] == '.' ? 1U : 3U});
            queue_.push_back({false, i + 1 == code.size() ? 3U : 1U});
        }
        previousSpace_ = false;
    }
    progress_.appendUnits(count);
    progress_.appendCharacter();
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopRequested_) finishRequested_ = true;
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopRequested_ = true;
    queue_.clear();
    progress_.cancelPending();
}

bool TransmitModem::render(float* samples, std::size_t count) {
    if (samples == nullptr || count == 0 || finished_) return finished_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopRequested_ && !stopping_) {
            stopping_ = true;
            stopRemaining_ = rampSamples_;
            stopEnvelope_ = envelope_;
        }
    }
    const double phaseStep = 2.0 * kPi * frequency_ / sampleRate_;
    for (std::size_t i = 0; i < count; ++i) {
        if (stopping_) {
            if (stopRemaining_ == 0) {
                std::fill(samples + i, samples + count, 0.0F);
                finished_ = true;
                return true;
            }
            const double fraction = static_cast<double>(stopRemaining_) / rampSamples_;
            envelope_ = stopEnvelope_ * 0.5 * (1.0 - std::cos(kPi * fraction));
            --stopRemaining_;
        } else {
            while (remaining_ == 0) {
                Element element{};
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (queue_.empty()) {
                        if (finishRequested_) finished_ = true;
                        break;
                    }
                    element = queue_.front();
                    queue_.pop_front();
                }
                const auto before = static_cast<std::uint64_t>(
                    std::llround(totalUnits_ * samplesPerUnit_));
                totalUnits_ += element.units;
                const auto after = static_cast<std::uint64_t>(
                    std::llround(totalUnits_ * samplesPerUnit_));
                remaining_ = static_cast<std::size_t>(after - before);
                elementLength_ = remaining_;
                tone_ = element.tone;
                if (remaining_ == 0) progress_.completeUnit();
            }
            if (finished_) {
                std::fill(samples + i, samples + count, 0.0F);
                return true;
            }
            if (remaining_ == 0) {
                envelope_ = 0.0;
            } else {
                if (tone_) {
                    const auto edge = std::min(elementLength_ - remaining_, remaining_ - 1);
                    const double fraction = std::min(1.0, static_cast<double>(edge) / rampSamples_);
                    envelope_ = 0.5 * (1.0 - std::cos(kPi * fraction));
                } else {
                    envelope_ = 0.0;
                }
                if (--remaining_ == 0) progress_.completeUnit();
            }
        }
        samples[i] = static_cast<float>(envelope_ * std::sin(phase_));
        phase_ += phaseStep;
        if (phase_ >= 2.0 * kPi) phase_ -= 2.0 * kPi;
    }
    return false;
}

}  // namespace rtty::modems::cw

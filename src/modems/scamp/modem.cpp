#include "rtty/modems/scamp/modem.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rtty::modems::scamp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kMask = 0x3fffffffU;

unsigned int weight(std::uint32_t value) {
    unsigned int result = 0;
    while (value != 0) {
        value &= value - 1;
        ++result;
    }
    return result;
}

std::size_t symbolIndex(unsigned char character) {
    if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
    if (character == '\n') character = '\r';
    return kAlphabet.find(static_cast<char>(character));
}
}

TransmitModem::TransmitModem(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency) {}

bool TransmitModem::enqueueCharacter(char character, std::string& error) {
    const auto value = static_cast<unsigned char>(character);
    if (value == 0 || value > 127) {
        error = "SCAMPFSK supports non-NUL ASCII characters only";
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (finish_ || stop_) {
        error = "Transmission is stopping";
        return false;
    }
    if (characters_.size() >= 65536) {
        error = "Transmit queue is full";
        return false;
    }
    characters_.push_back(value == '\n' && previousQueuedCarriageReturn_ ? 0 : value);
    previousQueuedCarriageReturn_ = value == '\r';
    ++queued_;
    return true;
}

void TransmitModem::finishAfterQueue() {
    std::lock_guard<std::mutex> lock(mutex_);
    finish_ = true;
}

void TransmitModem::requestStop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
    characters_.clear();
}

bool TransmitModem::nextFrame() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return false;
    if (startup_ < 3) {
        frame_ = startup_ == 0 ? kSolid : startup_ == 1 ? kInit : kSync;
        ++startup_;
        frameCharacters_ = 0;
    } else if (!characters_.empty()) {
        const auto first = symbolIndex(characters_[0]);
        std::uint16_t code = 0;
        unsigned int count = 1;
        if (characters_[0] == 0) {
            code = 0;
        } else if (first == std::string_view::npos) {
            code = 0xf00U | characters_[0];
        } else {
            code = static_cast<std::uint16_t>(first);
            if (characters_.size() >= 2) {
                const auto second = symbolIndex(characters_[1]);
                if (characters_[0] == '\r' && characters_[1] == 0) {
                    count = 2;
                } else if (second != std::string_view::npos && second != 0) {
                    code |= static_cast<std::uint16_t>(second << 6);
                    count = 2;
                }
            }
        }
        if (code != 0 && code == lastCode_ && (code & 0xf00U) != 0xf00U) {
            frame_ = encode(0);
            frameCharacters_ = 0;
            lastCode_ = 0;
        } else {
            frame_ = encode(code);
            frameCharacters_ = count;
            lastCode_ = code;
            for (unsigned int i = 0; i < count; ++i) characters_.pop_front();
        }
    } else if (finish_) {
        if (endSent_) return false;
        frame_ = encode(kEnd);
        frameCharacters_ = 0;
        endSent_ = true;
    } else {
        frame_ = encode(0);
        frameCharacters_ = 0;
        lastCode_ = 0;
    }
    frameBit_ = 0;
    return true;
}

bool TransmitModem::render(float* samples, std::size_t count) {
    if (!samples || count == 0) return finished_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) {
            std::fill(samples, samples + count, 0.0F);
            finished_ = true;
            return true;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (symbolRemaining_ == 0) {
            if (frameBit_ == 30) {
                if (!nextFrame()) finished_ = true;
            }
            if (finished_) {
                std::fill(samples + i, samples + count, 0.0F);
                return true;
            }
            const auto before = std::llround(symbols_ * sampleRate_ / kBaudRate);
            ++symbols_;
            const auto after = std::llround(symbols_ * sampleRate_ / kBaudRate);
            symbolRemaining_ = static_cast<std::size_t>(after - before);
            ++frameBit_;
        }
        const bool high = ((frame_ >> (30 - frameBit_)) & 1U) != 0;
        samples[i] = static_cast<float>(std::cos(phase_));
        phase_ += 2.0 * kPi * (centerFrequency_ + (high ? kShift / 2 : -kShift / 2))
            / sampleRate_;
        if (phase_ >= 2.0 * kPi) phase_ -= 2.0 * kPi;
        --symbolRemaining_;
        if (symbolRemaining_ == 0 && frameBit_ == 30) {
            completed_ += frameCharacters_;
            frameCharacters_ = 0;
        }
    }
    return finished_;
}

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      activeCenterFrequency_(centerFrequency),
      history_(static_cast<std::size_t>(std::lround(sampleRate / kBaudRate))) {}

void ReceiveModem::reset() {
    std::fill(history_.begin(), history_.end(), std::array<std::complex<double>, 2>{});
    sums_ = {};
    candidates_ = {};
    phases_[0] = phases_[1] = 0.0;
    position_ = 0;
    samples_ = 0;
    ticks_ = 0;
    lowSignalTicks_ = 0;
    phase_ = 0;
    frameBits_ = 0;
    frame_ = 0;
    lastCode_ = 0xffff;
    synchronized_ = false;
    inverted_ = false;
    skipFirstSample_ = false;
    haveTickBit_ = false;
    timingError_ = 0;
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    if (!std::isfinite(centerFrequency) || centerFrequency <= kShift / 2
            || centerFrequency + kShift / 2 >= sampleRate_ / 2) return;
    std::lock_guard<std::mutex> lock(tuningMutex_);
    centerFrequency_ = centerFrequency;
    retuned_ = true;
}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (!samples || count == 0) return;
    {
        std::lock_guard<std::mutex> lock(tuningMutex_);
        if (retuned_) {
            activeCenterFrequency_ = centerFrequency_;
            reset();
            retuned_ = false;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t tone = 0; tone < 2; ++tone) {
            sums_[tone] -= history_[position_][tone];
            const auto value = static_cast<double>(samples[i])
                * std::complex<double>(std::cos(phases_[tone]), -std::sin(phases_[tone]));
            history_[position_][tone] = value;
            sums_[tone] += value;
            phases_[tone] += 2.0 * kPi * (activeCenterFrequency_ + (tone ? kShift / 2 : -kShift / 2))
                / sampleRate_;
            if (phases_[tone] >= 2.0 * kPi) phases_[tone] -= 2.0 * kPi;
        }
        position_ = (position_ + 1) % history_.size();
        ++samples_;
        if (samples_ < static_cast<std::uint64_t>(
                std::llround((ticks_ + 1) * sampleRate_ / (kBaudRate * 8)))) continue;
        ++ticks_;
        if (samples_ < history_.size()) continue;
        const double low = std::norm(sums_[0]);
        const double high = std::norm(sums_[1]);
        if (low + high < 1.0e-8 * history_.size() * history_.size()) {
            const auto phase = static_cast<unsigned int>(ticks_ % 8);
            if (synchronized_ && phase == phase_ && !skipFirstSample_) {
                consume(lastTickBit_ != inverted_);
            } else if (synchronized_ && phase == phase_) {
                skipFirstSample_ = false;
            }
            if (++lowSignalTicks_ > static_cast<std::uint64_t>(kBaudRate * 8)) {
                synchronized_ = false;
                candidates_ = {};
                frameBits_ = 0;
            }
            continue;
        }
        lowSignalTicks_ = 0;
        const bool bit = high > low;
        const auto phase = static_cast<unsigned int>(ticks_ % 8);
        if (synchronized_) {
            if (haveTickBit_ && bit != lastTickBit_ && !skipFirstSample_) {
                const int error = (static_cast<int>(phase)
                    - static_cast<int>(phase_) + 8) % 8 - 4;
                if (std::abs(error) <= 2) timingError_ += error;
                if (timingError_ >= 6) {
                    phase_ = (phase_ + 1) % 8;
                    timingError_ = 0;
                } else if (timingError_ <= -6) {
                    phase_ = (phase_ + 7) % 8;
                    timingError_ = 0;
                }
            }
            if (phase == phase_) {
                if (skipFirstSample_) skipFirstSample_ = false;
                else consume(bit != inverted_);
            }
        } else {
            auto& candidate = candidates_[phase];
            candidate = ((candidate << 1) | bit) & kMask;
            if (weight(candidate ^ kSync) <= 1) {
                synchronized_ = true;
                inverted_ = false;
                phase_ = (phase + 4) % 8;
                frameBits_ = 0;
                lastCode_ = 0xffff;
                skipFirstSample_ = true;
                timingError_ = 0;
            } else if (weight((candidate ^ kMask) ^ kSync) <= 1) {
                synchronized_ = true;
                inverted_ = true;
                phase_ = (phase + 4) % 8;
                frameBits_ = 0;
                lastCode_ = 0xffff;
                skipFirstSample_ = true;
                timingError_ = 0;
            }
        }
        haveTickBit_ = true;
        lastTickBit_ = bit;
    }
}

void ReceiveModem::consume(bool bit) {
    frame_ = ((frame_ << 1) | bit) & kMask;
    if (weight(frame_ ^ kSync) <= 1) {
        frameBits_ = 0;
        lastCode_ = 0xffff;
        return;
    }
    if (++frameBits_ == 30) {
        frameBits_ = 0;
        decodeFrame(frame_);
    }
}

void ReceiveModem::decodeFrame(std::uint32_t frame) {
    const auto code = decode(frame);
    if (!code) {
        if (callback_) callback_('#');
        lastCode_ = 0xffff;
        return;
    }
    if (*code == kEnd) {
        synchronized_ = false;
        return;
    }
    if (*code == lastCode_ && (*code & 0xf00U) != 0xf00U) return;
    lastCode_ = *code;
    if (!callback_) return;
    if ((*code & 0xf00U) == 0xf00U) {
        callback_(static_cast<char>(*code & 0xffU));
    } else {
        const unsigned int first = *code & 0x3fU;
        const unsigned int second = (*code >> 6) & 0x3fU;
        if (first != 0 && first < kAlphabet.size())
            callback_(kAlphabet[first] == '\r' ? '\n' : kAlphabet[first]);
        if (second != 0 && second < kAlphabet.size())
            callback_(kAlphabet[second] == '\r' ? '\n' : kAlphabet[second]);
    }
}

}  // namespace rtty::modems::scamp

#include "rtty/modems/mfsk/receive.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string_view>
#include <utility>

namespace rtty::modems::mfsk {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinimumTonePower = 1.0e-12;
constexpr double kMinimumToneDominance = 0.2;

unsigned int strongestTone(const std::array<double, kToneCount>& powers) {
    return static_cast<unsigned int>(
        std::max_element(powers.begin(), powers.end()) - powers.begin());
}

bool decodeVaricode(std::string_view bits, char& character) {
    if (bits == kCarriageReturnCode) {
        character = '\r';
        return true;
    }
    if (bits == kLineFeedCode) {
        character = '\n';
        return true;
    }
    if (bits == kStartTextCode) {
        character = '\x02';
        return true;
    }
    if (bits == kEndTextCode) {
        character = '\x04';
        return true;
    }
    const auto found = std::find_if(
        kVaricode.begin(), kVaricode.end(),
        [bits](const VaricodeEntry& entry) { return entry.bits == bits; });
    if (found == kVaricode.end()) {
        return false;
    }
    character = found->character;
    return true;
}

}  // namespace

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency,
                           Parameters parameters)
    : sampleRate_(sampleRate),
      centerFrequency_(centerFrequency),
      parameters_(parameters),
      symbolSamples_(static_cast<std::size_t>(
          std::llround(sampleRate / parameters.baudRate))),
      scanStep_(std::max<std::size_t>(1, symbolSamples_ / 4)) {}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) {
        return;
    }
    samples_.insert(samples_.end(), samples, samples + count);
    totalSamples_ += count;

    while (!synchronized_.load()
            && nextScanStart_ + symbolSamples_ <= totalSamples_) {
        const auto powers = analyze(nextScanStart_);
        const double totalPower = std::accumulate(
            powers.begin(), powers.end(), 0.0);
        const unsigned int tone = strongestTone(powers);
        const bool strongLowTone =
            totalPower > kMinimumTonePower && tone == 0;
        if (strongLowTone) {
            lowToneRunSamples_ += scanStep_;
        } else if (lowToneRunSamples_ >= symbolSamples_ * 6) {
            synchronized_.store(true);
            const std::uint64_t firstCandidate =
                nextScanStart_ > scanStep_
                ? nextScanStart_ - scanStep_ : 0;
            const std::uint64_t lastCandidate =
                nextScanStart_ + scanStep_;
            const std::size_t refinementStep =
                std::max<std::size_t>(1, symbolSamples_ / 64);
            nextSymbolStart_ = nextScanStart_ + symbolSamples_ / 2
                - scanStep_;
            for (std::uint64_t candidate = firstCandidate;
                 candidate <= lastCandidate
                     && candidate + symbolSamples_ <= totalSamples_;
                 candidate += refinementStep) {
                if (strongestTone(analyze(candidate)) != 0) {
                    nextSymbolStart_ = candidate + symbolSamples_ / 2
                        - refinementStep / 2;
                    break;
                }
            }
        } else {
            lowToneRunSamples_ = 0;
        }
        nextScanStart_ += scanStep_;
    }

    while (synchronized_.load()
            && nextSymbolStart_ + symbolSamples_ <= totalSamples_) {
        processSymbol(nextSymbolStart_);
        nextSymbolStart_ += symbolSamples_;
    }
    pruneSamples();
}

void ReceiveModem::reset() {
    samples_.clear();
    samplesBase_ = 0;
    totalSamples_ = 0;
    nextScanStart_ = 0;
    nextSymbolStart_ = 0;
    lowToneRunSamples_ = 0;
    synchronized_.store(false);
    deinterleaver_ = DiagonalInterleaver(true);
    decoder_.reset();
    varicodeBuffer_.clear();
    pendingCarriageReturn_ = false;
    suppressNextCarriageReturn_ = false;
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    if (std::isfinite(centerFrequency)
            && centerFrequency > 8.0 * parameters_.toneSpacing) {
        centerFrequency_.store(centerFrequency);
    }
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

std::array<double, kToneCount> ReceiveModem::analyze(
        std::uint64_t start) const {
    std::array<double, kToneCount> powers{};
    const double lowestTone = centerFrequency_.load()
        - 7.5 * parameters_.toneSpacing;
    for (std::size_t tone = 0; tone < kToneCount; ++tone) {
        const double frequency = lowestTone
            + static_cast<double>(tone) * parameters_.toneSpacing;
        const double coefficient = 2.0 * std::cos(
            2.0 * kPi * frequency / sampleRate_);
        double previous = 0.0;
        double previousPrevious = 0.0;
        const std::uint64_t offset = start - samplesBase_;
        for (std::size_t i = 0; i < symbolSamples_; ++i) {
            const double current = samples_[static_cast<std::size_t>(
                offset + i)] + coefficient * previous - previousPrevious;
            previousPrevious = previous;
            previous = current;
        }
        powers[tone] = std::max(0.0,
            previous * previous + previousPrevious * previousPrevious
            - coefficient * previous * previousPrevious);
    }
    return powers;
}

void ReceiveModem::processSymbol(std::uint64_t start) {
    const auto powers = analyze(start);
    std::array<float, 4> softBits{};
    double totalMagnitude = 0.0;
    double maximumMagnitude = 0.0;
    std::array<double, kToneCount> magnitudes{};
    for (std::size_t tone = 0; tone < powers.size(); ++tone) {
        magnitudes[tone] = std::sqrt(powers[tone]);
        totalMagnitude += magnitudes[tone];
        maximumMagnitude = std::max(maximumMagnitude, magnitudes[tone]);
    }
    if (totalMagnitude <= std::sqrt(kMinimumTonePower)
            || maximumMagnitude / totalMagnitude < kMinimumToneDominance) {
        softBits.fill(0.0F);
    } else {
        for (unsigned int bitPosition = 0; bitPosition < softBits.size();
             ++bitPosition) {
            double decision = 0.0;
            const unsigned int bitMask = 1U << (3U - bitPosition);
            for (unsigned int tone = 0; tone < kToneCount; ++tone) {
                const unsigned int nibble = mfskSymbolFromTone(tone);
                decision += (nibble & bitMask) != 0
                    ? magnitudes[tone] : -magnitudes[tone];
            }
            softBits[bitPosition] = static_cast<float>(
                decision / totalMagnitude);
        }
    }
    const auto decodedBits = deinterleaver_.processSoft(softBits);
    for (unsigned int pair = 0; pair < 2; ++pair) {
        const float first = decodedBits[pair * 2U];
        const float second = decodedBits[pair * 2U + 1U];
        unsigned int bit = 0;
        if (decoder_.process(first, second, bit)) {
            decodeBit(bit);
        }
    }
}

void ReceiveModem::decodeBit(unsigned int bit) {
    varicodeBuffer_.push_back(bit == 0 ? '0' : '1');
    if (varicodeBuffer_.size() < 3
            || varicodeBuffer_.compare(
                varicodeBuffer_.size() - 3, 3, "001") != 0) {
        return;
    }
    const std::string_view characterCode(
        varicodeBuffer_.data(), varicodeBuffer_.size() - 1);
    char character = '\0';
    if (decodeVaricode(characterCode, character)) {
        if (character == '\x02' || character == '\x04') {
            pendingCarriageReturn_ = false;
            suppressNextCarriageReturn_ = true;
            varicodeBuffer_ = "1";
            return;
        }
        if (character == '\r') {
            if (suppressNextCarriageReturn_) {
                suppressNextCarriageReturn_ = false;
                varicodeBuffer_ = "1";
                return;
            }
            if (pendingCarriageReturn_) {
                emitCodepoint('\r');
            }
            pendingCarriageReturn_ = true;
            varicodeBuffer_ = "1";
            return;
        }
        suppressNextCarriageReturn_ = false;
        if (pendingCarriageReturn_) {
            emitCodepoint('\r');
            pendingCarriageReturn_ = false;
        }
        emitCodepoint(character);
    }
    varicodeBuffer_ = "1";
}

void ReceiveModem::emitCodepoint(char character) {
    if (character != '\0' && textCallback_) {
        textCallback_(character);
    }
}

void ReceiveModem::pruneSamples() {
    const std::uint64_t keepFrom = synchronized_.load()
        ? nextSymbolStart_ : nextScanStart_;
    if (keepFrom <= samplesBase_ + sampleRate_) {
        return;
    }
    const std::size_t discard = static_cast<std::size_t>(
        std::min<std::uint64_t>(
            keepFrom - samplesBase_, samples_.size()));
    samples_.erase(samples_.begin(), samples_.begin() + discard);
    samplesBase_ += discard;
}

}  // namespace rtty::modems::mfsk

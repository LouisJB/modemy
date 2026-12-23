#include "rtty/rsid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rtty::rsid {
namespace {
constexpr std::array<unsigned int, 12> kGenerator = {
    2, 4, 8, 9, 11, 15, 7, 14, 5, 10, 13, 3
};
constexpr std::array<Mode, 16> kModes = {{
    {1, "BPSK31"}, {2, "BPSK63"}, {12, "MT63-1000L"},
    {39, "RTTY-45"}, {40, "RTTY-50"}, {41, "RTTY-75"},
    {49, "Contestia 8/250"}, {52, "Contestia 8/500"}, {57, "MFSK16"}, {69, "Olivia 8/250"},
    {72, "Olivia 8/500"}, {87, "DominoEX11"}, {138, "THOR16"},
    {145, "THOR22"}, {147, "MFSK32"}, {183, "PSK125R"}
}};
constexpr double kPi = 3.14159265358979323846;

const std::array<std::array<unsigned int, kSymbolCount>, kModes.size()>&
codewords() {
    static const auto values = [] {
        std::array<std::array<unsigned int, kSymbolCount>, kModes.size()> result{};
        for (std::size_t index = 0; index < kModes.size(); ++index)
            result[index] = encode(kModes[index].code);
        return result;
    }();
    return values;
}

unsigned int multiply(unsigned int left, unsigned int right) {
    unsigned int result = 0;
    while (right != 0) {
        if ((right & 1U) != 0) result ^= left;
        right >>= 1U;
        left <<= 1U;
        if ((left & 0x10U) != 0) left ^= 0x19U;
    }
    return result & 0x0fU;
}

unsigned int symbolAt(const std::array<double, 16>& powers) {
    return static_cast<unsigned int>(
        std::max_element(powers.begin(), powers.end()) - powers.begin());
}
}

std::array<unsigned int, kSymbolCount> encode(int modeCode) {
    std::array<unsigned int, kSymbolCount> symbols{};
    symbols[0] = static_cast<unsigned int>((modeCode >> 8) & 0x0f);
    symbols[1] = static_cast<unsigned int>((modeCode >> 4) & 0x0f);
    symbols[2] = static_cast<unsigned int>(modeCode & 0x0f);
    for (const unsigned int coefficient : kGenerator) {
        for (std::size_t index = symbols.size() - 1; index > 0; --index) {
            // RSID's encoder advances the current symbol through the field
            // multiplier, then XORs in the previous symbol.
            symbols[index] = symbols[index - 1]
                ^ multiply(symbols[index], coefficient);
        }
        symbols[0] = multiply(symbols[0], coefficient);
    }
    return symbols;
}

std::optional<Mode> modeForCode(int code) {
    const auto found = std::find_if(kModes.begin(), kModes.end(),
        [code](const Mode& mode) { return mode.code == code; });
    return found == kModes.end() ? std::nullopt : std::optional<Mode>(*found);
}

std::optional<int> codeForMode(std::string_view name, double baudRate) {
    if (name == "RTTY") {
        if (std::abs(baudRate - 45.45) < 0.1) return 39;
        if (std::abs(baudRate - 50.0) < 0.1) return 40;
        if (std::abs(baudRate - 75.0) < 0.1) return 41;
        return std::nullopt;
    }
    if (name == "RTTY WX") return 40;
    const auto found = std::find_if(kModes.begin(), kModes.end(),
        [name](const Mode& mode) { return mode.name == name; });
    return found == kModes.end() ? std::nullopt
        : std::optional<int>(found->code);
}

Detector::Detector(double sampleRate, double centerFrequency)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      symbolSamples_(static_cast<std::size_t>(std::floor(sampleRate / kSymbolRate))),
      scanStep_(std::max<std::size_t>(1, symbolSamples_ / 4)) {}

std::optional<Detection> Detector::process(const float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) return std::nullopt;
    samples_.insert(samples_.end(), samples, samples + count);
    totalSamples_ += count;
    const std::size_t sequenceSamples = symbolSamples_ * kSymbolCount;
    while (nextScanStart_ + sequenceSamples <= totalSamples_) {
        // Fldigi's tone set is offset by half a tone spacing from a
        // symmetric 16-tone set. Accept both center conventions.
        for (const double candidateCenter : {centerFrequency_,
                 centerFrequency_ + kToneSpacing / 2.0}) {
            std::array<unsigned int, kModes.size()> errors{};
            std::array<bool, kModes.size()> possible{};
            possible.fill(true);
            std::size_t possibleCount = possible.size();
            for (std::size_t index = 0; index < kSymbolCount; ++index) {
                const auto powers = tonePowers(
                    nextScanStart_ + index * symbolSamples_, candidateCenter);
                const double peak = *std::max_element(powers.begin(), powers.end());
                double total = 0.0;
                for (const double power : powers) total += power;
                if (peak <= 1.0e-9 || peak / std::max(total, 1.0e-12) < 0.45)
                    break;
                const unsigned int received = symbolAt(powers);
                for (std::size_t mode = 0; mode < kModes.size(); ++mode) {
                    if (possible[mode] && received != codewords()[mode][index]) {
                        if (++errors[mode] > 1) {
                            possible[mode] = false;
                            --possibleCount;
                        }
                    }
                }
                if (possibleCount == 0) break;
                if (index + 1 != kSymbolCount) continue;
                for (std::size_t mode = 0; mode < kModes.size(); ++mode) {
                    if (possible[mode]) {
                        nextScanStart_ += sequenceSamples;
                        prune();
                        return Detection{kModes[mode], candidateCenter};
                    }
                }
            }
        }
        nextScanStart_ += scanStep_;
    }
    prune();
    return std::nullopt;
}

void Detector::setCenterFrequency(double frequency) {
    if (std::isfinite(frequency) && frequency > 8.0 * kToneSpacing
            && frequency < sampleRate_ / 2.0 - 8.0 * kToneSpacing) {
        centerFrequency_ = frequency;
    }
}

void Detector::reset() {
    samples_.clear();
    samplesBase_ = totalSamples_ = nextScanStart_ = 0;
}

std::array<double, 16> Detector::tonePowers(
        std::uint64_t start, double centerFrequency) const {
    std::array<double, 16> powers{};
    const std::uint64_t offset = start - samplesBase_;
    for (unsigned int tone = 0; tone < 16; ++tone) {
        const double frequency = centerFrequency
            + (static_cast<double>(tone) - 7.5) * kToneSpacing;
        const double coefficient = 2.0 * std::cos(
            2.0 * kPi * frequency / sampleRate_);
        double previous = 0.0;
        double previousPrevious = 0.0;
        for (std::size_t index = 0; index < symbolSamples_; ++index) {
            const double current = samples_[static_cast<std::size_t>(offset + index)]
                + coefficient * previous - previousPrevious;
            previousPrevious = previous;
            previous = current;
        }
        powers[tone] = std::max(0.0, previous * previous
            + previousPrevious * previousPrevious
            - coefficient * previous * previousPrevious);
    }
    return powers;
}

void Detector::prune() {
    if (nextScanStart_ <= samplesBase_ + sampleRate_) return;
    const auto discard = static_cast<std::size_t>(std::min<std::uint64_t>(
        nextScanStart_ - samplesBase_, samples_.size()));
    samples_.erase(samples_.begin(), samples_.begin() + discard);
    samplesBase_ += discard;
}
}  // namespace rtty::rsid

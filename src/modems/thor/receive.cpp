#include "rtty/modems/thor/receive.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string_view>
#include <utility>

namespace rtty::modems::thor {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kPreambleSymbols = 16;

bool decodeVaricode(std::string_view bits, char& character) {
    if (bits == mfsk::kBackspaceCode) character = '\b';
    else if (bits == mfsk::kCarriageReturnCode) character = '\r';
    else if (bits == mfsk::kLineFeedCode) character = '\n';
    else if (bits == mfsk::kStartTextCode) character = '\x02';
    else if (bits == mfsk::kEndTextCode) character = '\x04';
    else {
        const auto found = std::find_if(mfsk::kVaricode.begin(),
            mfsk::kVaricode.end(), [bits](const mfsk::VaricodeEntry& entry) {
                return entry.bits == bits;
            });
        if (found == mfsk::kVaricode.end()) return false;
        character = found->character;
    }
    return true;
}
}

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency,
                           Parameters parameters)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency),
      parameters_(parameters), symbolPeriod_(sampleRate / parameters.baudRate),
      symbolSamples_(static_cast<std::size_t>(
          std::llround(symbolPeriod_))),
      scanStep_(std::max<std::size_t>(1, symbolSamples_ / 4)) {}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) return;
    samples_.insert(samples_.end(), samples, samples + count);
    totalSamples_ += count;

    while (!synchronized_ && nextScanStart_ + symbolSamples_ <= totalSamples_) {
        // Search for the 16 symbol repeating two-tone-step THOR acquisition.
        const auto available = totalSamples_ - nextScanStart_;
        if (available < static_cast<std::uint64_t>(
                std::ceil(kPreambleSymbols * symbolPeriod_))
                + symbolSamples_) break;
        {
            unsigned int expectedTone = 0;
            double score = 0.0;
            double allPower = 0.0;
            for (std::size_t i = 0; i < kPreambleSymbols; ++i) {
                expectedTone = toneFromSymbol(expectedTone, 0);
                const auto powers = analyze(nextScanStart_
                    + static_cast<std::uint64_t>(std::llround(i * symbolPeriod_)));
                const double total = std::accumulate(powers.begin(), powers.end(), 0.0);
                allPower += total;
                score += powers[expectedTone];
            }
            if (allPower > 1.0e-9 && score / allPower > 0.52) {
                synchronized_ = true;
                previousTone_ = expectedTone;
                nextSymbolStart_ = static_cast<double>(nextScanStart_)
                    + kPreambleSymbols * symbolPeriod_;
                decoder_.reset();
                deinterleaver_ = mfsk::DiagonalInterleaver(true);
                varicodeBuffer_.clear();
                break;
            }
        }
        nextScanStart_ += scanStep_;
    }

    while (synchronized_) {
        const auto start = static_cast<std::uint64_t>(std::llround(nextSymbolStart_));
        if (start + symbolSamples_ > totalSamples_) break;
        decodeSymbol(start);
        nextSymbolStart_ += symbolPeriod_;
    }
    pruneSamples();
}

void ReceiveModem::reset() {
    samples_.clear(); samplesBase_ = totalSamples_ = nextScanStart_ = 0;
    nextSymbolStart_ = 0.0; synchronized_ = false; previousTone_ = 0;
    deinterleaver_ = mfsk::DiagonalInterleaver(true);
    decoder_.reset(); varicodeBuffer_.clear();
    pendingCarriageReturn_ = suppressNextCarriageReturn_ = false;
}

void ReceiveModem::setCenterFrequency(double frequency) {
    if (std::isfinite(frequency) && frequency > 9.0 * parameters_.toneSpacing)
        centerFrequency_.store(frequency);
}
void ReceiveModem::setTextCallback(TextCallback callback) {
    textCallback_ = std::move(callback);
}
bool ReceiveModem::synchronized() const { return synchronized_; }

std::array<double, kToneCount> ReceiveModem::analyze(std::uint64_t start) const {
    std::array<double, kToneCount> powers{};
    for (unsigned int tone = 0; tone < kToneCount; ++tone)
        powers[tone] = tonePower(start, tone);
    return powers;
}

double ReceiveModem::tonePower(std::uint64_t start, unsigned int tone) const {
    const double frequency = centerFrequency_.load()
        + (static_cast<double>(tone) - 8.5) * parameters_.toneSpacing;
    const double coefficient = 2.0 * std::cos(2.0 * kPi * frequency / sampleRate_);
    double previous = 0.0, previousPrevious = 0.0;
    const std::uint64_t offset = start - samplesBase_;
    for (std::size_t i = 0; i < symbolSamples_; ++i) {
        const double current = samples_[static_cast<std::size_t>(offset + i)]
            + coefficient * previous - previousPrevious;
        previousPrevious = previous; previous = current;
    }
    return std::max(0.0, previous * previous + previousPrevious * previousPrevious
                         - coefficient * previous * previousPrevious);
}

void ReceiveModem::decodeSymbol(std::uint64_t start) {
    const auto powers = analyze(start);
    const auto best = static_cast<unsigned int>(
        std::max_element(powers.begin(), powers.end()) - powers.begin());
    const unsigned int priorTone = previousTone_;
    previousTone_ = best;
    std::array<float, 4> soft{};
    double total = 0.0;
    std::array<double, kToneCount> magnitude{};
    for (std::size_t i = 0; i < kToneCount; ++i) {
        magnitude[i] = std::sqrt(powers[i]); total += magnitude[i];
    }
    if (total > 0.0) {
        for (unsigned int bitPosition = 0; bitPosition < 4; ++bitPosition) {
            const unsigned int mask = 1U << (3U - bitPosition);
            double decision = 0.0;
            for (unsigned int value = 0; value < 16; ++value) {
                const unsigned int tone = toneFromSymbol(priorTone, value);
                decision += (value & mask) ? magnitude[tone] : -magnitude[tone];
            }
            soft[bitPosition] = static_cast<float>(decision / total);
        }
    }
    const auto decoded = deinterleaver_.processSoft(soft);
    for (unsigned int pair = 0; pair < 2; ++pair) {
        unsigned int bit = 0;
        if (decoder_.process(decoded[pair * 2], decoded[pair * 2 + 1], bit))
            decodeBit(bit);
    }
}

void ReceiveModem::decodeBit(unsigned int bit) {
    varicodeBuffer_.push_back(bit ? '1' : '0');
    if (varicodeBuffer_.size() < 3 || varicodeBuffer_.compare(
            varicodeBuffer_.size() - 3, 3, "001") != 0) return;
    char character = '\0';
    const std::string_view code(varicodeBuffer_.data(), varicodeBuffer_.size() - 1);
    if (decodeVaricode(code, character)) {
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
            if (pendingCarriageReturn_ && textCallback_) textCallback_('\r');
            pendingCarriageReturn_ = true;
            varicodeBuffer_ = "1";
            return;
        }
        suppressNextCarriageReturn_ = false;
        if (pendingCarriageReturn_ && textCallback_) textCallback_('\r');
        pendingCarriageReturn_ = false;
        if (character != '\0' && textCallback_) textCallback_(character);
    }
    varicodeBuffer_ = "1";
}

void ReceiveModem::pruneSamples() {
    const auto keepFrom = synchronized_ ? static_cast<std::uint64_t>(nextSymbolStart_)
                                        : nextScanStart_;
    if (keepFrom <= samplesBase_ + sampleRate_) return;
    const auto discard = static_cast<std::size_t>(std::min<std::uint64_t>(
        keepFrom - samplesBase_, samples_.size()));
    samples_.erase(samples_.begin(), samples_.begin() + discard);
    samplesBase_ += discard;
}
}  // namespace rtty::modems::thor

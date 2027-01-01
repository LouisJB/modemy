#include "rtty/modems/wspr/transmit.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rtty::modems::wspr {
namespace {
int character(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return c == ' ' ? 36 : -1;
}

int reverse8(int value) {
    int reversed = 0;
    for (int bit = 0; bit < 8; ++bit) {
        reversed = (reversed << 1) | (value & 1);
        value >>= 1;
    }
    return reversed;
}

int parity(std::uint32_t value) {
    value ^= value >> 16;
    value ^= value >> 8;
    value ^= value >> 4;
    return (0x6996U >> (value & 15U)) & 1U;
}
}

bool encode(const std::string& callsign, const std::string& grid, int dbm,
            std::array<std::uint8_t, kSymbolCount>& tones, std::string& error) {
    std::string call = callsign;
    std::transform(call.begin(), call.end(), call.begin(), [](unsigned char c) {
        return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c);
    });
    if (call.size() >= 3 && call.size() <= 5 && call[1] >= '0' && call[1] <= '9')
        call.insert(call.begin(), ' ');
    if (call.size() < 4 || call.size() > 6) {
        error = "WSPR requires a standard callsign with a 1-2 character prefix and 1-3 letter suffix";
        return false;
    }
    call.resize(6, ' ');
    if (character(call[0]) < 0 || character(call[1]) < 0 || call[1] == ' '
            || call[2] < '0' || call[2] > '9' || call[3] < 'A' || call[3] > 'Z'
            || (call[4] != ' ' && (call[4] < 'A' || call[4] > 'Z'))
            || (call[5] != ' ' && (call[5] < 'A' || call[5] > 'Z'))
            || (call[4] == ' ' && call[5] != ' ')) {
        error = "Unsupported WSPR callsign; use a standard callsign without a suffix or prefix";
        return false;
    }
    if (call.compare(0, 3, "3D0") == 0
            || (call[0] == 'Q' && call[1] >= 'A' && call[1] <= 'Z')) {
        error = "This callsign requires a special WSPR encoding that is not supported";
        return false;
    }
    std::string locator = grid;
    std::transform(locator.begin(), locator.end(), locator.begin(), [](unsigned char c) {
        return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c);
    });
    if (locator.size() != 4 || locator[0] < 'A' || locator[0] > 'R'
            || locator[1] < 'A' || locator[1] > 'R'
            || locator[2] < '0' || locator[2] > '9'
            || locator[3] < '0' || locator[3] > '9') {
        error = "WSPR grid must contain exactly four Maidenhead characters";
        return false;
    }
    if (dbm < 0 || dbm > 60 || (dbm % 10 != 0 && dbm % 10 != 3 && dbm % 10 != 7)) {
        error = "WSPR power must be 0-60 dBm ending in 0, 3 or 7";
        return false;
    }
    std::uint32_t packedCall = character(call[0]);
    packedCall = packedCall * 36 + character(call[1]);
    packedCall = packedCall * 10 + call[2] - '0';
    for (int i = 3; i < 6; ++i)
        packedCall = packedCall * 27 + (call[i] == ' ' ? 26 : call[i] - 'A');
    const unsigned longitude = (locator[0] - 'A') * 10 + locator[2] - '0';
    const unsigned latitude = (locator[1] - 'A') * 10 + locator[3] - '0';
    const std::uint32_t packedGrid = ((179 - longitude) * 180 + latitude) * 128 + dbm + 64;
    std::array<int, kSymbolCount> coded{};
    std::uint32_t state = 0;
    for (int i = 0; i < 81; ++i) {
        const unsigned bit = i < 28 ? (packedCall >> (27 - i)) & 1U
            : i < 50 ? (packedGrid >> (49 - i)) & 1U : 0U;
        const auto reg = (bit << 31) | state;
        coded[2 * i] = parity(reg & 0x8ACA0B4FU);
        coded[2 * i + 1] = parity(reg & 0xE23C8627U);
        state = reg >> 1;
    }
    int source = 0;
    for (int i = 0; i < 256; ++i) {
        const int position = reverse8(i);
        if (position < kSymbolCount)
            tones[position] = static_cast<std::uint8_t>(kSync[position] - '0' + 2 * coded[source++]);
    }
    error.clear();
    return true;
}

TransmitModem::TransmitModem(double sampleRate, double centerFrequency,
                             const std::array<std::uint8_t, kSymbolCount>& tones)
    : sampleRate_(sampleRate), centerFrequency_(centerFrequency), tones_(tones) {
    if (sampleRate != 48000.0 || !std::isfinite(centerFrequency)
            || centerFrequency - 1.5 * kToneSpacing <= 0.0
            || centerFrequency + 1.5 * kToneSpacing >= sampleRate / 2.0)
        throw std::invalid_argument("Invalid WSPR sample rate or audio center");
}

bool TransmitModem::enqueueCharacter(char, std::string& error) {
    error = "WSPR does not transmit free text";
    return false;
}

void TransmitModem::finishAfterQueue() {}
void TransmitModem::requestStop() { stop_.store(true); }

bool TransmitModem::render(float* samples, std::size_t count) {
    constexpr std::uint64_t symbolSamples = 32768;
    constexpr std::uint64_t total = symbolSamples * kSymbolCount;
    constexpr double twoPi = 6.28318530717958647692;
    for (std::size_t i = 0; i < count; ++i) {
        if (sample_ >= total || stop_.load()) {
            std::fill(samples + i, samples + count, 0.0F);
            return true;
        }
        const auto tone = tones_[sample_ / symbolSamples];
        samples[i] = static_cast<float>(std::sin(phase_));
        phase_ += twoPi * (centerFrequency_ + (static_cast<double>(tone) - 1.5) * kToneSpacing)
            / sampleRate_;
        if (phase_ >= twoPi) phase_ -= twoPi;
        ++sample_;
    }
    return sample_ == total;
}

}  // namespace rtty::modems::wspr

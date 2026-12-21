#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace rtty::modems::olivia {

struct Parameters {
    double baudRate;
    bool contestia = false;
};

inline constexpr Parameters kOlivia8_250Parameters{31.25};
inline constexpr Parameters kOlivia8_500Parameters{62.5};
inline constexpr Parameters kContestia8_250Parameters{31.25, true};
inline constexpr Parameters kContestia8_500Parameters{62.5, true};

inline bool validParameters(Parameters parameters) {
    return parameters.contestia
        ? parameters.baudRate == kContestia8_250Parameters.baudRate
            || parameters.baudRate == kContestia8_500Parameters.baudRate
        : parameters.baudRate == kOlivia8_250Parameters.baudRate
        || parameters.baudRate == kOlivia8_500Parameters.baudRate;
}

constexpr std::size_t kBlockSymbols = 64;
constexpr std::uint64_t kScrambler = 0xE257E6D0291574ECULL;

inline unsigned int parity(unsigned int value) {
    value ^= value >> 4;
    value ^= value >> 2;
    value ^= value >> 1;
    return value & 1U;
}

inline std::uint64_t rotateRight(std::uint64_t value, unsigned int count) {
    count %= 64;
    return count == 0 ? value : (value >> count) | (value << (64 - count));
}

// Each lane represents one 7-bit character across the 64-tone block.
template <std::size_t Lanes>
std::array<unsigned int, kBlockSymbols> encodeBlock(
        const std::array<std::uint8_t, Lanes>& characters) {
    static_assert(Lanes >= 1 && Lanes <= 8, "invalid Olivia tone count");
    std::array<unsigned int, kBlockSymbols> tones{};
    for (std::size_t lane = 0; lane < Lanes; ++lane) {
        const unsigned int character = characters[lane];
        if (character > 0x7fU) {
            throw std::invalid_argument("Olivia requires 7-bit characters");
        }
        const unsigned int index = character & 0x3fU;
        const std::uint64_t scramble = rotateRight(
            kScrambler, static_cast<unsigned int>(13 * lane));
        for (std::size_t symbol = 0; symbol < kBlockSymbols; ++symbol) {
            const unsigned int bit = parity(index & symbol)
                ^ parity(index) ^ (character >> 6)
                ^ static_cast<unsigned int>((scramble >> symbol) & 1U);
            tones[symbol] |= bit << ((symbol + lane) % Lanes);
        }
    }
    for (auto& tone : tones) {
        tone ^= tone >> 1;
    }
    return tones;
}

template <std::size_t Lanes>
std::array<std::uint8_t, Lanes> decodeBlock(
        const std::array<unsigned int, kBlockSymbols>& tones,
        std::array<unsigned int, Lanes>* strengths = nullptr) {
    static_assert(Lanes >= 1 && Lanes <= 8, "invalid Olivia tone count");
    for (const unsigned int tone : tones) {
        if (tone >= (1U << Lanes)) {
            throw std::invalid_argument("Olivia tone is outside the mode range");
        }
    }
    std::array<std::uint8_t, Lanes> characters{};
    for (std::size_t lane = 0; lane < Lanes; ++lane) {
        std::array<int, kBlockSymbols> values{};
        const std::uint64_t scramble = rotateRight(
            kScrambler, static_cast<unsigned int>(13 * lane));
        for (std::size_t symbol = 0; symbol < kBlockSymbols; ++symbol) {
            unsigned int code = tones[symbol];
            for (unsigned int shift = 1; shift < Lanes; shift <<= 1) {
                code ^= code >> shift;
            }
            const unsigned int bit = ((code >> ((symbol + lane) % Lanes)) & 1U)
                ^ static_cast<unsigned int>((scramble >> symbol) & 1U);
            values[symbol] = bit == 0 ? 1 : -1;
        }
        for (std::size_t width = 1; width < kBlockSymbols; width *= 2) {
            for (std::size_t base = 0; base < kBlockSymbols; base += 2 * width) {
                for (std::size_t offset = 0; offset < width; ++offset) {
                    const int a = values[base + offset];
                    const int b = values[base + offset + width];
                    values[base + offset] = a + b;
                    values[base + offset + width] = a - b;
                }
            }
        }
        std::size_t best = 0;
        for (std::size_t i = 1; i < values.size(); ++i) {
            if ((values[i] < 0 ? -values[i] : values[i])
                    > (values[best] < 0 ? -values[best] : values[best])) {
                best = i;
            }
        }
        const unsigned int high = static_cast<unsigned int>(values[best] < 0)
            ^ parity(static_cast<unsigned int>(best));
        characters[lane] = static_cast<std::uint8_t>(best | (high << 6));
        if (strengths != nullptr) {
            (*strengths)[lane] = static_cast<unsigned int>(
                values[best] < 0 ? -values[best] : values[best]);
        }
    }
    return characters;
}

}  // namespace rtty::modems::olivia

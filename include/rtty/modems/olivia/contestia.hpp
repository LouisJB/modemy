#pragma once

#include "rtty/modems/olivia/wire.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>

namespace rtty::modems::olivia::contestia {

constexpr std::size_t kBlockSymbols = 32;
constexpr std::uint32_t kScrambler = 0xEDB88320U;

inline bool encodeCharacter(unsigned char character, std::uint8_t& code) {
    if (character >= 'a' && character <= 'z') {
        character = static_cast<unsigned char>(character - 'a' + 'A');
    }
    if (character >= '!' && character <= 'Z') {
        code = character - 32;
    } else if (character == ' ') {
        code = 59;
    } else if (character == '\r') {
        code = 60;
    } else if (character == '\n' || character == 0) {
        code = 0;
    } else {
        return false;
    }
    return true;
}

inline unsigned int codedBit(unsigned int code, std::size_t lane,
                             std::size_t symbol) {
    const unsigned int index = code & 31U;
    return parity(index & static_cast<unsigned int>(symbol)) ^ parity(index)
        ^ (code >> 5) ^ ((kScrambler >> ((symbol + 5 * lane) % 32)) & 1U);
}

inline std::array<unsigned int, kBlockSymbols> encodeBlock(
        const std::array<std::uint8_t, 3>& characters) {
    std::array<unsigned int, kBlockSymbols> tones{};
    for (std::size_t lane = 0; lane < characters.size(); ++lane) {
        std::uint8_t code = 0;
        if (!encodeCharacter(characters[lane], code)) {
            throw std::invalid_argument("Character is not available in Contestia");
        }
        for (std::size_t symbol = 0; symbol < tones.size(); ++symbol) {
            tones[symbol] |= codedBit(code, lane, symbol) << ((symbol + lane) % 3);
        }
    }
    for (auto& tone : tones) {
        tone ^= tone >> 1;
    }
    return tones;
}

inline std::array<std::uint8_t, 3> decodeBlock(
        const std::array<unsigned int, kBlockSymbols>& tones,
        std::array<unsigned int, 3>& strengths) {
    std::array<std::uint8_t, 3> result{};
    for (std::size_t lane = 0; lane < result.size(); ++lane) {
        unsigned int bestCode = 0;
        unsigned int bestScore = 0;
        for (unsigned int code = 0; code < 64; ++code) {
            unsigned int score = 0;
            for (std::size_t symbol = 0; symbol < tones.size(); ++symbol) {
                if (tones[symbol] >= 8) {
                    throw std::invalid_argument("Contestia tone is outside the mode range");
                }
                unsigned int binary = tones[symbol];
                binary ^= binary >> 1;
                binary ^= binary >> 2;
                const unsigned int bit = (binary >> ((symbol + lane) % 3)) & 1U;
                score += bit == codedBit(code, lane, symbol);
            }
            if (score > bestScore) {
                bestScore = score;
                bestCode = code;
            }
        }
        strengths[lane] = 2 * bestScore - kBlockSymbols;
        if (bestCode == 59) {
            result[lane] = ' ';
        } else if (bestCode == 60) {
            result[lane] = '\n';
        } else if (bestCode == 61) {
            result[lane] = '\b';
        } else if (bestCode != 0) {
            result[lane] = static_cast<std::uint8_t>(bestCode + 32);
        }
    }
    return result;
}

}  // namespace rtty::modems::olivia::contestia

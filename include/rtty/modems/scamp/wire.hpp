/*
 * SCAMP Golay matrix adapted from RFBitBanger by Daniel Marks.
 * This is an altered implementation, not the original source.
 *
 * Copyright (c) 2021 Daniel Marks
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 */
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rtty::modems::scamp {

// SCAMP 0.91, Daniel Marks, KW4TI.
inline constexpr double kBaudRate = 100.0 / 3.0;
inline constexpr double kShift = 200.0 / 3.0;
inline constexpr std::uint32_t kSolid = 0x3fffffffU;
inline constexpr std::uint32_t kInit = 0x3fffffd5U;
inline constexpr std::uint32_t kSync = 0x3ed19d1eU;
inline constexpr std::uint16_t kEnd = 0x03cU;
inline constexpr std::array<std::uint16_t, 12> kGolayMatrix = {
    0xdc5, 0xb8b, 0x717, 0xe2d, 0xc5b, 0x8b7,
    0x16f, 0x2dd, 0x5b9, 0xb71, 0x6e3, 0xffe
};
inline constexpr char kAlphabetBytes[] =
    "\0\b\r !\"'()*+,-./0123456789:;=?@ABCDEFGHIJKLMNOPQRSTUVWXYZ\\^`~";
inline constexpr std::string_view kAlphabet(kAlphabetBytes, sizeof(kAlphabetBytes) - 1);

inline std::uint32_t encode(std::uint16_t data) {
    std::uint16_t parity = 0;
    for (unsigned int bit = 0; bit < 12; ++bit) {
        if ((data >> bit) & 1U) parity ^= kGolayMatrix[11 - bit];
    }
    const std::uint32_t word = (static_cast<std::uint32_t>(parity) << 12) | data;
    std::uint32_t frame = 0;
    for (unsigned int i = 0; i < 6; ++i) {
        const auto nibble = (word >> (20 - 4 * i)) & 15U;
        frame = (frame << 5) | (((nibble ^ 8U) & 8U) << 1) | nibble;
    }
    return frame;
}

inline std::optional<std::uint16_t> decode(std::uint32_t frame) {
    std::uint32_t word = 0;
    for (unsigned int i = 0; i < 6; ++i) {
        word = (word << 4) | ((frame >> (25 - 5 * i)) & 15U);
    }
    static const auto codewords = [] {
        std::array<std::uint32_t, 4096> result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            std::uint32_t coded = encode(static_cast<std::uint16_t>(i));
            std::uint32_t value = 0;
            for (unsigned int n = 0; n < 6; ++n) {
                value = (value << 4) | ((coded >> (25 - 5 * n)) & 15U);
            }
            result[i] = value;
        }
        return result;
    }();
    for (std::size_t i = 0; i < codewords.size(); ++i) {
        std::uint32_t difference = word ^ codewords[i];
        unsigned int errors = 0;
        while (difference != 0 && errors <= 3) {
            difference &= difference - 1;
            ++errors;
        }
        if (errors <= 3) return static_cast<std::uint16_t>(i);
    }
    return std::nullopt;
}

}  // namespace rtty::modems::scamp

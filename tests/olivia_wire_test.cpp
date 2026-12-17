#include "rtty/modems/olivia/wire.hpp"

#include <array>
#include <cstdint>
#include <iostream>

namespace {

bool testReferenceBlock() {
    // First text block from the public-domain MixW Olivia 16/500 recording:
    // https://commons.wikimedia.org/wiki/File:OLIVIA_500_16_sample.ogg
    constexpr std::array<unsigned int, 64> tones = {
        14, 13, 6, 5, 5, 11, 13, 8, 11, 10, 6, 9, 4, 12, 3, 5,
        4, 4, 0, 2, 3, 1, 12, 11, 13, 14, 9, 8, 11, 4, 12, 9,
        7, 10, 1, 13, 8, 14, 3, 12, 8, 8, 10, 15, 15, 7, 1, 8,
        13, 11, 0, 6, 6, 0, 8, 11, 10, 6, 7, 6, 11, 14, 6, 3
    };
    constexpr std::array<std::uint8_t, 4> characters = {'W', 'e', 'l', 'c'};
    if (rtty::modems::olivia::encodeBlock(characters) != tones
            || rtty::modems::olivia::decodeBlock<4>(tones) != characters) {
        std::cerr << "Olivia coding differs from the MixW reference block\n";
        return false;
    }
    return true;
}

bool testEightToneBlocks() {
    for (unsigned int value = 0; value < 128; ++value) {
        const std::array<std::uint8_t, 3> input = {
            static_cast<std::uint8_t>(value),
            static_cast<std::uint8_t>((value + 37) % 128),
            static_cast<std::uint8_t>((value + 83) % 128)
        };
        auto tones = rtty::modems::olivia::encodeBlock(input);
        std::array<unsigned int, 3> strengths{};
        if (rtty::modems::olivia::decodeBlock<3>(tones, &strengths) != input
                || strengths != std::array<unsigned int, 3>{64, 64, 64}) {
            std::cerr << "Olivia 8-tone block failed to round-trip\n";
            return false;
        }
        for (std::size_t i = 0; i < 8; ++i) {
            tones[i * 7] ^= 7;
        }
        if (rtty::modems::olivia::decodeBlock<3>(tones) != input) {
            std::cerr << "Olivia block did not correct corrupted tones\n";
            return false;
        }
    }
    return true;
}

bool testInvalidInput() {
    try {
        rtty::modems::olivia::encodeBlock(
            std::array<std::uint8_t, 3>{'A', 128, 'B'});
        std::cerr << "Olivia accepted a non-ASCII character\n";
        return false;
    } catch (const std::invalid_argument&) {
    }
    try {
        std::array<unsigned int, 64> tones{};
        tones[1] = 8;
        rtty::modems::olivia::decodeBlock<3>(tones);
        std::cerr << "Olivia accepted an invalid 8-tone symbol\n";
        return false;
    } catch (const std::invalid_argument&) {
    }
    return true;
}

}  // namespace

int main() {
    return testReferenceBlock() && testEightToneBlocks() && testInvalidInput()
        ? 0 : 1;
}

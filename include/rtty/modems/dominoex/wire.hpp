#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace rtty::modems::dominoex {

inline constexpr double kBaudRate = 11025.0 / 1024.0;
inline constexpr double kToneSpacing = kBaudRate;
inline constexpr unsigned int kToneCount = 18;
inline constexpr double kBandwidth = kToneCount * kToneSpacing;
inline constexpr double kHalfSpan = kBandwidth / 2.0;
inline constexpr std::size_t kHeaderSymbols = 10;
inline constexpr std::array<unsigned int, kHeaderSymbols> kHeaderTones = {
    8, 7, 0, 4, 1, 4, 3, 16, 2, 17
};

struct VaricodeEntry {
    char character;
    std::string_view symbols;
};

inline constexpr std::array<VaricodeEntry, 100> kVaricode = {{
    {'\x02', "1FB"}, {'\x04', "1FD"}, {'\b', "2C"},
    {'\n', "28A"}, {'\r', "2D"},
    {' ', "0"}, {'!', "7B"}, {'"', "08E"}, {'#', "0AB"},
    {'$', "09A"}, {'%', "099"}, {'&', "08F"}, {'\'', "7A"},
    {'(', "08C"}, {')', "08B"}, {'*', "09D"}, {'+', "088"},
    {',', "2B"}, {'-', "7E"}, {'.', "7D"}, {'/', "089"},
    {'0', "3F"}, {'1', "4A"}, {'2', "4F"}, {'3', "59"},
    {'4', "68"}, {'5', "5C"}, {'6', "5E"}, {'7', "6C"},
    {'8', "6B"}, {'9', "6E"}, {':', "08A"}, {';', "08D"},
    {'<', "0A8"}, {'=', "7F"}, {'>', "09F"}, {'?', "7C"},
    {'@', "098"}, {'A', "39"}, {'B', "4E"}, {'C', "3C"},
    {'D', "3E"}, {'E', "38"}, {'F', "4C"}, {'G', "58"},
    {'H', "5A"}, {'I', "3A"}, {'J', "78"}, {'K', "6A"},
    {'L', "4B"}, {'M', "48"}, {'N', "4D"}, {'O', "3B"},
    {'P', "49"}, {'Q', "6F"}, {'R', "3D"}, {'S', "2F"},
    {'T', "2E"}, {'U', "5B"}, {'V', "6D"}, {'W', "5D"},
    {'X', "5F"}, {'Y', "69"}, {'Z', "79"}, {'[', "0AE"},
    {'\\', "0A9"}, {']', "0AF"}, {'^', "0AA"}, {'_', "09C"},
    {'`', "09B"}, {'a', "4"}, {'b', "1B"}, {'c', "0C"},
    {'d', "0B"}, {'e', "1"}, {'f', "0F"}, {'g', "19"},
    {'h', "0A"}, {'i', "5"}, {'j', "2A"}, {'k', "1E"},
    {'l', "09"}, {'m', "0E"}, {'n', "6"}, {'o', "3"},
    {'p', "18"}, {'q', "28"}, {'r', "7"}, {'s', "08"},
    {'t', "2"}, {'u', "0D"}, {'v', "1D"}, {'w', "1C"},
    {'x', "1F"}, {'y', "1A"}, {'z', "29"}, {'{', "0AC"},
    {'|', "09E"}, {'}', "0AD"}, {'~', "0B8"}
}};

inline bool varicode(char character, std::string_view& symbols) {
    for (const auto& entry : kVaricode) {
        if (entry.character == character) {
            symbols = entry.symbols;
            return true;
        }
    }
    return false;
}

inline bool characterForVaricode(std::string_view symbols, char& character) {
    for (const auto& entry : kVaricode) {
        if (entry.symbols == symbols) {
            character = entry.character;
            return true;
        }
    }
    return false;
}

inline unsigned int symbolValue(char symbol) {
    if (symbol >= '0' && symbol <= '9') {
        return static_cast<unsigned int>(symbol - '0');
    }
    return static_cast<unsigned int>(symbol - 'A') + 10U;
}

inline unsigned int toneFromSymbol(unsigned int previousTone,
                                   unsigned int symbol) {
    return (previousTone + 2U + symbol) % kToneCount;
}

inline unsigned int symbolFromTones(unsigned int previousTone,
                                    unsigned int tone) {
    return (tone + kToneCount - previousTone + kToneCount - 2U)
        % kToneCount;
}

}  // namespace rtty::modems::dominoex

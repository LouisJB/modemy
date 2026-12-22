#pragma once

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <deque>
#include <limits>
#include <string_view>
#include <vector>

namespace rtty::modems::mfsk {

struct Parameters {
    double baudRate;
    double toneSpacing;
};

inline constexpr Parameters kMfsk16Parameters{15.625, 15.625};
inline constexpr Parameters kMfsk32Parameters{31.25, 31.25};
inline constexpr std::size_t kToneCount = 16;
inline constexpr unsigned int kInterleaverDepth = 10;
inline constexpr std::size_t kPreambleSymbols = 18;

struct VaricodeEntry {
    char character;
    std::string_view bits;
};

inline constexpr std::array<VaricodeEntry, 95> kVaricode = {{
    {' ', "100"},
    {'!', "111000000"}, {'"', "111111100"}, {'#', "1011011000"},
    {'$', "1010101000"}, {'%', "1010100000"}, {'&', "1000000000"},
    {'\'', "110111100"}, {'(', "111110100"}, {')', "111110000"},
    {'*', "1010110100"}, {'+', "111100000"}, {',', "10100000"},
    {'-', "111011000"}, {'.', "111010100"}, {'/', "111101000"},
    {'0', "11100000"}, {'1', "11110000"}, {'2', "101000000"},
    {'3', "101010100"}, {'4', "101110100"}, {'5', "101100000"},
    {'6', "101101100"}, {'7', "110100000"}, {'8', "110000000"},
    {'9', "110101100"}, {':', "111101100"}, {';', "111111000"},
    {'<', "1011000000"}, {'=', "111011100"}, {'>', "1010111100"},
    {'?', "111010000"}, {'@', "1010000000"},
    {'A', "10111100"}, {'B', "100000000"}, {'C', "11010100"},
    {'D', "11011100"}, {'E', "10111000"}, {'F', "11111000"},
    {'G', "101010000"}, {'H', "101011000"}, {'I', "11000000"},
    {'J', "110110100"}, {'K', "101111100"}, {'L', "11110100"},
    {'M', "11101000"}, {'N', "11111100"}, {'O', "11010000"},
    {'P', "11101100"}, {'Q', "110110000"}, {'R', "11011000"},
    {'S', "10110100"}, {'T', "10110000"}, {'U', "101011100"},
    {'V', "110101000"}, {'W', "101101000"}, {'X', "101110000"},
    {'Y', "101111000"}, {'Z', "110111000"},
    {'[', "1011101000"}, {'\\', "1011010000"}, {']', "1011101100"},
    {'^', "1011010100"}, {'_', "1010110000"}, {'`', "1010101100"},
    {'a', "10100"}, {'b', "1100000"}, {'c', "111000"},
    {'d', "110100"}, {'e', "1000"}, {'f', "1010000"},
    {'g', "1011000"}, {'h', "110000"}, {'i', "11000"},
    {'j', "10000000"}, {'k', "1110000"}, {'l', "101100"},
    {'m', "1000000"}, {'n', "11100"}, {'o', "10000"},
    {'p', "1010100"}, {'q', "1111000"}, {'r', "100000"},
    {'s', "101000"}, {'t', "1100"}, {'u', "111100"},
    {'v', "1101100"}, {'w', "1101000"}, {'x', "1110100"},
    {'y', "1011100"}, {'z', "1111100"},
    {'{', "1011011100"}, {'|', "1010111000"}, {'}', "1011100000"},
    {'~', "1011110000"}
}};

inline constexpr std::string_view kCarriageReturnCode = "10101100";
inline constexpr std::string_view kBackspaceCode = "10101000";
inline constexpr std::string_view kLineFeedCode = "11110100000";
inline constexpr std::string_view kNullCode = "11101011100";
inline constexpr std::string_view kStartTextCode = "11101101000";
inline constexpr std::string_view kEndTextCode = "11101110000";

inline bool varicode(char character, std::string_view& bits) {
    if (character == '\b') {
        bits = kBackspaceCode;
        return true;
    }
    if (character == '\r') {
        bits = kCarriageReturnCode;
        return true;
    }
    if (character == '\n') {
        bits = kLineFeedCode;
        return true;
    }
    for (const auto& entry : kVaricode) {
        if (entry.character == character) {
            bits = entry.bits;
            return true;
        }
    }
    return false;
}

inline unsigned int parity(std::uint8_t value) {
    value ^= static_cast<std::uint8_t>(value >> 4);
    value ^= static_cast<std::uint8_t>(value >> 2);
    value ^= static_cast<std::uint8_t>(value >> 1);
    return value & 1U;
}

inline std::array<unsigned int, 2> convolutionalBits(
        std::uint8_t& state, unsigned int bit) {
    const std::uint8_t reg = static_cast<std::uint8_t>(
        ((state << 1) | (bit & 1U)) & 0x7fU);
    state = static_cast<std::uint8_t>(reg & 0x3fU);
    return {parity(static_cast<std::uint8_t>(reg & 0x6dU)),
            parity(static_cast<std::uint8_t>(reg & 0x4fU))};
}

inline unsigned int mfskToneFromSymbol(unsigned int value) {
    unsigned int tone = value;
    for (unsigned int shift = value >> 1; shift != 0; shift >>= 1) {
        tone ^= shift;
    }
    return tone;
}

inline unsigned int mfskSymbolFromTone(unsigned int tone) {
    return tone ^ (tone >> 1);
}

class DiagonalInterleaver {
public:
    explicit DiagonalInterleaver(bool reverse) : reverse_(reverse) {}

    unsigned int process(unsigned int symbol) {
        std::array<unsigned int, 4> bits{};
        for (unsigned int row = 0; row < bits.size(); ++row) {
            bits[row] = (symbol >> (3U - row)) & 1U;
        }
        for (auto& stage : stages_) {
            for (unsigned int row = 0; row < bits.size(); ++row) {
                for (unsigned int column = 0; column + 1 < bits.size();
                     ++column) {
                    stage[row][column] = stage[row][column + 1];
                }
                stage[row][bits.size() - 1] = bits[row];
            }
            for (unsigned int row = 0; row < bits.size(); ++row) {
                const unsigned int column = reverse_ ? row : 3U - row;
                bits[row] = stage[row][column];
            }
        }
        unsigned int result = 0;
        for (const unsigned int bit : bits) {
            result = (result << 1) | bit;
        }
        return result;
    }

    std::array<float, 4> processSoft(std::array<float, 4> bits) {
        for (auto& stage : softStages_) {
            for (unsigned int row = 0; row < bits.size(); ++row) {
                for (unsigned int column = 0; column + 1 < bits.size();
                     ++column) {
                    stage[row][column] = stage[row][column + 1];
                }
                stage[row][bits.size() - 1] = bits[row];
            }
            for (unsigned int row = 0; row < bits.size(); ++row) {
                const unsigned int column = reverse_ ? row : 3U - row;
                bits[row] = stage[row][column];
            }
        }
        return bits;
    }

private:
    bool reverse_;
    std::array<std::array<std::array<unsigned int, 4>, 4>,
               kInterleaverDepth> stages_{};
    std::array<std::array<std::array<float, 4>, 4>,
               kInterleaverDepth> softStages_{};
};

class ViterbiDecoder {
public:
    bool process(float first, float second,
                 unsigned int& decodedBit) {
        constexpr unsigned int kStates = 64;
        constexpr unsigned int kTraceback = 45;
        constexpr float kInfinity = std::numeric_limits<float>::max() / 4.0F;

        std::array<float, kStates> nextMetrics;
        nextMetrics.fill(kInfinity);
        std::array<std::uint8_t, kStates> predecessors{};
        for (unsigned int state = 0; state < kStates; ++state) {
            if (metrics_[state] == kInfinity) {
                continue;
            }
            for (unsigned int bit = 0; bit < 2; ++bit) {
                std::uint8_t encoderState = static_cast<std::uint8_t>(state);
                const auto expected = convolutionalBits(encoderState, bit);
                const unsigned int nextState = encoderState;
                const float cost =
                    (expected[0] == 0
                        ? std::max(0.0F, first) : std::max(0.0F, -first))
                    + (expected[1] == 0
                        ? std::max(0.0F, second) : std::max(0.0F, -second));
                const float candidate = metrics_[state] + cost;
                if (candidate < nextMetrics[nextState]) {
                    nextMetrics[nextState] = candidate;
                    predecessors[nextState] = static_cast<std::uint8_t>(state);
                }
            }
        }
        const float minimum = *std::min_element(
            nextMetrics.begin(), nextMetrics.end());
        lastCost_ = minimum;
        for (auto& metric : nextMetrics) {
            metric -= minimum;
        }
        metrics_ = nextMetrics;
        history_.push_back(predecessors);
        if (history_.size() < kTraceback) {
            return false;
        }

        unsigned int state = static_cast<unsigned int>(
            std::min_element(metrics_.begin(), metrics_.end())
                - metrics_.begin());
        for (std::size_t index = history_.size(); index-- > 0;) {
            const unsigned int inputBit = state & 1U;
            state = history_[index][state];
            if (index == 0) {
                decodedBit = inputBit;
            }
        }
        history_.pop_front();
        return true;
    }

    bool process(unsigned int first, unsigned int second,
                 unsigned int& decodedBit) {
        return process(first == 0 ? -1.0F : 1.0F,
                       second == 0 ? -1.0F : 1.0F, decodedBit);
    }

    void reset() {
        metrics_.fill(std::numeric_limits<float>::max() / 4.0F);
        metrics_[0] = 0;
        history_.clear();
        lastCost_ = 0.0F;
    }

    float lastCost() const { return lastCost_; }

    ViterbiDecoder() {
        reset();
    }

private:
    std::array<float, 64> metrics_{};
    std::deque<std::array<std::uint8_t, 64>> history_;
    float lastCost_ = 0.0F;
};

}  // namespace rtty::modems::mfsk

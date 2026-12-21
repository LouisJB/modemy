#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rtty::modems::mt63 {

constexpr std::size_t kCarriers = 64;
constexpr double kBandwidth = 1000.0;
constexpr double kBaudRate = 10.0;

inline std::size_t delay(std::size_t carrier) {
    return (64 - (carrier * (carrier + 1) / 2) % 64) % 64;
}

inline int chip(std::uint8_t code, std::size_t carrier) {
    unsigned int bits = (code & 63U) & static_cast<unsigned int>(63 - carrier);
    unsigned int parity = 0;
    while (bits != 0) {
        parity ^= bits & 1U;
        bits >>= 1U;
    }
    return ((parity != 0) != ((code & 64U) != 0)) ? -1 : 1;
}

// Pulse shape adapted from sdrkit's MIT-licensed MT63 implementation.
// Copyright (c) 2026 Thomas Rizos. See third_party/sdrkit-MIT-LICENSE.
inline double pulse(double position) {
    constexpr double pi = 3.14159265358979323846;
    const double x = position - 256.0;
    if (std::abs(x) >= 256.0) return 0.0;
    return std::exp(-0.5 * (x / 80.0) * (x / 80.0)) * std::cos(pi * x / 512.0);
}

}  // namespace rtty::modems::mt63

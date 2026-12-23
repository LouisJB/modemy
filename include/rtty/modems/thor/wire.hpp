#pragma once

#include "rtty/modems/mfsk/wire.hpp"

#include <cstddef>

namespace rtty::modems::thor {

inline constexpr double kBaudRate = 15.625;
inline constexpr double kToneSpacing = 15.625;
inline constexpr std::size_t kToneCount = 18;
inline constexpr double kBandwidth = 281.25;
inline constexpr double kHalfSpan = 140.625;
using Parameters = mfsk::Parameters;
inline constexpr Parameters kThor16Parameters{kBaudRate, kToneSpacing};
inline constexpr Parameters kThor22Parameters{11025.0 / 512.0, 11025.0 / 512.0};

inline unsigned int toneFromSymbol(unsigned int previousTone,
                                   unsigned int symbol) {
    return (previousTone + 2U + symbol) % kToneCount;
}

inline unsigned int symbolFromTone(unsigned int previousTone,
                                   unsigned int tone) {
    return (tone + kToneCount - previousTone + kToneCount - 2U)
        % kToneCount;
}

}  // namespace rtty::modems::thor

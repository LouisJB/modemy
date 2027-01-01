#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace rtty::modems::wspr {

constexpr int kSymbolCount = 162;
constexpr double kToneSpacing = 12000.0 / 8192.0;
constexpr char kSync[] =
    "110000001000111000100101111000000010010100000010110011010001101000"
    "011010101010010010110001101010001000001001001110110011010001110000"
    "010100110000000110101100011000";
static_assert(sizeof(kSync) == kSymbolCount + 1);

bool encode(const std::string& callsign, const std::string& grid, int dbm,
            std::array<std::uint8_t, kSymbolCount>& tones, std::string& error);

}  // namespace rtty::modems::wspr

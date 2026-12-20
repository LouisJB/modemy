#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace rtty::tui {

inline constexpr std::array<short, 24> kWaterfallPalette256 = {
    16, 17, 18, 19, 20, 21, 27, 33, 39, 45, 51, 50,
    49, 48, 47, 46, 82, 118, 154, 190, 226, 214, 196, 231
};

struct WaterfallCell {
    char glyph;
    std::size_t intensity;
};

inline WaterfallCell waterfallCell(float decibels, float floorDb = -90.0F,
                                   float ceilingDb = -15.0F) {
    constexpr char levels[] = " .:-=+*#%@";
    const float range = std::max(1.0F, ceilingDb - floorDb);
    const float normalized = std::clamp((decibels - floorDb) / range, 0.0F, 1.0F);
    const auto intensity = static_cast<std::size_t>(
        normalized * static_cast<float>(kWaterfallPalette256.size() - 1));
    const auto glyph = static_cast<std::size_t>(normalized * 9.0F);
    return {levels[glyph], intensity};
}

}  // namespace rtty::tui

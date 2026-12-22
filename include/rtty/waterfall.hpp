#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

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

inline std::size_t waterfallShade(std::size_t intensity) {
    const auto maximum = kWaterfallPalette256.size() - 1;
    return (std::min(intensity, maximum) * 4 + maximum / 2) / maximum;
}

inline wchar_t waterfallShadeGlyph(std::size_t intensity) {
    constexpr wchar_t levels[] = L" \u2591\u2592\u2593\u2588";
    return levels[waterfallShade(intensity)];
}

inline char waterfallAsciiShade(std::size_t intensity) {
    constexpr char levels[] = " .oO#";
    return levels[waterfallShade(intensity)];
}

inline std::vector<bool> waterfallPeakColumns(const std::vector<float>& levels,
                                               float floorDb) {
    std::vector<bool> peaks(levels.size(), false);
    for (std::size_t i = 1; i + 1 < levels.size(); ++i) {
        const float left = levels[i - 1];
        const float peak = levels[i];
        const float right = levels[i + 1];
        if (peak >= floorDb + 12.0F && peak >= left && peak >= right
                && (peak - left >= 2.0F || peak - right >= 2.0F)) {
            peaks[i] = true;
        }
    }
    return peaks;
}

}  // namespace rtty::tui

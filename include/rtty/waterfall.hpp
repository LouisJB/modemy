#pragma once

#include <algorithm>

namespace rtty::tui {

enum class WaterfallColor {
    Cyan,
    Green,
    Yellow,
    Red
};

struct WaterfallCell {
    char glyph;
    WaterfallColor color;
};

inline WaterfallCell waterfallCell(float decibels) {
    constexpr char levels[] = " .:-=+*#%@";
    constexpr WaterfallColor colors[] = {
        WaterfallColor::Cyan, WaterfallColor::Cyan, WaterfallColor::Cyan,
        WaterfallColor::Green, WaterfallColor::Green, WaterfallColor::Green,
        WaterfallColor::Yellow, WaterfallColor::Yellow,
        WaterfallColor::Red, WaterfallColor::Red
    };
    const int level = static_cast<int>(
        std::clamp((decibels + 75.0F) * 9.0F / 60.0F, 0.0F, 9.0F));
    return {levels[level], colors[level]};
}

}  // namespace rtty::tui

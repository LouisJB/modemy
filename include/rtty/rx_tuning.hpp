#pragma once

#include <curses.h>

#include <array>
#include <utility>

namespace rtty::tui {

constexpr int kControlLeft = 0x1000;
constexpr int kControlRight = 0x1001;

inline bool defineModifiedTuningKeys() {
    const std::array<std::pair<const char*, int>, 4> bindings = {{
        {"\033[1;2D", KEY_SLEFT}, {"\033[1;2C", KEY_SRIGHT},
        {"\033[1;5D", kControlLeft}, {"\033[1;5C", kControlRight}
    }};
    bool available = true;
    for (const auto& binding : bindings) {
        if (define_key(binding.first, binding.second) == ERR) {
            available = false;
        }
    }
    return available;
}

inline int tuningStep(int key) {
    switch (key) {
    case KEY_LEFT:
    case KEY_F(7):
        return -10;
    case KEY_RIGHT:
    case KEY_F(8):
        return 10;
    case KEY_SLEFT:
        return -1;
    case KEY_SRIGHT:
        return 1;
    case kControlLeft:
        return -100;
    case kControlRight:
        return 100;
    default:
        return 0;
    }
}

}  // namespace rtty::tui

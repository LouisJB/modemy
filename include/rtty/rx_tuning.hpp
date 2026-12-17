#pragma once

#include <curses.h>

namespace rtty::tui {

constexpr int kControlLeft = 0x1000;
constexpr int kControlRight = 0x1001;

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

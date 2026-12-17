#include "rtty/rx_tuning.hpp"

#include <array>
#include <iostream>
#include <utility>

int main() {
    const std::array<std::pair<int, int>, 11> cases = {{
        {KEY_LEFT, -10},
        {KEY_RIGHT, 10},
        {KEY_SLEFT, -1},
        {KEY_SRIGHT, 1},
        {rtty::tui::kControlLeft, -100},
        {rtty::tui::kControlRight, 100},
        {KEY_F(7), -10},
        {KEY_F(8), 10},
        {KEY_UP, 0},
        {KEY_F(10), 0},
        {ERR, 0}
    }};
    for (const auto& test : cases) {
        if (rtty::tui::tuningStep(test.first) != test.second) {
            std::cerr << "Incorrect tuning step for key " << test.first << '\n';
            return 1;
        }
    }
    return 0;
}

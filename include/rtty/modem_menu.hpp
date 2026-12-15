#pragma once

#include <curses.h>

#include <algorithm>
#include <string>
#include <vector>

namespace rtty::tui {

inline int chooseModem(const std::vector<std::string>& modems, int selected) {
    if (modems.empty()) {
        return -1;
    }

    std::size_t selectedPosition = selected >= 0
            && static_cast<std::size_t>(selected) < modems.size()
        ? static_cast<std::size_t>(selected) : 0;
    keypad(stdscr, TRUE);
    timeout(-1);
    for (;;) {
        erase();
        mvaddstr(0, 2, "Select modem");
        mvaddstr(1, 2, "Up/Down to move, Enter to select, Esc to cancel");
        int rows;
        int columns;
        getmaxyx(stdscr, rows, columns);
        const int visibleRows = std::max(1, rows - 5);
        const std::size_t first = selectedPosition >=
                static_cast<std::size_t>(visibleRows)
            ? selectedPosition - static_cast<std::size_t>(visibleRows) + 1
            : 0;

        for (int row = 0; row < visibleRows; ++row) {
            const std::size_t position = first + static_cast<std::size_t>(row);
            if (position >= modems.size()) {
                break;
            }
            if (position == selectedPosition) {
                attron(A_REVERSE);
            }
            mvaddnstr(row + 3, 2, modems[position].c_str(),
                      std::max(0, columns - 4));
            if (position == selectedPosition) {
                attroff(A_REVERSE);
            }
        }
        if (modems.size() == 1) {
            mvaddstr(std::min(rows - 1, visibleRows + 3), 2,
                     "Only this modem is currently available");
        }
        refresh();

        const int key = getch();
        if (key == KEY_UP) {
            selectedPosition = selectedPosition == 0
                ? modems.size() - 1 : selectedPosition - 1;
        } else if (key == KEY_DOWN) {
            selectedPosition = (selectedPosition + 1) % modems.size();
        } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
            timeout(100);
            return static_cast<int>(selectedPosition);
        } else if (key == 27) {
            timeout(100);
            return -1;
        }
    }
}

}  // namespace rtty::tui

#pragma once

#include <curses.h>

#include <algorithm>
#include <optional>
#include <string>

namespace rtty::tui {

inline std::optional<std::string> promptPath(const char* title) {
    std::string path;
    timeout(-1);
    curs_set(1);
    for (;;) {
        erase();
        int rows;
        int columns;
        getmaxyx(stdscr, rows, columns);
        (void)rows;
        mvaddnstr(0, 2, title, std::max(0, columns - 4));
        mvaddnstr(1, 2, "Enter to confirm, Esc to cancel, Ctrl+U to clear",
                  std::max(0, columns - 4));
        const auto width = static_cast<std::size_t>(std::max(1, columns - 4));
        const auto start = path.size() >= width ? path.size() - width + 1 : 0;
        mvaddnstr(3, 2, path.c_str() + start, static_cast<int>(width));
        move(3, 2 + static_cast<int>(path.size() - start));
        refresh();
        const int key = getch();
        if (key == 27 || key == '\n' || key == '\r' || key == KEY_ENTER) {
            timeout(100);
            curs_set(0);
            if (key == 27 || path.empty()) return std::nullopt;
            return path;
        }
        if (key == 21) path.clear();
        else if ((key == KEY_BACKSPACE || key == 127 || key == 8) && !path.empty())
            path.pop_back();
        else if (key >= 32 && key <= 126 && path.size() < 4096)
            path.push_back(static_cast<char>(key));
    }
}

}  // namespace rtty::tui

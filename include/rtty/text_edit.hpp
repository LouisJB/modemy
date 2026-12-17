#pragma once

#include <string>

namespace rtty {

inline bool erasePreviousCharacter(std::string& text) {
    if (text.empty() || text.back() == '\n' || text.back() == '\r') {
        return false;
    }
    text.pop_back();
    return true;
}

}  // namespace rtty

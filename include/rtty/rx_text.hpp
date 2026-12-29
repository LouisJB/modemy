#pragma once

#include "rtty/flrig.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rtty::tui {

enum class RxMarker { None, Ft8, Rsid };

struct RxTextCell {
    char character;
    RxMarker marker;
    bool ownCallsign = false;
};

inline bool isCallsignCharacter(char character) {
    const auto value = static_cast<unsigned char>(character);
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z')
        || (value >= '0' && value <= '9');
}

inline std::vector<bool> ownCallsignCharacters(std::string_view text,
                                                std::string_view callSign) {
    std::vector<bool> matches(text.size(), false);
    if (callSign.empty() || callSign.size() > text.size()) return matches;
    const auto equalIgnoringCase = [](char left, char right) {
        const auto fold = [](char character) {
            return character >= 'a' && character <= 'z'
                ? static_cast<char>(character - 'a' + 'A') : character;
        };
        return fold(left) == fold(right);
    };
    for (std::size_t start = 0; start + callSign.size() <= text.size(); ++start) {
        if ((start > 0 && isCallsignCharacter(text[start - 1]))
                || (start + callSign.size() < text.size()
                    && isCallsignCharacter(text[start + callSign.size()]))) {
            continue;
        }
        if (!std::equal(callSign.begin(), callSign.end(), text.begin() + start,
                        equalIgnoringCase)) {
            continue;
        }
        std::fill(matches.begin() + start,
                  matches.begin() + start + callSign.size(), true);
        start += callSign.size() - 1;
    }
    return matches;
}

inline RxMarker rxMarker(std::string_view text) {
    if (text.size() < 3 || text.front() != '[' || text.back() != ']'
            || text.find_first_of("\r\n") != std::string_view::npos) {
        return RxMarker::None;
    }
    if (text.substr(0, 13) == "[RSID found: "
            && text.size() > 17
            && text.substr(text.size() - 4) == " Hz]") {
        return RxMarker::Rsid;
    }
    const auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
    if (text.size() >= 18 && digit(text[1]) && digit(text[2]) && text[3] == ':'
            && digit(text[4]) && digit(text[5]) && text[6] == ':'
            && digit(text[7]) && digit(text[8])) {
        const bool fractional = text.substr(9, 2) == ".5";
        const auto suffix = text.substr(fractional ? 11 : 9);
        if (fractional && suffix.substr(0, 8) != " UTC FT4") return RxMarker::None;
        std::size_t modeLength = 0;
        if (suffix.substr(0, 8) == " UTC FT8" || suffix.substr(0, 8) == " UTC FT4") {
            modeLength = 8;
        } else if (suffix.substr(0, 11) == " UTC WSPR-2") {
            modeLength = 11;
        }
        if (modeLength != 0) {
            auto rest = suffix.substr(modeLength);
            if (rest == "]") return RxMarker::Ft8;
            const std::string_view prefix = rest.substr(0, 7) == " VFO A "
                ? " VFO A " : rest.substr(0, 7) == " VFO B "
                ? " VFO B " : " VFO CFG ";
            if (rest.substr(0, prefix.size()) == prefix) {
                rest.remove_prefix(prefix.size());
                if (rest.substr(0, 3) == "N/A") {
                    rest.remove_prefix(3);
                } else {
                    if (rest.substr(0, 4) == "NOW ") rest.remove_prefix(4);
                    constexpr std::string_view ending = " MHz";
                    const auto frequencyEnd = rest.find(ending);
                    if (frequencyEnd == std::string_view::npos) return RxMarker::None;
                    const auto frequency = rest.substr(0, frequencyEnd);
                    const auto decimal = frequency.find('.');
                    if (decimal == std::string_view::npos || decimal == 0
                            || frequency.size() - decimal - 1 != 6
                            || !std::all_of(frequency.begin(), frequency.begin() + decimal, digit)
                            || !std::all_of(frequency.begin() + decimal + 1, frequency.end(), digit))
                        return RxMarker::None;
                    rest.remove_prefix(frequencyEnd + ending.size());
                }
            }
            if (rest == "]") return RxMarker::Ft8;
            constexpr std::string_view countPrefix = " (last decodes: ";
            if (modeLength == 8 && rest.substr(0, countPrefix.size()) == countPrefix
                    && rest.size() > countPrefix.size() + 2
                    && rest.substr(rest.size() - 2) == ")]"
                    && std::all_of(rest.begin() + countPrefix.size(), rest.end() - 2, digit))
                return RxMarker::Ft8;
        }
    }
    if (text.size() > 5 && text.substr(text.size() - 4) == " Hz]"
            && std::all_of(text.begin() + 1, text.end() - 4, digit)) {
        return RxMarker::Ft8;
    }
    return RxMarker::None;
}

inline void appendConfiguredVfoToSlotHeader(std::string& text, std::uint64_t dialHz,
                                            bool flrig = false,
                                            FlrigVfoId vfo = FlrigVfoId::A,
                                            bool currentFrequency = false) {
    if (text.empty() || text.back() != ']') return;
    const auto start = text.rfind('[');
    if (start == std::string::npos || (start != 0 && text[start - 1] != '\n')) return;
    const std::string_view header(text.data() + start, text.size() - start);
    if (header.size() < 10) return;
    const auto suffix = header.substr(header.substr(9, 2) == ".5" ? 11 : 9);
    if ((suffix.substr(0, 8) != " UTC FT8"
            && suffix.substr(0, 8) != " UTC FT4"
            && suffix.substr(0, 11) != " UTC WSPR-2")
            || rxMarker(header) != RxMarker::Ft8
            || header.find(" VFO CFG ") != std::string_view::npos
            || header.find(" VFO A ") != std::string_view::npos
            || header.find(" VFO B ") != std::string_view::npos) return;
    std::string label = flrig
        ? (vfo == FlrigVfoId::A ? " VFO A " : " VFO B ") : " VFO CFG ";
    if (dialHz == 0) {
        label += "N/A";
    } else {
        if (currentFrequency) label += "NOW ";
        const auto fractional = std::to_string(dialHz % 1000000);
        label += std::to_string(dialHz / 1000000)
            + "." + std::string(6 - fractional.size(), '0') + fractional + " MHz";
    }
    const auto count = header.find(" (last decodes: ");
    text.insert(count == std::string_view::npos ? text.size() - 1 : start + count, label);
}

inline std::vector<std::vector<RxTextCell>> wrappedRxLines(
        std::string_view text, std::size_t viewEnd, bool cursor, int width,
        std::string_view ownCallSign = {}) {
    std::vector<std::vector<RxTextCell>> lines(1);
    if (width <= 0) {
        return lines;
    }
    viewEnd = std::min(viewEnd, text.size());
    const auto ownCallsign = ownCallsignCharacters(text, ownCallSign);
    RxMarker marker = RxMarker::None;
    std::size_t markerEnd = 0;
    const auto append = [&](char ch, RxMarker cellMarker, bool ownCallsignCell) {
        if (ch == '\n') {
            lines.emplace_back();
        } else if (ch != '\r') {
            if (lines.back().size() >= static_cast<std::size_t>(width)) {
                lines.emplace_back();
            }
            lines.back().push_back({ch, cellMarker, ownCallsignCell});
        }
    };
    for (std::size_t i = 0; i < viewEnd; ++i) {
        if (i == markerEnd) {
            marker = RxMarker::None;
        }
        if (marker == RxMarker::None && text[i] == '[') {
            const auto end = text.find_first_of("[]\r\n", i + 1);
            if (end != std::string_view::npos && text[end] == ']') {
                marker = rxMarker(text.substr(i, end - i + 1));
                if (marker != RxMarker::None) {
                    markerEnd = end + 1;
                }
            }
        }
        append(text[i], marker, ownCallsign[i]);
    }
    if (cursor) {
        append('|', RxMarker::None, false);
    }
    return lines;
}

}  // namespace rtty::tui

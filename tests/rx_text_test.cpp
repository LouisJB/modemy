#include "rtty/rx_text.hpp"

#include <iostream>
#include <string>

int main() {
    using rtty::tui::RxMarker;
    struct Case {
        const char* text;
        RxMarker marker;
    };
    const Case cases[] = {
        {"[12:34:56 UTC FT8]", RxMarker::Ft8},
        {"[12:34:56 UTC WSPR-2]", RxMarker::Ft8},
        {"[1234 Hz]", RxMarker::Ft8},
        {"[RSID found: MFSK16 @ 2215.4 Hz]", RxMarker::Rsid},
        {"[12:34:56 UTC FT9]", RxMarker::None},
        {"[1234 kHz]", RxMarker::None},
        {"[RSID found: MFSK16\n @ 2215.4 Hz]", RxMarker::None},
        {"[other text]", RxMarker::None}
    };
    for (const auto& test : cases) {
        if (rtty::tui::rxMarker(test.text) != test.marker) {
            std::cerr << "Incorrect marker classification: " << test.text << '\n';
            return 1;
        }
    }

    const std::string text = "A[1234 Hz]B\n[RSID found: MFSK16 @ 2215.4 Hz]C";
    const auto lines = rtty::tui::wrappedRxLines(text, text.size(), true, 5);
    std::string reconstructed;
    std::size_t offset = 0;
    for (const auto& line : lines) {
        for (const auto& cell : line) {
            while (offset < text.size() && text[offset] == '\n') {
                reconstructed += text[offset++];
            }
            const RxMarker expected = offset >= 1 && offset < 10 ? RxMarker::Ft8
                : offset >= 12 && offset < text.size() - 1 ? RxMarker::Rsid
                : RxMarker::None;
            if (cell.marker != expected) {
                std::cerr << "Incorrect marker after wrapping at offset " << offset << '\n';
                return 1;
            }
            reconstructed += cell.character;
            ++offset;
        }
    }
    if (reconstructed != text + "|") {
        std::cerr << "Wrapped text or cursor changed\n";
        return 1;
    }
    const auto partial = rtty::tui::wrappedRxLines(text, 5, false, 20);
    if (partial[0].size() != 5 || partial[0].back().marker != RxMarker::Ft8) {
        std::cerr << "Scrollback lost the style of a partially visible marker\n";
        return 1;
    }
    return 0;
}

#include "rtty/rx_text.hpp"

#include <algorithm>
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
        {"[12:34:07.5 UTC FT4]", RxMarker::Ft8},
        {"[12:34:15 UTC FT4 VFO A 14.080000 MHz (last decodes: 1)]", RxMarker::Ft8},
        {"[12:34:56 UTC WSPR-2]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 VFO CFG 14.074000 MHz]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 VFO CFG N/A]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 VFO A 14.074000 MHz]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 VFO A NOW 14.074000 MHz]", RxMarker::Ft8},
        {"[12:34:56 UTC FT4 VFO B N/A (last decodes: 0)]", RxMarker::Ft8},
        {"[12:34:56 UTC WSPR-2 VFO B 7.040000 MHz]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 (last decodes: 0)]", RxMarker::Ft8},
        {"[12:34:56 UTC FT8 VFO CFG 14.074000 MHz (last decodes: 12)]", RxMarker::Ft8},
        {"[12:34:56 UTC WSPR-2 VFO CFG 14.095600 MHz]", RxMarker::Ft8},
        {"[1234 Hz]", RxMarker::Ft8},
        {"[RSID found: MFSK16 @ 2215.4 Hz]", RxMarker::Rsid},
        {"[12:34:56 UTC FT9]", RxMarker::None},
        {"[12:34:56.5 UTC FT8]", RxMarker::None},
        {"[12:34:56 UTC FT8 VFO CFG 14.074 MHz]", RxMarker::None},
        {"[12:34:56 UTC FT8 (last decodes: -1)]", RxMarker::None},
        {"[12:34:56 UTC FT8 (last decodes: )]", RxMarker::None},
        {"[12:34:56 UTC WSPR-2 (last decodes: 1)]", RxMarker::None},
        {"[12:34:56 UTC WSPR-2 VFO CFG 14.x95600 MHz]", RxMarker::None},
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

    std::string slotText = "[12:34:56 UTC FT8]";
    rtty::tui::appendConfiguredVfoToSlotHeader(slotText, 0);
    rtty::tui::appendConfiguredVfoToSlotHeader(slotText, 0);
    if (slotText != "[12:34:56 UTC FT8 VFO CFG N/A]"
            || rtty::tui::rxMarker(slotText) != RxMarker::Ft8) {
        std::cerr << "Unavailable configured VFO was not shown in the slot header\n";
        return 1;
    }
    std::string unavailableRig = "[12:34:56 UTC FT8 (last decodes: 2)]";
    rtty::tui::appendConfiguredVfoToSlotHeader(
        unavailableRig, 0, true, rtty::FlrigVfoId::B);
    if (unavailableRig != "[12:34:56 UTC FT8 VFO B N/A (last decodes: 2)]"
            || rtty::tui::rxMarker(unavailableRig) != RxMarker::Ft8) {
        std::cerr << "Unavailable flrig VFO was not identified in the slot header\n";
        return 1;
    }
    std::string currentRig = "[12:34:56 UTC FT8]";
    rtty::tui::appendConfiguredVfoToSlotHeader(
        currentRig, 14074000, true, rtty::FlrigVfoId::A, true);
    if (currentRig != "[12:34:56 UTC FT8 VFO A NOW 14.074000 MHz]"
            || rtty::tui::rxMarker(currentRig) != RxMarker::Ft8) {
        std::cerr << "Current flrig VFO fallback was not identified in the slot header\n";
        return 1;
    }
    slotText = "[12:34:56 UTC FT8]";
    rtty::tui::appendConfiguredVfoToSlotHeader(slotText, 14074000);
    rtty::tui::appendConfiguredVfoToSlotHeader(slotText, 14074000);
    slotText += "\n[1000 Hz] CQ W1ABC FN42\n[12:36:00 UTC WSPR-2]";
    rtty::tui::appendConfiguredVfoToSlotHeader(slotText, 14095600);
    if (slotText != "[12:34:56 UTC FT8 VFO CFG 14.074000 MHz]"
                    "\n[1000 Hz] CQ W1ABC FN42"
                    "\n[12:36:00 UTC WSPR-2 VFO CFG 14.095600 MHz]") {
        std::cerr << "Configured VFO was not added to both slot headers\n";
        return 1;
    }
    std::string otherText = "[1000 Hz]";
    rtty::tui::appendConfiguredVfoToSlotHeader(otherText, 14074000);
    if (otherText != "[1000 Hz]") {
        std::cerr << "Audio-frequency marker was changed\n";
        return 1;
    }
    std::string ft4 = "[00:00:07.5 UTC FT4 (last decodes: 2)]";
    rtty::tui::appendConfiguredVfoToSlotHeader(ft4, 14080000, true, rtty::FlrigVfoId::B);
    if (ft4 != "[00:00:07.5 UTC FT4 VFO B 14.080000 MHz (last decodes: 2)]"
            || rtty::tui::rxMarker(ft4) != RxMarker::Ft8) {
        std::cerr << "FT4 slot marker was not formatted correctly\n";
        return 1;
    }
    std::string fractional = "[00:00:00 UTC FT8]";
    rtty::tui::appendConfiguredVfoToSlotHeader(fractional, 1836601);
    if (fractional != "[00:00:00 UTC FT8 VFO CFG 1.836601 MHz]") {
        std::cerr << "Configured VFO lost frequency precision\n";
        return 1;
    }
    std::string live = "[00:00:00 UTC FT8]";
    rtty::tui::appendConfiguredVfoToSlotHeader(live, 14074000, true);
    rtty::tui::appendConfiguredVfoToSlotHeader(live, 14074000, true);
    if (live != "[00:00:00 UTC FT8 VFO A 14.074000 MHz]"
            || rtty::tui::rxMarker(live) != RxMarker::Ft8) {
        std::cerr << "Live VFO slot marker was not formatted correctly\n";
        return 1;
    }
    std::string liveB = "[00:00:00 UTC WSPR-2]";
    rtty::tui::appendConfiguredVfoToSlotHeader(liveB, 7040000, true, rtty::FlrigVfoId::B);
    if (liveB != "[00:00:00 UTC WSPR-2 VFO B 7.040000 MHz]"
            || rtty::tui::rxMarker(liveB) != RxMarker::Ft8) {
        std::cerr << "VFO B slot marker was not formatted correctly\n";
        return 1;
    }
    std::string counted = "[00:00:15 UTC FT8 (last decodes: 12)]";
    rtty::tui::appendConfiguredVfoToSlotHeader(counted, 14074000);
    rtty::tui::appendConfiguredVfoToSlotHeader(counted, 14074000);
    if (counted != "[00:00:15 UTC FT8 VFO CFG 14.074000 MHz (last decodes: 12)]") {
        std::cerr << "Configured VFO was not added to the counted header\n";
        return 1;
    }
    const auto countedLines = rtty::tui::wrappedRxLines(counted, counted.size(), false, 12);
    for (const auto& line : countedLines) {
        for (const auto& cell : line) {
            if (cell.marker != RxMarker::Ft8) {
                std::cerr << "Counted slot header lost its marker style\n";
                return 1;
            }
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
    const std::string callText = "CQ n1dq de W9XYZ; XN1DQ N1DQ/P";
    const auto callLines = rtty::tui::wrappedRxLines(
        callText, callText.size(), false, 12, "N1DQ");
    const auto isHighlighted = [&](std::size_t index) {
        std::size_t offset = 0;
        for (const auto& line : callLines) {
            if (index < offset + line.size()) return line[index - offset].ownCallsign;
            offset += line.size();
        }
        return false;
    };
    if (!isHighlighted(3) || !isHighlighted(6) || isHighlighted(7)
            || isHighlighted(20) || !isHighlighted(24)
            || !isHighlighted(25) || !isHighlighted(26) || !isHighlighted(27)
            || isHighlighted(28)) {
        std::cerr << "Own callsign matching failed across wrapped RX text\n";
        return 1;
    }
    const auto noCallsign = rtty::tui::wrappedRxLines(
        callText, callText.size(), false, 80);
    if (std::any_of(noCallsign.front().begin(), noCallsign.front().end(),
                    [](const auto& cell) { return cell.ownCallsign; })) {
        std::cerr << "RX text highlighted a callsign when none was configured\n";
        return 1;
    }
    const auto partial = rtty::tui::wrappedRxLines(text, 5, false, 20);
    if (partial[0].size() != 5 || partial[0].back().marker != RxMarker::Ft8) {
        std::cerr << "Scrollback lost the style of a partially visible marker\n";
        return 1;
    }
    const auto slotLines = rtty::tui::wrappedRxLines(slotText, slotText.size(), false, 12);
    if (slotLines.empty() || slotLines.front().front().marker != RxMarker::Ft8
            || slotLines[3].front().marker != RxMarker::Ft8) {
        std::cerr << "Configured slot header lost its marker while wrapping\n";
        return 1;
    }
    const std::string markedCall = "[12:34:56 UTC FT8]\nCQ N1DQ FN42\n"
        "[RSID found: MFSK16 @ 2215.4 Hz]";
    const auto markedCallLines = rtty::tui::wrappedRxLines(
        markedCall, markedCall.size(), false, 80, "N1DQ");
    if (markedCallLines[0][0].marker != RxMarker::Ft8
            || !markedCallLines[1][3].ownCallsign
            || markedCallLines[2][0].marker != RxMarker::Rsid
            || markedCallLines[2][0].ownCallsign) {
        std::cerr << "Callsign highlighting overrode FT8 or RSID marker styles\n";
        return 1;
    }
    return 0;
}

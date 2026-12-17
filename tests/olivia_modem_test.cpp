#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/olivia/transmit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {
constexpr double kRate = 48000;
constexpr double kCenter = 1500;

bool loopback(const std::string& message, std::size_t silence, double offset,
              double center = kCenter) {
    rtty::modems::olivia::TransmitModem tx(kRate, center);
    rtty::modems::olivia::ReceiveModem rx(kRate, center + offset);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    std::vector<float> prefix(silence, 0.0F);
    rx.process(prefix.data(), prefix.size());
    std::string error;
    for (char c : message) {
        if (!tx.enqueueCharacter(c, error)) {
            std::cerr << "Olivia rejected input: " << error << '\n';
            return false;
        }
    }
    tx.finishAfterQueue();
    std::array<float, 512> audio{};
    bool done = false;
    for (int i = 0; i < 20000 && !done; ++i) {
        done = tx.render(audio.data(), audio.size());
        rx.process(audio.data(), audio.size());
    }
    if (!done || decoded != message || tx.renderedCharacters() != message.size()) {
        std::cerr << "Olivia loopback expected \"" << message << "\", got \""
                  << decoded << "\", completed " << tx.renderedCharacters() << '\n';
        return false;
    }
    std::vector<float> silenceAfter(96000, 0.0F);
    rx.process(silenceAfter.data(), silenceAfter.size());
    if (decoded != message || rx.synchronized()) {
        std::cerr << "Olivia did not return to idle after silence\n";
        return false;
    }
    return true;
}

bool liveQueue() {
    rtty::modems::olivia::TransmitModem tx(kRate, kCenter);
    rtty::modems::olivia::ReceiveModem rx(kRate, kCenter);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    std::array<float, 512> audio{};
    for (int i = 0; i < 250; ++i) {
        tx.render(audio.data(), audio.size());
        rx.process(audio.data(), audio.size());
    }
    if (!decoded.empty()) {
        std::cerr << "Olivia emitted padding during idle\n";
        return false;
    }
    std::string error;
    for (char c : std::string("LIVE")) {
        if (!tx.enqueueCharacter(c, error)) {
            std::cerr << "Olivia live queue failed: " << error << '\n';
            return false;
        }
    }
    tx.finishAfterQueue();
    bool done = false;
    for (int i = 0; i < 2000 && !done; ++i) {
        done = tx.render(audio.data(), audio.size());
        rx.process(audio.data(), audio.size());
    }
    if (!done || decoded != "LIVE" || tx.renderedCharacters() != 4) {
        std::cerr << "Olivia live queue decoded \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool noiseDoesNotLock() {
    rtty::modems::olivia::ReceiveModem rx(kRate, kCenter);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    std::array<float, 512> audio{};
    std::uint32_t state = 0x12345678;
    for (int block = 0; block < 1000; ++block) {
        for (auto& sample : audio) {
            state = state * 1664525U + 1013904223U;
            sample = (static_cast<float>(state >> 16) / 32768.0F - 1.0F) * 0.1F;
        }
        rx.process(audio.data(), audio.size());
    }
    if (rx.synchronized() || !decoded.empty()) {
        std::cerr << "Olivia falsely acquired noise\n";
        return false;
    }
    return true;
}

bool progressAndStop() {
    rtty::modems::olivia::TransmitModem tx(kRate, kCenter);
    std::string error;
    if (!tx.enqueueCharacter('A', error) || !tx.enqueueCharacter('B', error)
            || !tx.enqueueCharacter('C', error)) {
        return false;
    }
    std::vector<float> audio(65 * 1536);
    tx.render(audio.data(), audio.size() - 1);
    if (tx.renderedCharacters() != 0) {
        std::cerr << "Olivia completed a block before its audio tail\n";
        return false;
    }
    tx.render(audio.data(), 1);
    if (tx.renderedCharacters() != 3 || !tx.enqueueCharacter('D', error)) {
        std::cerr << "Olivia did not complete the first block\n";
        return false;
    }
    tx.requestStop();
    tx.render(audio.data(), audio.size());
    if (tx.renderedCharacters() != 3) {
        std::cerr << "Olivia completed discarded text\n";
        return false;
    }
    rtty::modems::olivia::TransmitModem invalid(kRate, kCenter);
    return !invalid.enqueueCharacter('\b', error)
        && !invalid.enqueueCharacter(static_cast<char>(0xff), error);
}
}

int main() {
    return progressAndStop() && liveQueue() && noiseDoesNotLock()
        && loopback("A", 0, 0)
        && loopback("Hello, Olivia 8/250!\r\n", 1537, 2)
        && loopback("abcdefg", 900, -2)
        && loopback("High audio center", 2193, 0, 6000) ? 0 : 1;
}

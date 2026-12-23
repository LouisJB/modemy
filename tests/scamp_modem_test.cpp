#include "rtty/modems/scamp/modem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace rtty::modems::scamp;
constexpr double kSampleRate = 48000.0;
constexpr double kCenter = 1500.0;

bool testReferenceFrames() {
    // Golay values produced by RFBitBanger's zlib-licensed v0.91 encoder.
    constexpr std::array<std::pair<std::uint16_t, std::uint32_t>, 6> vectors{{
        {0x000, 0x21084210}, {0x03c, 0x1b75426c}, {0x7de, 0x18a5ddae},
        {0xaaa, 0x28b6294a}, {0xfff, 0x1ef7bdef}, {0x4ab, 0x1515d14b}
    }};
    for (const auto& entry : vectors) {
        if (encode(entry.first) != entry.second || decode(entry.second) != entry.first) {
            std::cerr << "SCAMP reference frame mismatch\n";
            return false;
        }
        const auto damaged = entry.second ^ (1U << 0) ^ (1U << 11) ^ (1U << 23);
        if (decode(damaged) != entry.first) {
            std::cerr << "SCAMP Golay failed to correct three errors\n";
            return false;
        }
        const auto uncorrectable = entry.second
            ^ (1U << 0) ^ (1U << 1) ^ (1U << 2) ^ (1U << 3);
        if (decode(uncorrectable)) {
            std::cerr << "SCAMP Golay accepted a four-bit error\n";
            return false;
        }
    }
    return true;
}

bool testLoopback(double offset, bool inverted, bool noisy,
                  double txRate = kSampleRate,
                  const std::string& input = "HELLO SCAMP 123.",
                  const std::string& expected = "HELLO SCAMP 123.",
                  bool dropout = false) {
    TransmitModem tx(txRate, kCenter);
    ReceiveModem rx(kSampleRate, kCenter + offset);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    std::string error;
    for (char c : input) {
        if (!tx.enqueueCharacter(c, error)) {
            std::cerr << error << '\n';
            return false;
        }
    }
    tx.finishAfterQueue();
    const std::vector<float> silence(1379);
    rx.process(silence.data(), silence.size());
    std::vector<float> audio(257);
    std::uint32_t random = 17;
    bool done = false;
    for (int i = 0; i < 10000 && !done; ++i) {
        done = tx.render(audio.data(), audio.size());
        for (auto& sample : audio) {
            const auto position = static_cast<std::size_t>(i) * audio.size()
                + static_cast<std::size_t>(&sample - audio.data());
            if (dropout && position >= 100 * 1440 && position < 102 * 1440)
                sample = 0.0F;
            if (inverted) {
                // Frequency inversion about the audio center.
                const double t = (static_cast<double>(i) * audio.size()
                                  + (&sample - audio.data())) / kSampleRate;
                sample *= static_cast<float>(2.0 * std::cos(4.0 * 3.14159265358979323846 * kCenter * t));
            }
            if (noisy) {
                random = random * 1664525U + 1013904223U;
                sample = sample * 0.5F + static_cast<float>(
                    (static_cast<double>(random) / 4294967295.0 - 0.5) * 0.2);
            }
        }
        rx.process(audio.data(), audio.size());
    }
    if (!done || decoded != expected || tx.renderedCharacters() != input.size()) {
        std::cerr << "SCAMP loopback offset " << offset << " got: " << decoded << '\n';
        return false;
    }
    return true;
}

bool testReferenceAudio() {
    constexpr std::array<std::uint32_t, 5> frames{{
        0x3fffffff, 0x3fffffd5, 0x3ed19d1e, 0x29772155, 0x1b75426c
    }};
    constexpr double pi = 3.14159265358979323846;
    constexpr std::size_t perBit = 1440;
    std::vector<float> signal(731, 0.0F);
    double phase = 0.0;
    for (const auto frame : frames) {
        for (int bit = 29; bit >= 0; --bit) {
            const double frequency = kCenter + (((frame >> bit) & 1U) ? kShift / 2 : -kShift / 2);
            for (std::size_t sample = 0; sample < perBit; ++sample) {
                signal.push_back(static_cast<float>(std::cos(phase)));
                phase += 2.0 * pi * frequency / kSampleRate;
                if (phase >= 2.0 * pi) phase -= 2.0 * pi;
            }
        }
    }
    ReceiveModem rx(kSampleRate, kCenter + 100);
    rx.setCenterFrequency(kCenter);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    rx.process(signal.data(), signal.size());
    if (decoded != "HE") {
        std::cerr << "SCAMP independent frame audio decoded: " << decoded << '\n';
        return false;
    }
    TransmitModem tx(kSampleRate, kCenter);
    std::string error;
    if (!tx.enqueueCharacter('H', error) || !tx.enqueueCharacter('E', error)) return false;
    tx.finishAfterQueue();
    std::vector<float> transmitted(signal.size() - 731);
    tx.render(transmitted.data(), transmitted.size());
    double squaredError = 0;
    for (std::size_t i = 0; i < transmitted.size(); ++i) {
        const double difference = transmitted[i] - signal[i + 731];
        squaredError += difference * difference;
    }
    if (std::sqrt(squaredError / transmitted.size()) > 1e-5) {
        std::cerr << "SCAMP TX differs from independent reference frames\n";
        return false;
    }
    return true;
}

bool testStop() {
    TransmitModem tx(kSampleRate, kCenter);
    std::string error;
    if (!tx.enqueueCharacter('X', error)) return false;
    std::vector<float> audio(1024);
    tx.render(audio.data(), audio.size());
    tx.requestStop();
    return tx.render(audio.data(), audio.size())
        && tx.renderedCharacters() == 0
        && std::all_of(audio.begin(), audio.end(), [](float v) { return v == 0.0F; });
}

bool testKeyboardIdle() {
    TransmitModem tx(kSampleRate, kCenter);
    ReceiveModem rx(kSampleRate, kCenter);
    std::string decoded;
    rx.setTextCallback([&](char c) { decoded += c; });
    std::string error;
    std::vector<float> audio(480);
    for (char c : std::string("ABA")) {
        if (!tx.enqueueCharacter(c, error)) return false;
        for (int block = 0; block < 400; ++block) {
            tx.render(audio.data(), audio.size());
            rx.process(audio.data(), audio.size());
        }
    }
    tx.finishAfterQueue();
    bool done = false;
    for (int block = 0; block < 500 && !done; ++block) {
        done = tx.render(audio.data(), audio.size());
        rx.process(audio.data(), audio.size());
    }
    if (!done || decoded != "ABA" || tx.renderedCharacters() != 3) {
        std::cerr << "SCAMP keyboard/idle transmission decoded: " << decoded << '\n';
        return false;
    }
    return true;
}
}

int main() {
    const std::string longText =
        "THIS IS A LONGER SCAMP TEST WITH CLOCK OFFSET AND MANY REPEATED PAIRS ABABAB END";
    return testReferenceFrames() && testReferenceAudio() && testStop() && testKeyboardIdle()
        && testLoopback(0, false, false)
        && testLoopback(5, false, false) && testLoopback(-5, false, true)
        && testLoopback(0, false, false, kSampleRate, "HELLO SCAMP", "HELLO SCAMP", true)
        && testLoopback(0, true, false)
        && testLoopback(0, false, false, kSampleRate, "Hello\r\nWORLD [X]", "HELLO\nWORLD [X]")
        && testLoopback(0, false, false, 48048.0, longText, longText)
        && testLoopback(0, false, false, 47952.0, longText, longText) ? 0 : 1;
}

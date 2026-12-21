#include "rtty/modem_catalog.hpp"
#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/olivia/transmit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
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

bool liveQueue(rtty::modems::olivia::Parameters parameters =
                   rtty::modems::olivia::kOlivia8_250Parameters) {
    rtty::modems::olivia::TransmitModem tx(kRate, kCenter, parameters);
    rtty::modems::olivia::ReceiveModem rx(kRate, kCenter, parameters);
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

bool noiseDoesNotLock(rtty::modems::olivia::Parameters parameters =
                          rtty::modems::olivia::kOlivia8_250Parameters) {
    rtty::modems::olivia::ReceiveModem rx(kRate, kCenter, parameters);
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

bool catalogLoopback(const std::string& name, double baud, double bandwidth,
                     std::size_t silence, double offset) {
    const auto& catalog = rtty::modemCatalog();
    const auto entry = std::find_if(catalog.begin(), catalog.end(),
        [&name](const rtty::ModemDescriptor& modem) { return modem.name == name; });
    if (entry == catalog.end() || entry->fixedBaudRate != baud
            || rtty::modemRangeValue(*entry, 0) != bandwidth
            || rtty::modemHalfSpan(*entry, 0) != bandwidth / 2) {
        std::cerr << name << " is missing or has incorrect parameters\n";
        return false;
    }

    auto tx = rtty::createTransmitModem(*entry, {kRate, 45.45, kCenter, 170, false});
    auto rx = rtty::createReceiveModem(*entry, {kRate, 45.45, kCenter + offset, 170, false});
    std::string decoded;
    rx->setTextCallback([&](char c) { decoded += c; });
    std::vector<float> prefix(silence, 0.0F);
    rx->process(prefix.data(), prefix.size());

    const std::string message = "Test 123!";
    std::string error;
    for (char c : message) {
        if (!tx->enqueueCharacter(c, error)) {
            std::cerr << name << " rejected input: " << error << '\n';
            return false;
        }
    }
    tx->finishAfterQueue();
    std::array<float, 512> audio{};
    bool done = false;
    for (int i = 0; i < 5000 && !done; ++i) {
        done = tx->render(audio.data(), audio.size());
        rx->process(audio.data(), audio.size());
    }
    if (!done || decoded != message || tx->renderedCharacters() != message.size()) {
        std::cerr << name << " catalog loopback decoded \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool waveformAndTiming(rtty::modems::olivia::Parameters parameters) {
    using namespace rtty::modems::olivia;
    TransmitModem tx(kRate, kCenter, parameters);
    std::string error;
    if (!tx.enqueueCharacter('A', error)) {
        std::cerr << "Olivia waveform input failed: " << error << '\n';
        return false;
    }
    tx.finishAfterQueue();
    const std::size_t symbolSamples =
        static_cast<std::size_t>(std::llround(kRate / parameters.baudRate));
    std::vector<float> audio(65 * symbolSamples);
    if (tx.render(audio.data(), audio.size() - 1) || tx.renderedCharacters() != 0
            || !tx.render(audio.data() + audio.size() - 1, 1)
            || tx.renderedCharacters() != 1) {
        std::cerr << "Olivia block timing is incorrect\n";
        return false;
    }

    const auto tones = encodeBlock(std::array<std::uint8_t, 3>{'A', 0, 0});
    const double frequency = kCenter + (static_cast<double>(tones[0]) - 3.5)
        * parameters.baudRate;
    constexpr double pi = 3.14159265358979323846;
    for (std::size_t i : {symbolSamples / 4, symbolSamples / 2, 3 * symbolSamples / 4}) {
        const double x = pi * (static_cast<double>(i) / symbolSamples - 1.0);
        const double window = (1.0 + 1.1913785723 * std::cos(x)
            - 0.0793018558 * std::cos(2 * x) - 0.2171442026 * std::cos(3 * x)
            - 0.0014526076 * std::cos(4 * x)) / 4.4;
        const double expected = window * std::cos(2 * pi * frequency * i / kRate + pi / 2);
        if (std::abs(audio[i] - expected) > 1e-6) {
            std::cerr << "Olivia tone spacing or waveform is incorrect\n";
            return false;
        }
    }
    return true;
}

bool rejectInvalidParameters() {
    using namespace rtty::modems::olivia;
    try {
        ReceiveModem rx(kRate, kCenter, {50.0});
        std::cerr << "Olivia RX accepted an unsupported mode\n";
        return false;
    } catch (const std::invalid_argument&) {}
    try {
        TransmitModem tx(kRate, 250.0, kOlivia8_500Parameters);
        std::cerr << "Olivia TX accepted an out-of-range center frequency\n";
        return false;
    } catch (const std::invalid_argument&) {}
    try {
        ReceiveModem rx(kRate, 250.0, kOlivia8_500Parameters);
        std::cerr << "Olivia RX accepted an out-of-range center frequency\n";
        return false;
    } catch (const std::invalid_argument&) {}
    return true;
}

bool contestiaLoopback(const std::string& name, double baud, double bandwidth) {
    const auto& catalog = rtty::modemCatalog();
    const auto entry = std::find_if(catalog.begin(), catalog.end(),
        [&name](const rtty::ModemDescriptor& modem) { return modem.name == name; });
    if (entry == catalog.end() || entry->family != rtty::ModemFamily::Contestia
            || entry->fixedBaudRate != baud
            || rtty::modemRangeValue(*entry, 0) != bandwidth) {
        std::cerr << "Contestia is missing or incorrect in the catalog\n";
        return false;
    }
    auto tx = rtty::createTransmitModem(*entry, {kRate, 45.45, kCenter, 170, false});
    auto rx = rtty::createReceiveModem(*entry, {kRate, 45.45, kCenter + 2, 170, false});
    std::string decoded;
    rx->setTextCallback([&](char c) { decoded += c; });
    std::string error;
    const std::string message = "Hello 123!\r\n";
    for (char c : message) {
        if (!tx->enqueueCharacter(c, error)) {
            std::cerr << "Contestia rejected input: " << error << '\n';
            return false;
        }
    }
    if (tx->enqueueCharacter('[', error)) {
        std::cerr << "Contestia accepted an unsupported character\n";
        return false;
    }
    tx->finishAfterQueue();
    std::array<float, 512> audio{};
    bool done = false;
    for (int i = 0; i < 5000 && !done; ++i) {
        done = tx->render(audio.data(), audio.size());
        rx->process(audio.data(), audio.size());
    }
    if (!done || decoded != "HELLO 123!\n"
            || tx->renderedCharacters() != message.size()) {
        std::cerr << "Contestia loopback decoded \"" << decoded << "\"\n";
        return false;
    }
    return true;
}
}

int main() {
    using namespace rtty::modems::olivia;
    return progressAndStop() && liveQueue() && noiseDoesNotLock()
        && liveQueue(kOlivia8_500Parameters) && noiseDoesNotLock(kOlivia8_500Parameters)
        && loopback("A", 0, 0)
        && loopback("Hello, Olivia 8/250!\r\n", 1537, 2)
        && loopback("abcdefg", 900, -2)
        && loopback("High audio center", 2193, 0, 6000)
        && waveformAndTiming(kOlivia8_250Parameters)
        && waveformAndTiming(kOlivia8_500Parameters)
        && catalogLoopback("Olivia 8/250", 31.25, 250.0, 1537, 2)
        && catalogLoopback("Olivia 8/500", 62.5, 500.0, 0, 0)
        && catalogLoopback("Olivia 8/500", 62.5, 500.0, 901, -2)
        && rejectInvalidParameters()
        && contestiaLoopback("Contestia 8/250", 31.25, 250.0)
        && contestiaLoopback("Contestia 8/500", 62.5, 500.0)
        && liveQueue(kContestia8_250Parameters)
        && liveQueue(kContestia8_500Parameters)
        && noiseDoesNotLock(kContestia8_250Parameters)
        && noiseDoesNotLock(kContestia8_500Parameters) ? 0 : 1;
}

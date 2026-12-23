#include "rtty/modem_catalog.hpp"
#include "rtty/modems/thor/receive.hpp"
#include "rtty/modems/thor/transmit.hpp"
#include "rtty/modems/thor/wire.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr double kCenter = 1500.0;

bool testCatalog() {
    const auto& catalog = rtty::modemCatalog();
    for (const auto& expected : {std::pair{"THOR16", 15.625},
                                 std::pair{"THOR22", 11025.0 / 512.0}}) {
        const auto found = std::find_if(catalog.begin(), catalog.end(),
            [&](const auto& modem) { return modem.name == expected.first; });
        if (found == catalog.end() || found->family != rtty::ModemFamily::Thor
                || !found->transmitSupported
                || found->fixedBaudRate != expected.second
                || found->fixedRangeValue != 18.0 * expected.second
                || found->fixedHalfSpan != 9.0 * expected.second) return false;
    }
    return true;
}

bool testToneMapping() {
    unsigned int tone = 0;
    for (unsigned int symbol = 0; symbol < 16; ++symbol) {
        const unsigned int next = rtty::modems::thor::toneFromSymbol(tone, symbol);
        if (rtty::modems::thor::symbolFromTone(tone, next) != symbol) return false;
        tone = next;
    }
    return rtty::modems::thor::toneFromSymbol(0, 0) == 2
        && rtty::modems::thor::toneFromSymbol(16, 0) == 0;
}

bool testLoopback(std::string_view mode, double rate, const std::string& expected) {
    const auto& catalog = rtty::modemCatalog();
    const auto found = std::find_if(catalog.begin(), catalog.end(),
        [mode](const auto& modem) { return modem.name == mode; });
    if (found == catalog.end()) return false;
    const rtty::ModemSettings settings{rate, 0.0, kCenter, 0.0, false};
    auto transmitter = rtty::createTransmitModem(*found, settings);
    auto receiver = rtty::createReceiveModem(*found, settings);
    std::string error;
    for (const char character : expected) {
        if (!transmitter->enqueueCharacter(character, error)) return false;
    }
    transmitter->finishAfterQueue();
    std::vector<float> block(1024);
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) { decoded += character; });
    std::vector<float> leadingSilence(511, 0.0F);
    receiver->process(leadingSilence.data(), leadingSilence.size());
    bool finished = false;
    for (unsigned int count = 0; count < 20000 && !finished; ++count) {
        finished = transmitter->render(block.data(), block.size());
        receiver->process(block.data(), block.size());
    }
    if (!finished || decoded.find(expected) == std::string::npos) {
        std::cerr << mode << " loopback failed: finished=" << finished
                  << ", decoded " << decoded.size() << " of " << expected.size()
                  << " expected characters\n";
        return false;
    }
    return true;
}

bool testFldigiReference() {
    // Generated with tests/analysis/python/thor_fldigi_vector.py.
    constexpr std::array<unsigned int, 160> tones = {
        2,4,6,8,10,12,14,16,0,2,4,6,8,10,12,14,6,8,0,2,12,4,6,8,0,10,16,12,
        8,4,6,12,4,10,16,8,12,4,10,2,10,14,2,4,0,16,4,17,3,13,0,4,13,7,16,15,
        13,4,3,2,14,1,5,8,14,9,7,17,15,3,9,16,10,5,10,4,10,9,5,10,9,4,9,14,
        13,16,7,1,4,10,3,12,16,3,0,4,3,5,4,12,10,3,16,13,2,14,4,6,3,2,5,0,
        8,2,12,6,1,3,10,5,16,4,1,5,1,17,10,4,9,17,11,3,10,9,13,10,9,1,14,1,
        9,3,13,2,0,4,1,0,10,5,10,0,12,4,11,9,13,10,9
    };
    constexpr double rate = 11025.0;
    constexpr double pi = 3.14159265358979323846;
    constexpr std::size_t symbolSamples = 512;
    constexpr std::string_view text = "THOR22 test 123!";
    std::vector<float> reference(tones.size() * symbolSamples);
    double phase = 0.0;
    for (std::size_t symbol = 0; symbol < tones.size(); ++symbol) {
        const double frequency = kCenter + (tones[symbol] - 8.5) * rate / 512.0;
        for (std::size_t i = 0; i < symbolSamples; ++i) {
            reference[symbol * symbolSamples + i] = static_cast<float>(std::cos(phase));
            phase += 2.0 * pi * frequency / rate;
        }
    }
    rtty::modems::thor::ReceiveModem receiver(
        rate, kCenter, rtty::modems::thor::kThor22Parameters);
    std::string decoded;
    receiver.setTextCallback([&](char c) { decoded += c; });
    receiver.process(reference.data(), reference.size());
    if (decoded.find(text) == std::string::npos) {
        std::cerr << "THOR22 failed to decode fldigi reference: " << decoded << '\n';
        return false;
    }
    rtty::modems::thor::TransmitModem transmitter(
        rate, kCenter, rtty::modems::thor::kThor22Parameters);
    std::string error;
    for (char c : text) if (!transmitter.enqueueCharacter(c, error)) return false;
    transmitter.finishAfterQueue();
    constexpr std::size_t comparedSymbols = 110;
    std::vector<float> output(comparedSymbols * symbolSamples);
    transmitter.render(output.data(), output.size());
    for (std::size_t symbol = 0; symbol < comparedSymbols; ++symbol) {
        double correlation = 0.0, energy = 0.0;
        for (std::size_t i = 0; i < symbolSamples; ++i) {
            const auto index = symbol * symbolSamples + i;
            correlation += output[index] * reference[index];
            energy += reference[index] * reference[index];
        }
        if (correlation / energy < 0.99) {
            std::cerr << "THOR22 TX differs from fldigi at symbol " << symbol << '\n';
            return false;
        }
    }
    return true;
}
}

int main() {
    if (!testCatalog() || !testToneMapping()
            || !testLoopback("THOR16", kRate, "THOR16 test 123!")
            || !testLoopback("THOR22", kRate, "THOR22 test 123!")
            || !testLoopback("THOR22", 8000.0, std::string(500, 'e'))
            || !testFldigiReference()) {
        std::cerr << "THOR modem test failed\n";
        return 1;
    }
    std::cout << "THOR modem test passed\n";
    return 0;
}
